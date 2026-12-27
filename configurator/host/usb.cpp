#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "usb.h"

#include <windows.h>
extern "C" {  // MinGW's header does not say so
#include <hidsdi.h>
}
#include <setupapi.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

constexpr USHORT VID = 0x1209, PID = 0x0001;  // provisional, as in the firmware
constexpr USAGE PAGE = 0xFF53, USAGE_ID = 0x01;
constexpr DWORD REPORT = 65;  // Windows puts the report ID, 0, before the 64 bytes

bool isBoard(HANDLE h) {
  HIDD_ATTRIBUTES a{sizeof a, 0, 0, 0};
  PHIDP_PREPARSED_DATA data = nullptr;
  if (!HidD_GetAttributes(h, &a) || a.VendorID != VID || a.ProductID != PID || !HidD_GetPreparsedData(h, &data)) return false;
  HIDP_CAPS caps{};
  const bool ok = HidP_GetCaps(data, &caps) == HIDP_STATUS_SUCCESS && caps.UsagePage == PAGE && caps.Usage == USAGE_ID &&
                  caps.InputReportByteLength == REPORT && caps.OutputReportByteLength == REPORT;
  HidD_FreePreparsedData(data);
  return ok;
}

HANDLE openBoard() {
  GUID hid;
  HidD_GetHidGuid(&hid);
  HDEVINFO list = SetupDiGetClassDevsW(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
  if (list == INVALID_HANDLE_VALUE) return nullptr;
  HANDLE found = nullptr;
  SP_DEVICE_INTERFACE_DATA item{};
  item.cbSize = sizeof item;
  for (DWORD i = 0; !found && SetupDiEnumDeviceInterfaces(list, nullptr, &hid, i, &item); i++) {
    DWORD size = 0;
    SetupDiGetDeviceInterfaceDetailW(list, &item, nullptr, 0, &size, nullptr);
    if (!size) continue;
    std::vector<uint8_t> buffer(size);
    auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());
    detail->cbSize = sizeof *detail;
    if (!SetupDiGetDeviceInterfaceDetailW(list, &item, detail, size, nullptr, nullptr)) continue;
    // Look before asking for access: other devices are none of our business.
    HANDLE probe = CreateFileW(detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (probe == INVALID_HANDLE_VALUE) continue;
    const bool ours = isBoard(probe);
    CloseHandle(probe);
    if (!ours) continue;
    HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h != INVALID_HANDLE_VALUE) found = h;
  }
  SetupDiDestroyDeviceInfoList(list);
  return found;
}

}  // namespace

void Usb::start() {
  wake_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  thread_ = std::thread(&Usb::run, this);
}

void Usb::stop() {
  stopping_ = true;
  SetEvent(wake_);
  if (thread_.joinable()) thread_.join();
  CloseHandle(wake_);
}

void Usb::run() {
  HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  while (!stopping_) {
    HANDLE h = openBoard();
    if (!h) { WaitForSingleObject(wake_, 1000); continue; }
    { std::lock_guard lock(write_); device_ = h; }
    connected_ = true;
    onConnected(true);
    uint8_t report[REPORT];
    while (!stopping_) {
      OVERLAPPED o{};
      o.hEvent = ready;
      ResetEvent(ready);
      DWORD got = 0;
      if (!ReadFile(h, report, REPORT, nullptr, &o)) {
        if (GetLastError() != ERROR_IO_PENDING) break;
        HANDLE both[] = {ready, wake_};
        if (WaitForMultipleObjects(2, both, FALSE, INFINITE) != WAIT_OBJECT_0) {
          CancelIoEx(h, &o);
          GetOverlappedResult(h, &o, &got, TRUE);
          break;
        }
      }
      if (!GetOverlappedResult(h, &o, &got, TRUE)) break;  // unplugged
      if (got != REPORT) continue;
      BoardFrame frame;
      std::copy(report + 1, report + REPORT, frame.begin());
      onFrame(frame);
    }
    connected_ = false;
    { std::lock_guard lock(write_); device_ = nullptr; CloseHandle(h); }
    onConnected(false);
  }
  CloseHandle(ready);
}

bool Usb::send(const uint8_t* frame) {
  std::lock_guard lock(write_);
  if (!device_) return false;
  uint8_t report[REPORT] = {0};
  std::memcpy(report + 1, frame, 64);
  OVERLAPPED o{};
  o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  DWORD put = 0;
  bool ok = WriteFile(device_, report, REPORT, nullptr, &o) || GetLastError() == ERROR_IO_PENDING;
  if (ok) {
    if (WaitForSingleObject(o.hEvent, 200) != WAIT_OBJECT_0) CancelIoEx(device_, &o);
    ok = GetOverlappedResult(device_, &o, &put, TRUE) && put == REPORT;
  }
  CloseHandle(o.hEvent);
  return ok;
}
