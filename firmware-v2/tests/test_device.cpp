#include <string>

#include "check.h"
#include "sim.h"

using namespace srp;

TEST(new_board_never_moves) {
  Rig rig;
  rig.device.begin();
  rig.constant_force(10000);
  for (int n = 0; n < 3000; ++n) {
    rig.run_ms(1);
    if (rig.motor.pending.enable) { CHECK(!"power stage on"); break; }
  }
  CHECK(rig.device.state() == State::Disabled);
  CHECK(rig.device.faults() == FAULT_FLASH);
}

TEST(bring_up_save_and_restart) {
  Rig rig;
  CHECK(rig.bring_up());
  CHECK(rig.send(Cmd::Save).status == 0);
  CHECK(!rig.motor_was_on_during_store);
  rig.run_ms(500);
  CHECK(rig.device.state() == State::Active);

  Rig second;
  second.flash = rig.flash;
  second.motor.angle = rig.motor.angle + 0.5;  // wheel left 28.6 degrees off centre
  second.device.begin();
  second.run_ms(4000);
  CHECK(second.device.state() == State::Active);
  CHECK((second.device.faults() & ~uint32_t(FAULT_FLASH)) == 0);
}

TEST(game_force_reaches_the_wheel) {
  Rig rig;
  CHECK(rig.bring_up());
  rig.set(0x0200, 3.0f);   // torque limit
  rig.set(0x0202, 0.0f);  // no damper
  rig.motor.held = true;
  rig.constant_force(10000);
  rig.run_ms(2000);
  CHECK(rig.device.motor().index_found());
  CHECK_NEAR(rig.device.torque_nm(), 3.0, 0.01);
  CHECK_NEAR(rig.motor.torque, 3.0, 0.2);
  rig.output(RID_SET_CONSTANT, SetConstantReport{rig.block, -5000});
  rig.run_ms(100);
  CHECK_NEAR(rig.motor.torque, -1.5, 0.15);
  rig.set_int(0x020D, 1);  // ffb.invert
  rig.run_ms(100);
  CHECK_NEAR(rig.motor.torque, 1.5, 0.15);
}

TEST(reaction_time) {
  Rig rig;
  CHECK(rig.bring_up());
  rig.motor.held = true;
  rig.constant_force(0);
  rig.run_ms(2000);
  rig.output(RID_SET_CONSTANT, SetConstantReport{rig.block, 10000});
  int ms = 0;
  while (rig.motor.torque < 0.63 * 2.0 && ms < 50) { rig.run_ms(1); ++ms; }
  std::printf("  63%% of a force step after %d ms\n", ms);
  CHECK(ms <= 5);
}

TEST(torque_never_exceeds_the_limit) {
  Rig rig;
  CHECK(rig.bring_up());
  rig.motor.end_stop = 12.0;
  rig.set(0x0200, 2.0f);
  rig.set(0x0201, 2.0f);
  rig.constant_force(10000);
  float worst = 0;
  for (int n = 0; n < 4000; ++n) {
    if (n % 300 == 0) rig.output(RID_SET_CONSTANT, SetConstantReport{rig.block, int16_t(n % 600 ? 10000 : -10000)});
    rig.run_ms(1);
    worst = std::fmax(worst, std::fabs(rig.device.torque_nm()));
  }
  CHECK(worst <= 2.0001f);
}

TEST(torque_stops_when_it_must) {
  auto off_within = [](Rig& rig, int ms) {
    rig.run_ms(ms);
    return !rig.motor.pending.enable;
  };
  Rig rig;
  CHECK(rig.bring_up());
  rig.constant_force(3000);
  rig.motor.held = true;
  rig.run_ms(100);

  rig.wheel = false;                      // quick release pulled
  CHECK(off_within(rig, 25));
  rig.wheel = true;
  rig.run_ms(500);
  CHECK(rig.device.state() == State::Active);
  CHECK(std::fabs(rig.device.torque_nm()) < 0.3f);  // comes back gently

  rig.control.usb_ready = false;          // cable pulled or PC asleep
  CHECK(off_within(rig, 3));
  rig.control.usb_ready = true;
  rig.run_ms(300);
  CHECK(rig.device.state() == State::Active);

  CHECK(rig.act(ActionId::TorqueOff) == Status::Ok);
  CHECK(off_within(rig, 3));
  CHECK(rig.act(ActionId::TorqueOn) == Status::Ok);
  rig.run_ms(300);

  rig.control.temp_c = 95.0f;
  CHECK(off_within(rig, 1000));
  CHECK(rig.device.faults() & FAULT_OVERTEMP);
  rig.control.temp_c = 25.0f;
  rig.run_ms(1000);
  CHECK(rig.device.state() == State::Fault);  // waits for somebody to look
  CHECK(rig.act(ActionId::ClearFaults) == Status::Ok);
  rig.run_ms(300);
  CHECK(rig.device.state() == State::Active);

  rig.control.last_step_us = 1500;
  CHECK(off_within(rig, 20));
  CHECK(rig.device.faults() & FAULT_CONTROL_LATE);
}

TEST(emergency_stop_does_not_restart_by_itself) {
  Rig rig;
  CHECK(rig.bring_up());
  rig.motor.vbus = 3.0;
  rig.run_ms(20);
  CHECK(!rig.motor.pending.enable);
  rig.motor.vbus = 24.0;
  rig.run_ms(2000);
  CHECK(!rig.motor.pending.enable);
  CHECK(rig.act(ActionId::TorqueOn) == Status::Ok);
  rig.run_ms(500);
  CHECK(rig.device.state() == State::Active);
}

TEST(runaway_is_caught) {
  Rig rig;
  CHECK(rig.bring_up());
  rig.motor.hand_torque = 8.0;  // something spins the wheel
  rig.set(0x0202, 0.0f);
  rig.run_ms(1500);
  CHECK(rig.device.faults() & FAULT_OVERSPEED);
  CHECK(!rig.motor.pending.enable);
}

TEST(hands_off_wheel_returns_and_settles) {
  Rig rig;
  CHECK(rig.bring_up());
  rig.motor.hand_torque = 1.5;
  rig.run_ms(1500);
  rig.motor.hand_torque = 0;
  rig.run_ms(6000);
  const float before = rig.device.angle_deg();
  rig.run_ms(500);
  CHECK(std::fabs(rig.device.angle_deg()) < 40.0f);
  CHECK(std::fabs(rig.device.angle_deg() - before) < 1.0f);  // no oscillation
}

TEST(end_stop_holds_and_does_not_oscillate) {
  Rig rig;
  CHECK(rig.bring_up());
  rig.set(0x0100, 180.0f);
  rig.set(0x0200, 4.0f);
  rig.constant_force(6000);
  float worst = 0;
  for (int n = 0; n < 6000; ++n) {
    if (n % 100 == 0) rig.output(RID_SET_CONSTANT, SetConstantReport{rig.block, 6000});
    rig.run_ms(1);
    worst = std::fmax(worst, rig.device.angle_deg());
  }
  CHECK(worst > 85.0f);
  // With nobody holding the wheel its energy has to go somewhere: the motor
  // brakes with 4 N*m at most, so it runs past the end before it comes back.
  std::printf("  furthest point %.0f deg with the end at 90\n", worst);
  CHECK(worst < 90.0f + 60.0f);
  const float before = rig.device.angle_deg();
  rig.run_ms(300);
  CHECK(std::fabs(rig.device.angle_deg() - before) < 1.0f);
}

TEST(centre_is_kept_across_restarts) {
  Rig rig;
  CHECK(rig.bring_up());
  rig.set_int(0x0600, 0);
  rig.run_ms(100);
  rig.motor.hand_torque = 0.6;
  rig.run_ms(300);
  rig.motor.hand_torque = 0;
  rig.run_ms(3000);
  CHECK(rig.act(ActionId::Center) == Status::Ok);
  rig.run_ms(2);
  CHECK_NEAR(rig.device.angle_deg(), 0.0, 0.1);
  const double centre = rig.motor.angle;
  CHECK(rig.send(Cmd::Save).status == 0);

  Rig next;
  next.flash = rig.flash;
  next.motor.angle = centre + 1.0;
  next.motor.coulomb = 0.02;
  next.motor.cogging = 0;
  next.device.begin();
  next.run_ms(100);
  next.motor.hand_torque = 0.4;       // turn through the index
  for (int n = 0; n < 4000 && !next.device.motor().index_found(); ++n) next.run_ms(1);
  next.motor.hand_torque = 0;
  CHECK(next.device.motor().index_found());
  next.run_ms(2);
  double expected = (next.motor.angle - centre) * 180.0 / M_PI;
  expected -= 360.0 * std::round((expected - next.device.angle_deg()) / 360.0);
  CHECK_NEAR(next.device.angle_deg(), expected, 0.5);
  CHECK(std::fabs(next.device.angle_deg()) < 540.0f);
}

TEST(abort_calibration_keeps_the_old_one) {
  Rig rig;
  CHECK(rig.bring_up());
  const float offset = rig.device.params().f(P_cal_elec_offset);
  CHECK(rig.act(ActionId::CalibrateMotor) == Status::Ok);
  rig.run_ms(6000);
  CHECK(rig.device.state() == State::Calibrating);
  CHECK(rig.act(ActionId::AbortCalibration) == Status::Ok);
  rig.run_ms(100);
  CHECK(!rig.motor.pending.enable);
  CHECK(rig.device.params().f(P_cal_elec_offset) == offset);
  CHECK(rig.act(ActionId::TorqueOn) == Status::Ok);
  rig.run_ms(3000);
  CHECK(rig.device.state() == State::Active);
}

TEST(protocol_hello_and_errors) {
  Rig rig;
  rig.device.begin();
  Frame f = rig.send(Cmd::Hello);
  CHECK(f.cmd == 0x81 && f.seq == 7 && f.status == 0 && f.len == sizeof(HelloReply));
  HelloReply h;
  std::memcpy(&h, f.payload, sizeof(h));
  CHECK(h.protocol_major == 1 && h.protocol_minor == 2 && h.param_count == PARAM_COUNT);
  CHECK(h.input_count == 26 && h.led_count == 14);
  CHECK(std::string(h.name) == "SIM Race PRO 2");

  CHECK(rig.send(Cmd(0x7E)).status == uint8_t(Status::UnknownCommand));
  CHECK(rig.send(Cmd::ParamSet).status == uint8_t(Status::BadLength));
  CHECK(rig.set(0x0999, 1.0f) == Status::UnknownParam);
  CHECK(rig.set(0x0100, 5000.0f) == Status::OutOfRange);
  CHECK(rig.set(0x0100, NAN) == Status::OutOfRange);
  CHECK(rig.set(0x0702, 1.0f) == Status::ReadOnly);
  // One bad entry: nothing changes.
  const ParamEntry two[2] = {{0x0100, ParamValue(900.0f)}, {0x0200, ParamValue(99.0f)}};
  f = rig.send(Cmd::ParamSet, two, sizeof(two));
  ParamError bad;
  std::memcpy(&bad, f.payload, sizeof(bad));
  CHECK(f.status == uint8_t(Status::OutOfRange) && bad.id == 0x0200);
  CHECK(rig.device.params().f(P_steer_range_deg) == 540.0f);
}

TEST(protocol_reads_everything) {
  Rig rig;
  rig.device.begin();
  int seen = 0;
  uint16_t id = 0;
  while (true) {
    const Frame f = rig.send(Cmd::ParamGet, ParamGetRequest{id, 10});
    if (f.len == 0) break;
    for (size_t k = 0; k < f.len / sizeof(ParamEntry); ++k) {
      ParamEntry e;
      std::memcpy(&e, f.payload + k * sizeof(e), sizeof(e));
      CHECK(e.id == PARAM_TABLE[seen].id);
      ++seen;
      id = uint16_t(e.id + 1);
    }
  }
  CHECK(seen == PARAM_COUNT);
  const Frame f = rig.send(Cmd::ParamInfo, ParamInfoRequest{0});
  ParamInfoReply info;
  std::memcpy(&info, f.payload, sizeof(info));
  CHECK(std::string(info.name) == "steer.range_deg" && info.def.f == 540.0f);
}

TEST(settings_survive_and_damage_is_detected) {
  Rig rig;
  rig.device.begin();
  CHECK(rig.set(0x0100, 720.0f) == Status::Ok);
  CHECK(rig.device.params().dirty());
  CHECK(rig.send(Cmd::Save).status == 0);
  CHECK(!rig.device.params().dirty());
  CHECK(rig.set(0x0100, 360.0f) == Status::Ok);
  CHECK(rig.send(Cmd::Reload).status == 0);
  CHECK(rig.device.params().f(P_steer_range_deg) == 720.0f);
  CHECK(rig.send(Cmd::Defaults).status == 0);
  CHECK(rig.device.params().f(P_steer_range_deg) == 540.0f);
  rig.flash_ok = false;
  CHECK(rig.send(Cmd::Save).status == uint8_t(Status::FlashError));

  // An unknown setting from a newer firmware is skipped, the rest is used.
  ParamImage image = rig.flash;
  image.records[3].id = 0x7777;
  image.crc = crc32(image.records, image.count * sizeof(ParamImage::Record));
  Params p;
  CHECK(p.read_image(image));
  CHECK(p.f(P_steer_range_deg) == 720.0f);
  image.records[0].value.i ^= 1;
  CHECK(!p.read_image(image));
}

TEST(live_stream_and_telemetry) {
  Rig rig;
  rig.device.begin();
  rig.control.axis_raw[0] = 40000;
  rig.wheel_raw = 1u << 4;
  rig.run_ms(300);
  CHECK(rig.send(Cmd::Stream, StreamRequest{2}).status == uint8_t(Status::OutOfRange));
  CHECK(rig.send(Cmd::Stream, StreamRequest{10}).status == 0);
  int frames = 0;
  Live l{};
  for (int n = 0; n < 1000; ++n) {
    rig.device.wheel_sample(true, rig.wheel_raw);
    Frame f;
    if (rig.device.poll_live(f)) {
      ++frames;
      CHECK(f.cmd == 0xC0 && f.len == sizeof(Live));
      std::memcpy(&l, f.payload, sizeof(l));
    }
  }
  CHECK(frames >= 98 && frames <= 101);
  CHECK(l.flags & LIVE_WHEEL_ATTACHED);
  CHECK(l.axis_raw[0] == 40000);
  CHECK(l.buttons == 1u << 4);
  CHECK(l.vbus_cv > 2350 && l.vbus_cv < 2450);

  Telemetry t{};
  t.flags = TEL_ABS;
  t.vib_throttle = 255;
  CHECK(rig.send(Cmd::Telemetry, t).cmd == 0);  // no reply
  rig.run_ms(5);
  CHECK(rig.device.vibration(0) > 0.4f);
  // Configurators for protocol 1.0 send a shorter struct.
  rig.run_ms(900);
  Frame old = {};
  old.cmd = uint8_t(Cmd::Telemetry);
  old.len = TELEMETRY_SIZE_1_0;
  std::memcpy(old.payload, &t, old.len);
  Frame reply;
  CHECK(!rig.device.on_config_frame(old, reply));
  rig.run_ms(500);
  CHECK(rig.device.vibration(0) > 0.4f);
  rig.run_ms(1100);
  CHECK(rig.device.vibration(0) == 0.0f);  // PC gone quiet
}

TEST(wheel_buttons_drive_settings) {
  Rig rig;
  rig.device.begin();
  rig.run_ms(300);
  const float gain = rig.device.params().f(P_ffb_gain);
  const uint8_t forward[] = {1, 3, 2, 0};
  for (uint8_t ab : forward) {
    rig.wheel_raw = uint32_t(ab) << RAW_ENC2_A;
    rig.run_ms(3);
  }
  rig.run_ms(50);
  CHECK_NEAR(rig.device.params().f(P_ffb_gain), gain + 0.05, 1e-4);
  rig.wheel_raw = 1u << RAW_ENC2_PUSH;
  rig.run_ms(50);
  CHECK(rig.device.params().i(P_display_page) == 1);
}
