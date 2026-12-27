// SimRacePro2.exe: the Windows side of the configurator. It serves the page
// embedded in it, owns the USB device, reads the games and keeps the settings.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <timeapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "resource.h"
#include "server.h"
#include "telemetry.h"
#include "usb.h"

namespace {

constexpr uint16_t PORT = 47820;
constexpr uint8_t CMD_PARAM_SET = 0x11, CMD_STREAM = 0x20, CMD_TELEMETRY = 0x21, REPLY = 0x80;
constexpr UINT WM_TRAY = WM_APP + 1;
constexpr wchar_t RUN_KEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", NAME[] = L"SimRacePro2";

// ── Settings on this PC ──────────────────────────────────────────────────

std::wstring folder() {
  PWSTR p = nullptr;
  std::wstring path;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) path = p;
  CoTaskMemFree(p);
  path += L"\\SimRacePro2";
  CreateDirectoryW(path.c_str(), nullptr);
  return path + L"\\";
}
std::string load(const std::wstring& path) {
  std::string s;
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return s;
  char part[8192];
  for (DWORD got; ReadFile(h, part, sizeof part, &got, nullptr) && got;) s.append(part, got);
  CloseHandle(h);
  return s;
}
// Through a second file, so a crash never leaves half a file behind.
bool store(const std::wstring& path, const std::string& s) {
  const std::wstring temp = path + L".new";
  HANDLE h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD put = 0;
  const bool ok = WriteFile(h, s.data(), static_cast<DWORD>(s.size()), &put, nullptr) && put == s.size() && FlushFileBuffers(h);
  CloseHandle(h);
  return ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

using GameFrames = std::map<std::string, std::vector<BoardFrame>>;

// {"F1":["11 00 ...hex...", ...], ...} as written by gameFrames() in src/app.ts.
// Only frames that set parameters are taken: nothing in a file may do more.
bool parseGames(const std::string& s, GameFrames& out) {
  std::string game;
  int depth = 0;
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '{' || s[i] == '[') depth++;
    if (s[i] == '}' || s[i] == ']') depth--;
    if (s[i] != '"') continue;
    const size_t end = s.find('"', i + 1);
    if (end == std::string::npos) return false;
    const std::string text = s.substr(i + 1, end - i - 1);
    i = end;
    if (depth == 1) { game = text; continue; }
    BoardFrame f;
    if (depth != 2 || text.size() != f.size() * 2) return false;
    for (size_t n = 0; n < f.size(); n++) {
      const char byte[] = {text[n * 2], text[n * 2 + 1], 0};
      char* stop;
      f[n] = static_cast<uint8_t>(std::strtoul(byte, &stop, 16));
      if (stop != byte + 2) return false;
    }
    if (f[0] != CMD_PARAM_SET || f[3] > 60) return false;
    out[game].push_back(f);
  }
  return depth == 0;
}

// ── Frames for the board ─────────────────────────────────────────────────

BoardFrame telemetryFrame(const Telemetry& t) {
  BoardFrame f{};
  f[0] = CMD_TELEMETRY;
  f[3] = 54;
  const auto put16 = [&](int at, float v, float lo, float hi) {
    const int x = static_cast<int>(std::lround(std::isfinite(v) ? std::clamp(v, lo, hi) : 0.0f));
    f[4 + at] = static_cast<uint8_t>(x);
    f[5 + at] = static_cast<uint8_t>(x >> 8);
  };
  const auto byte = [](float v) { return static_cast<uint8_t>(std::lround(v * 255)); };
  put16(0, static_cast<float>(t.rpm), 0, 65535);
  put16(2, static_cast<float>(t.rpmMax), 0, 65535);
  f[4 + 4] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(t.gear, -1, 99)));
  f[4 + 5] = static_cast<uint8_t>((t.abs ? 1 : 0) | (t.tc ? 2 : 0) | (t.limiter ? 4 : 0) | (t.paused ? 8 : 0) | (t.drs ? 16 : 0) |
                                  (t.ers ? 64 : 0) | (t.boost ? 128 : 0));
  put16(6, t.speed * 10, 0, 65535);
  f[4 + 8] = byte(t.throttle);
  f[4 + 9] = byte(t.brake);
  put16(10, t.latG * 100, -32768, 32767);
  const auto put32 = [&](int at, int v) { for (int n = 0; n < 4; n++) f[4 + at + n] = static_cast<uint8_t>(static_cast<uint32_t>(v) >> (8 * n)); };
  const auto small = [](int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); };
  const auto real = [](float v) { return std::isfinite(v) ? v : 0.0f; };
  f[4 + 16] = small(t.position);
  put16(18, static_cast<float>(t.lap), 0, 65535);
  put16(20, static_cast<float>(t.laps), 0, 65535);
  put32(22, std::max(0, t.lapMs));
  put32(26, std::max(0, t.lastMs));
  put32(30, std::max(0, t.bestMs));
  put32(34, t.deltaMs);
  put16(38, t.fuel * 10, 0, 65535);
  put16(40, t.fuelLaps * 10, 0, 65535);
  f[4 + 42] = small(t.tcLevel);
  f[4 + 43] = small(t.absLevel);
  put16(44, t.brakeBias * 10, 0, 1000);
  for (int n = 0; n < 4; n++) f[4 + 46 + n] = small(t.tyres[n]);
  f[4 + 50] = static_cast<uint8_t>(std::lround(std::clamp(real(t.battery), 0.0f, 1.0f) * 100));
  f[4 + 51] = static_cast<uint8_t>(static_cast<int8_t>(std::lround(std::clamp(real(t.mguk), -1.0f, 1.0f) * 100)));
  f[4 + 52] = small(t.compound);
  if (!t.paused) {
    // Pedal motors: the aid working on that pedal, else the road above a
    // threshold. The wheel gets its texture from the game's own force feedback.
    const float road = std::max(0.0f, (t.surface - 0.15f) / 0.85f) * 0.6f;
    f[4 + 12] = byte(std::max(road, t.tc ? 0.8f : 0.0f));
    f[4 + 13] = byte(std::max(road, t.abs && t.brake > 0 ? 1.0f : 0.0f));
  }
  return f;
}

// ── The program ──────────────────────────────────────────────────────────

class Program {
 public:
  bool start(const std::string& simulatedGame, const std::wstring& settings) {
    folder_ = settings.empty() ? folder() : settings + L"\\";
    GameFrames games;
    if (parseGames(load(folder_ + L"games.json"), games)) games_ = std::move(games);
    watch_.force(simulatedGame);
    server_.onRequest = [this](const Request& r) { return answer(r); };
    server_.onClient = [this](bool here) { client(here); };
    server_.onBinary = [this](const uint8_t* p, size_t n) { if (n == 64) usb_.send(p); };
    usb_.onFrame = [this](const BoardFrame& f) {
      if (server_.hasClient()) server_.sendBinary(f.data(), f.size());
      else if (f[0] == (CMD_PARAM_SET | REPLY)) replied_ = true;
    };
    usb_.onConnected = [this](bool on) {
      server_.sendText(std::string("{\"type\":\"board\",\"connected\":") + (on ? "true}" : "false}"));
      if (on) apply_ = true;
    };
    if (!server_.start(PORT)) return false;
    usb_.start();
    timeBeginPeriod(1);
    loop_ = std::thread(&Program::loop, this);
    return true;
  }
  void stop() {
    stopping_ = true;
    if (loop_.joinable()) loop_.join();
    timeEndPeriod(1);
    server_.stop();
    usb_.stop();
  }

 private:
  Response answer(const Request& r) {
    if (r.method == "GET" && (r.path == "/" || r.path == "/index.html")) {
      HRSRC found = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_PAGE), RT_RCDATA);
      const auto* page = static_cast<const char*>(LockResource(LoadResource(nullptr, found)));
      return {200, "text/html; charset=utf-8", std::string(page, SizeofResource(nullptr, found))};
    }
    if (r.method == "GET" && r.path == "/api/info") return {200, "application/json", "{\"app\":\"SimRacePro2\"}"};
    if (r.path == "/api/config") {
      std::lock_guard lock(files_);
      if (r.method == "PUT") return {store(folder_ + L"config.json", r.body) ? 204 : 500};
      const std::string s = load(folder_ + L"config.json");
      return s.empty() ? Response{204} : Response{200, "application/json", s};
    }
    if (r.path == "/api/games" && r.method == "PUT") {
      GameFrames games;
      if (!parseGames(r.body, games)) return {400};
      std::lock_guard lock(files_);
      games_ = std::move(games);
      return {store(folder_ + L"games.json", r.body) ? 204 : 500};
    }
    return {404};
  }

  void client(bool here) {
    if (here) {
      greet_ = true;
      if (usb_.connected()) server_.sendText("{\"type\":\"board\",\"connected\":true}");
    } else {
      BoardFrame stop{};
      stop[0] = CMD_STREAM;
      stop[3] = 2;
      usb_.send(stop.data());
    }
  }

  void loop() {
    std::string game;
    bool showing = false;
    std::deque<BoardFrame> queue;
    ULONGLONG sentAt = 0;
    while (!stopping_) {
      const ULONGLONG started = GetTickCount64();
      watch_.poll();
      const bool greet = greet_.exchange(false);
      const bool changed = game != watch_.game();
      if (changed || greet) {
        game = watch_.game();
        server_.sendText("{\"type\":\"game\",\"name\":\"" + game + "\"}");
      }
      const Telemetry* t = watch_.telemetry();
      if (t || showing || greet) server_.sendText("{\"type\":\"telemetry\",\"data\":" + GameWatch::json(t) + "}");
      showing = t != nullptr;
      if (t && usb_.connected()) usb_.send(telemetryFrame(*t).data());

      // With the page closed, the profile of the game is ours to send; with
      // it open, the page does it and shows it.
      if ((apply_.exchange(false) || changed) && !game.empty()) {
        std::lock_guard lock(files_);
        const auto found = games_.find(game);
        queue.clear();
        if (found != games_.end()) queue.assign(found->second.begin(), found->second.end());
        replied_ = true;
      }
      if (server_.hasClient() || !usb_.connected()) queue.clear();
      if (!queue.empty() && (replied_ || started - sentAt > 500)) {
        replied_ = false;
        sentAt = started;
        usb_.send(queue.front().data());
        queue.pop_front();
      }
      const ULONGLONG spent = GetTickCount64() - started;
      if (spent < 16) Sleep(static_cast<DWORD>(16 - spent));
    }
  }

  Server server_;
  Usb usb_;
  GameWatch watch_;  // used only by loop()
  std::wstring folder_;
  std::mutex files_;  // the files and games_
  GameFrames games_;
  std::thread loop_;
  std::atomic<bool> stopping_{false}, greet_{false}, apply_{false}, replied_{true};
};

// ── Window and tray ──────────────────────────────────────────────────────

void openPage() {
  const std::wstring url = L"http://127.0.0.1:" + std::to_wstring(PORT) + L"/";
  const std::wstring app = L"--app=" + url + L" --window-size=1440,900";
  // Edge is part of Windows and shows the page as a program window.
  if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"msedge.exe", app.c_str(), nullptr, SW_SHOWNORMAL)) <= 32)
    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

bool startsWithWindows() {
  return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, NAME, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}
void setStartsWithWindows(bool on) {
  if (!on) { RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, NAME); return; }
  wchar_t exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  const std::wstring command = L"\"" + std::wstring(exe) + L"\" --no-browser";
  RegSetKeyValueW(HKEY_CURRENT_USER, RUN_KEY, NAME, REG_SZ, command.c_str(), static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
}

NOTIFYICONDATAW tray{};
UINT taskbarCreated;

LRESULT CALLBACK onMessage(HWND w, UINT m, WPARAM a, LPARAM b) {
  enum { OPEN = 1, STARTUP, QUIT };
  if (m == taskbarCreated) Shell_NotifyIconW(NIM_ADD, &tray);  // Explorer restarted
  if (m == WM_TRAY && LOWORD(b) == WM_LBUTTONUP) openPage();
  if (m == WM_TRAY && LOWORD(b) == WM_RBUTTONUP) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, OPEN, L"Apri SIM Race PRO 2");
    AppendMenuW(menu, MF_STRING | (startsWithWindows() ? MF_CHECKED : 0), STARTUP, L"Avvia con Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, QUIT, L"Esci");
    SetMenuDefaultItem(menu, OPEN, FALSE);
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(w);  // so that a click elsewhere closes the menu
    const int chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, w, nullptr);
    DestroyMenu(menu);
    if (chosen == OPEN) openPage();
    if (chosen == STARTUP) setStartsWithWindows(!startsWithWindows());
    if (chosen == QUIT) PostQuitMessage(0);
  }
  if (m == WM_CLOSE || m == WM_ENDSESSION) PostQuitMessage(0);
  return DefWindowProcW(w, m, a, b);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  bool browser = true;
  std::string simulated;
  std::wstring settings;
  int count = 0;
  LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &count);
  for (int i = 1; i < count; i++) {
    if (!wcscmp(args[i], L"--no-browser")) browser = false;
    if (!wcscmp(args[i], L"--settings") && i + 1 < count) settings = args[++i];  // another folder, for tests
    // Behaves as if that game were running, to try its telemetry without it.
    if (!wcscmp(args[i], L"--simulate-game") && i + 1 < count)
      for (const wchar_t* c = args[++i]; *c; c++) simulated += static_cast<char>(*c);
  }
  LocalFree(args);

  CreateMutexW(nullptr, FALSE, L"Local\\SimRacePro2");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {  // already in the tray
    if (browser) openPage();
    return 0;
  }
  Program program;
  if (!program.start(simulated, settings)) {
    MessageBoxW(nullptr, L"Un altro programma sta usando la porta 47820 di questo PC. Chiudilo e riprova.", L"SIM Race PRO 2", MB_ICONERROR);
    return 1;
  }

  WNDCLASSW c{};
  c.lpfnWndProc = onMessage;
  c.hInstance = instance;
  c.lpszClassName = NAME;
  RegisterClassW(&c);
  taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
  HWND w = CreateWindowW(NAME, L"SIM Race PRO 2", 0, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
  tray.cbSize = sizeof tray;
  tray.hWnd = w;
  tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  tray.uCallbackMessage = WM_TRAY;
  tray.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
  lstrcpynW(tray.szTip, L"SIM Race PRO 2", ARRAYSIZE(tray.szTip));
  Shell_NotifyIconW(NIM_ADD, &tray);
  if (browser) openPage();

  MSG m;
  while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
  Shell_NotifyIconW(NIM_DELETE, &tray);
  program.stop();
  ExitProcess(0);  // connection threads may still be waiting on their sockets
}
