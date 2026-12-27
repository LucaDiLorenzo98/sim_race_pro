#include "usb.h"

#include <cstring>

#include "hw.h"
#include "tusb.h"

namespace {

constexpr uint8_t GAME = 0, CONFIG = 1;  // HID instances

srp::Device* device = nullptr;
srp::Frame reply;
bool reply_pending = false;
srp::PidStateReport last_state = {0, 0};

const tusb_desc_device_t DEVICE_DESCRIPTOR = {
    sizeof(tusb_desc_device_t), TUSB_DESC_DEVICE, 0x0200, 0, 0, 0, CFG_TUD_ENDPOINT0_SIZE,
    srp::USB_VID, srp::USB_PID, 0x0200, 1, 2, 3, 1};

constexpr uint16_t CONFIG_LENGTH = TUD_CONFIG_DESC_LEN + 2 * TUD_HID_INOUT_DESC_LEN;
uint8_t configuration[CONFIG_LENGTH];

void build_configuration() {
  const uint8_t bytes[] = {
      TUD_CONFIG_DESCRIPTOR(1, 2, 0, CONFIG_LENGTH, 0, 100),
      TUD_HID_INOUT_DESCRIPTOR(GAME, 0, HID_ITF_PROTOCOL_NONE, srp::GAME_REPORT_DESCRIPTOR_SIZE,
                               0x01, 0x81, 64, 1),
      TUD_HID_INOUT_DESCRIPTOR(CONFIG, 4, HID_ITF_PROTOCOL_NONE, srp::CONFIG_REPORT_DESCRIPTOR_SIZE,
                               0x02, 0x82, 64, 1)};
  static_assert(sizeof(bytes) == CONFIG_LENGTH);
  std::memcpy(configuration, bytes, sizeof(bytes));
}

}  // namespace

namespace usb {

void init(srp::Device& d) {
  device = &d;
  build_configuration();
  RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
  __DSB();
  NVIC_SetPriority(OTG_FS_IRQn, hw::PRIO_USB);
  // PA9 is a motor output here, not the USB supply sense.
  tud_configure_dwc2_t cfg = {};
  cfg.vbus_sensing = false;
  tud_configure(0, TUD_CFGID_DWC2, &cfg);
  const tusb_rhport_init_t port = {TUSB_ROLE_DEVICE, TUSB_SPEED_FULL};
  tusb_init(0, &port);
}

bool ready() { return tud_mounted() && !tud_suspended(); }

void poll() {
  tud_task();
  if (!tud_hid_n_ready(CONFIG)) return;
  if (reply_pending) {
    reply_pending = !tud_hid_n_report(CONFIG, 0, &reply, sizeof(reply));
    return;
  }
  srp::Frame live;
  if (device->poll_live(live)) tud_hid_n_report(CONFIG, 0, &live, sizeof(live));
}

void send_joystick() {
  if (!tud_hid_n_ready(GAME)) return;
  const srp::PidStateReport state = device->pid_state();
  if (std::memcmp(&state, &last_state, sizeof(state)) != 0) {
    if (tud_hid_n_report(GAME, srp::RID_PID_STATE, &state, sizeof(state))) last_state = state;
    return;
  }
  const srp::JoystickReport joystick = device->joystick();
  tud_hid_n_report(GAME, srp::RID_JOYSTICK, &joystick, sizeof(joystick));
}

}  // namespace usb

// ---- TinyUSB callbacks --------------------------------------------------------

extern "C" {

uint32_t tusb_time_millis_api(void);
void OTG_FS_IRQHandler(void) { tusb_int_handler(0, true); }

uint8_t const* tud_descriptor_device_cb(void) {
  return reinterpret_cast<uint8_t const*>(&DEVICE_DESCRIPTOR);
}
uint8_t const* tud_descriptor_configuration_cb(uint8_t) { return configuration; }
uint8_t const* tud_hid_descriptor_report_cb(uint8_t instance) {
  return instance == GAME ? srp::GAME_REPORT_DESCRIPTOR : srp::CONFIG_REPORT_DESCRIPTOR;
}

uint16_t const* tud_descriptor_string_cb(uint8_t index, uint16_t) {
  static uint16_t out[33];
  char serial[25];
  const char* text = nullptr;
  switch (index) {
    case 0:
      out[0] = uint16_t((TUSB_DESC_STRING << 8) | 4);
      out[1] = 0x0409;
      return out;
    case 1: text = "SIM Race PRO"; break;
    case 2: text = "SIM Race PRO 2"; break;
    case 3: {
      const auto* id = reinterpret_cast<const uint8_t*>(UID_BASE);
      for (int n = 0; n < 12; ++n) {
        serial[2 * n] = "0123456789ABCDEF"[id[n] >> 4];
        serial[2 * n + 1] = "0123456789ABCDEF"[id[n] & 15];
      }
      serial[24] = 0;
      text = serial;
      break;
    }
    case 4: text = "SIM Race PRO 2 configuration"; break;
    default: return nullptr;
  }
  size_t len = std::strlen(text);
  if (len > 32) len = 32;
  for (size_t n = 0; n < len; ++n) out[1 + n] = uint8_t(text[n]);
  out[0] = uint16_t((TUSB_DESC_STRING << 8) | (2 * len + 2));
  return out;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t id, hid_report_type_t type,
                               uint8_t* buffer, uint16_t size) {
  if (instance != GAME) return 0;
  if (type == HID_REPORT_TYPE_FEATURE) return uint16_t(device->get_game_feature(id, buffer, size));
  if (type == HID_REPORT_TYPE_INPUT && id == srp::RID_JOYSTICK && size >= sizeof(srp::JoystickReport)) {
    const srp::JoystickReport r = device->joystick();
    std::memcpy(buffer, &r, sizeof(r));
    return sizeof(r);
  }
  if (type == HID_REPORT_TYPE_INPUT && id == srp::RID_PID_STATE && size >= sizeof(srp::PidStateReport)) {
    const srp::PidStateReport r = device->pid_state();
    std::memcpy(buffer, &r, sizeof(r));
    return sizeof(r);
  }
  return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t id, hid_report_type_t type,
                           uint8_t const* buffer, uint16_t size) {
  if (instance == CONFIG) {
    srp::Frame request = {};
    if (size < 4) return;
    std::memcpy(static_cast<void*>(&request), buffer, size < sizeof(request) ? size : sizeof(request));
    // One request at a time is the rule; a second one replaces a reply not yet read.
    srp::Frame answer;
    if (device->on_config_frame(request, answer)) {
      reply = answer;
      reply_pending = true;
    }
    return;
  }
  if (type == HID_REPORT_TYPE_FEATURE) {
    device->on_game_feature(id, buffer, size);
    return;
  }
  // Through the OUT endpoint the report id is still the first byte.
  if (id == 0 && size > 0) {
    id = buffer[0];
    ++buffer;
    --size;
  }
  device->on_game_output(id, buffer, size);
}

void tud_umount_cb(void) { device->on_usb_reset(); }
void tud_suspend_cb(bool) { device->on_usb_reset(); }

}  // extern "C"
