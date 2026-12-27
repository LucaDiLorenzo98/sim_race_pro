// Telemetry of the games SimRacePro 3.2.0 supports, read the same way but
// without its virtual gamepad: the v2 wheel is a game controller by itself.
// Shared-memory layouts come from ../../src; packet layouts are read by offset.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _USE_MATH_DEFINES
#include "telemetry.h"

#include <winsock2.h>
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "../../src/ACC.h"
#include "../../src/SCSSharedMemory.h"
#include "../../src/SharedMemory.h"
#include "../../src/irsdk_minimal.h"
#include "../../src/r3e.h"

using Clock = std::chrono::steady_clock;

namespace {

constexpr float G = 9.81f;
float clamp01(float x) { return x > 0 ? std::min(x, 1.0f) : 0.0f; }

// ── Sources ──────────────────────────────────────────────────────────────

// A named file mapping of another program, read-only.
class Shared {
 public:
  Shared(std::vector<const wchar_t*> names, size_t size) : names_(std::move(names)), size_(size) {}
  ~Shared() {
    if (view_) UnmapViewOfFile(view_);
    if (map_) CloseHandle(map_);
  }
  const char* get() {
    for (size_t i = 0; !map_ && i < names_.size(); i++) map_ = OpenFileMappingW(FILE_MAP_READ, FALSE, names_[i]);
    if (map_ && !view_) view_ = static_cast<const char*>(MapViewOfFile(map_, FILE_MAP_READ, 0, 0, size_));
    if (map_ && !view_) { CloseHandle(map_); map_ = nullptr; }
    return view_;
  }

 private:
  std::vector<const wchar_t*> names_;
  size_t size_;
  HANDLE map_ = nullptr;
  const char* view_ = nullptr;
};

// A UDP port games send to. The last useful packet of each poll wins.
class UdpReader : public Reader {
 public:
  explicit UdpReader(uint16_t port) {
    sock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(port);
    BOOL reuse = TRUE;
    setsockopt(sock_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(&reuse), sizeof reuse);
    u_long nonBlocking = 1;
    ioctlsocket(sock_, FIONBIO, &nonBlocking);
    bind(sock_, reinterpret_cast<sockaddr*>(&a), sizeof a);
  }
  ~UdpReader() override { closesocket(sock_); }

  bool read(Telemetry& t) override {
    bool any = false;
    for (;;) {
      size_ = recv(sock_, packet_, sizeof packet_, 0);
      if (size_ <= 0) return any;
      any |= parse(t);
    }
  }

 protected:
  virtual bool parse(Telemetry& t) = 0;
  template <class T> T at(int offset) const {
    T v{};
    if (offset >= 0 && offset + static_cast<int>(sizeof(T)) <= size_) std::memcpy(&v, packet_ + offset, sizeof(T));
    return v;
  }
  int size_ = 0;

 private:
  SOCKET sock_;
  char packet_[2048];
};

// Turns suspension travel into speed. The game writes at its own pace: a
// sample seen twice keeps the last value instead of reading as "still".
class SuspensionSpeed {
 public:
  float update(int packet, const float travel[4]) {
    const auto now = Clock::now();
    if (packet == packet_) return last_;
    const float dt = std::chrono::duration<float>(now - at_).count();
    float fastest = 0;
    for (int i = 0; i < 4; i++) fastest = std::max(fastest, std::fabs(travel[i] - travel_[i]));
    last_ = packet_ >= 0 && dt > 0.0005f && dt < 0.1f ? fastest / dt : 0;
    std::copy(travel, travel + 4, travel_);
    at_ = now;
    packet_ = packet;
    return last_;
  }

 private:
  int packet_ = -1;
  float travel_[4]{}, last_ = 0;
  Clock::time_point at_;
};

float fastest(float a, float b, float c, float d) {
  return std::max({std::fabs(a), std::fabs(b), std::fabs(c), std::fabs(d)});
}

// ── Games ────────────────────────────────────────────────────────────────

// Compares the lap being driven with the best one, metre by metre.
class LapDelta {
 public:
  void reset() { best_.clear(); now_.clear(); bestMs_ = 0; whole_ = false; }
  // `metres` from the line, negative before the first crossing. Returns ms, 0 = not known.
  int update(float metres, int lapMs, bool valid) {
    if (!(metres >= 0) || metres > 30000) return 0;
    const auto step = static_cast<size_t>(metres / STEP);
    if (step + 20 < now_.size() || (step < now_.size() && lapMs < now_.back())) {  // over the line, or back to the pits
      now_.clear();
      whole_ = step < 5;
    } else if (now_.empty()) {
      whole_ = step < 5;
    }
    valid_ = valid;
    while (now_.size() <= step) now_.push_back(lapMs);
    return step < best_.size() ? lapMs - best_[step] : 0;
  }
  // Call before update() when the game reports a finished lap.
  void finished(int ms) {
    if (whole_ && valid_ && ms > 0 && (!bestMs_ || ms < bestMs_)) { best_ = now_; bestMs_ = ms; }
    now_.clear();
    whole_ = true;
  }

 private:
  static constexpr float STEP = 10;
  std::vector<int> best_, now_;
  int bestMs_ = 0;
  bool whole_ = false, valid_ = false;
};

// F1 2018 and later, UDP 20777. The header grew in 2019, 2020 and 2023. What
// only the display shows (laps, tyres, energy) is read from 2022 on.
class F1 : public UdpReader {
 public:
  F1() : UdpReader(20777) {}

 private:
  bool parse(Telemetry& t) override {
    const int year = at<uint16_t>(0);
    if (year < 2018 || year > 2100) return false;
    const int header = year >= 2023 ? 29 : year >= 2020 ? 24 : year == 2019 ? 23 : 21;
    const int id = at<uint8_t>(year >= 2023 ? 6 : year >= 2019 ? 5 : 3);
    const int player = at<uint8_t>(year >= 2023 ? 27 : year >= 2019 ? 22 : 20);
    if (id != 6) {
      if (year >= 2022) details(id, year, header, player);
      return false;
    }
    const int car = year >= 2026 ? 59 : year >= 2021 ? 60 : year == 2020 ? 58 : year == 2019 ? 66 : 53;
    const int p = header + player * car;
    if (p + 22 > size_) return false;
    const int maxRpm = more_.rpmMax;
    t = more_;
    t.speed = at<uint16_t>(p);
    if (year == 2018) {  // percentages in single bytes
      t.throttle = at<uint8_t>(p + 2) / 100.0f;
      t.brake = at<uint8_t>(p + 4) / 100.0f;
      t.gear = at<int8_t>(p + 6);
      t.rpm = at<uint16_t>(p + 7);
    } else {
      t.throttle = at<float>(p + 2);
      t.brake = at<float>(p + 10);
      t.gear = at<int8_t>(p + 15);
      t.rpm = at<uint16_t>(p + 16);
    }
    if (year >= 2022) {
      t.drs = at<uint8_t>(p + 18) != 0 || straight_;
      for (int n = 0; n < 4; n++) t.tyres[n] = at<uint8_t>(p + 34 + (n + 2) % 4);  // the game starts from the rear
    }
    t.rpmMax = maxRpm > 0 ? maxRpm : 15000;
    return true;
  }

  // The other packets come at their own pace: they are kept for the next car telemetry.
  void details(int id, int year, int header, int player) {
    const uint64_t session = at<uint64_t>(year >= 2023 ? 7 : 6);
    if (session != session_) {
      session_ = session;
      more_ = {};
      delta_.reset();
      straight_ = overtake_ = false;
      harvested_ = -1;
    }
    const int cars = year >= 2026 ? 24 : 22;
    const auto start = [&](int size) { const int p = header + player * size; return p + size <= size_ ? p : 0; };
    if (id == 1) {
      const int laps = at<uint8_t>(header + 3);
      more_.laps = laps > 1 ? laps : 0;
    } else if (id == 2) {
      const int size = year >= 2024 ? 57 : year == 2023 ? 50 : 43, p = start(size);
      if (!p) return;
      const int distance = year >= 2024 ? 20 : year == 2023 ? 18 : 12, last = at<int32_t>(p), lap = at<uint8_t>(p + distance + 13);
      if (more_.lap && lap == more_.lap + 1) delta_.finished(last);
      more_.lastMs = last;
      more_.lapMs = at<int32_t>(p + 4);
      more_.position = at<uint8_t>(p + distance + 12);
      more_.lap = lap;
      more_.deltaMs = delta_.update(at<float>(p + distance), more_.lapMs, at<uint8_t>(p + distance + 17) == 0);
    } else if (id == 7) {
      const int size = year >= 2026 ? 59 : year >= 2023 ? 55 : 47, p = start(size);
      if (!p || size_ < header + cars * size) return;
      more_.tcLevel = at<uint8_t>(p);
      more_.absLevel = at<uint8_t>(p + 1);
      more_.brakeBias = at<uint8_t>(p + 3);
      more_.limiter = at<uint8_t>(p + 4) != 0;
      more_.fuel = at<float>(p + 5);
      more_.fuelLaps = at<float>(p + 13);
      more_.rpmMax = at<uint16_t>(p + 17);
      const int tyre = at<uint8_t>(p + 26);
      more_.compound = tyre == 16 || tyre == 19 || tyre == 20 ? 1 : tyre == 17 || tyre == 21 ? 2 : tyre == 18 || tyre == 22 ? 3
                     : tyre == 7 ? 4 : tyre == 8 || tyre == 15 ? 5 : 0;
      const int energy = year >= 2023 ? 37 : 29;
      const float store = at<float>(p + energy), power = year >= 2023 ? at<float>(p + 33) : 0;
      deploy_ = at<uint8_t>(p + energy + 4) == 3;
      more_.boost = deploy_ || overtake_;
      more_.ers = store > 0 || power > 0;
      more_.battery = store / 4e6f;
      // The game gives the power out; the power in comes from the energy counted so far.
      const float seconds = at<float>(year >= 2023 ? 15 : 14), harvested = at<float>(p + energy + 5), full = regulations2026_ ? 350e3f : 120e3f;
      const float dt = seconds - harvestedAt_;
      if (power > 0) more_.mguk = power / full;
      else if (harvested_ >= 0 && dt > 0.01f && dt < 1) more_.mguk = -std::max(0.0f, harvested - harvested_) / dt / full;
      else if (dt >= 1 || dt < 0) more_.mguk = 0;
      harvested_ = harvested;
      harvestedAt_ = seconds;
    } else if (id == 11) {  // lap history of one car at a time
      const int lap = at<uint8_t>(header + 3), size = year >= 2023 ? 14 : 11;
      if (at<uint8_t>(header) == player && lap >= 1 && lap <= 100) more_.bestMs = at<int32_t>(header + 7 + (lap - 1) * size);
    } else if (id == 16 && year >= 2026) {
      const int p = start(10);
      if (!p) return;
      straight_ = at<uint8_t>(p) == 1;
      overtake_ = at<uint8_t>(p + 5) != 0;
      regulations2026_ = at<uint8_t>(p + 8) != 0;
      more_.boost = deploy_ || overtake_;
    }
  }

  Telemetry more_;
  LapDelta delta_;
  uint64_t session_ = 0;
  bool straight_ = false, overtake_ = false, deploy_ = false, regulations2026_ = false;
  float harvested_ = -1, harvestedAt_ = 0;
};

// Forza Motorsport 7 / 2023 and Horizon 4 / 5 / 6, UDP 5300, "Dash" format.
class Forza : public UdpReader {
 public:
  Forza() : UdpReader(5300) {}

 private:
  bool parse(Telemetry& t) override {
    if (size_ < 232) return false;
    t.paused = at<int32_t>(0) == 0;
    if (t.paused) return true;
    t.rpmMax = static_cast<int>(at<float>(8));
    t.rpm = static_cast<int>(at<float>(16));
    t.latG = at<float>(20) / G;
    t.surface = clamp01(fastest(at<float>(148), at<float>(152), at<float>(156), at<float>(160)));  // SurfaceRumble
    const float vx = at<float>(32), vz = at<float>(40);
    t.speed = std::sqrt(vx * vx + vz * vz) * 3.6f;
    // Horizon puts 12 bytes more before the part only "Dash" has.
    const int dash = size_ >= 311 ? 232 + (size_ >= 323 && size_ <= 324 ? 12 : 0) : 0;
    if (dash) {
      t.speed = at<float>(dash + 12) * 3.6f;
      t.throttle = at<uint8_t>(dash + 71) / 255.0f;
      t.brake = at<uint8_t>(dash + 72) / 255.0f;
      const int gear = at<uint8_t>(dash + 75);  // 0 = R, 11 = changing
      if (gear != 11) t.gear = gear == 0 ? -1 : gear;
    }
    return true;
  }
};

// Codemasters "extradata=3" packets, UDP 20777: DiRT and GRID Autosport.
class Codemasters : public UdpReader {
 public:
  Codemasters() : UdpReader(20777) {}

 private:
  bool parse(Telemetry& t) override {
    if (size_ < 152) return false;
    const float speed = at<float>(28) * 3.6f, rpm = at<float>(148) * 10;
    if (!(rpm <= 25000 && std::fabs(speed) <= 500)) return false;
    t.speed = speed;
    t.rpm = static_cast<int>(rpm);
    t.rpmMax = static_cast<int>(at<float>(252) * 10);  // 0 in the shorter packets
    const int gear = static_cast<int>(std::lround(at<float>(132)));
    t.gear = gear == 10 || gear < 0 ? -1 : gear;
    t.throttle = at<float>(116);
    t.brake = at<float>(124);
    t.latG = at<float>(136);
    // The suspension speeds are in mm/s.
    t.surface = clamp01(fastest(at<float>(84), at<float>(88), at<float>(92), at<float>(96)) / 2000);
    return true;
  }
};

// BeamNG.drive, OutGauge on UDP 4444.
class BeamNG : public UdpReader {
 public:
  BeamNG() : UdpReader(4444) {}

 private:
  bool parse(Telemetry& t) override {
    if (size_ < 92) return false;
    t.gear = at<uint8_t>(10) - 1;  // 0 = R, 1 = N
    t.speed = at<float>(12) * 3.6f;
    t.rpm = static_cast<int>(at<float>(16));
    const uint32_t lights = at<uint32_t>(44);
    t.tc = lights & 0x10;
    t.abs = lights & 0x400;
    t.throttle = at<float>(48);
    t.brake = at<float>(52);
    return t.rpm <= 25000;
  }
};

class Ams2 : public Reader {
 public:
  bool read(Telemetry& t) override {
    auto* live = reinterpret_cast<const volatile SharedMemory*>(mem_.get());
    if (!live) return false;
    const unsigned seq = live->mSequenceNumber;
    if (seq & 1) return false;  // being written
    std::memcpy(&copy_, const_cast<const SharedMemory*>(live), sizeof copy_);
    if (live->mSequenceNumber != seq || copy_.mVersion < 10) return false;
    const auto state = copy_.mGameState;
    if (state != GAME_INGAME_PLAYING && state != GAME_INGAME_PAUSED && state != GAME_INGAME_INMENU_TIME_TICKING) return false;
    if (copy_.mRpm > 25000 || copy_.mSpeed > 278) return false;
    t.paused = state != GAME_INGAME_PLAYING;
    t.speed = copy_.mSpeed * 3.6f;
    t.rpm = static_cast<int>(copy_.mRpm);
    t.rpmMax = static_cast<int>(copy_.mMaxRPM);
    t.gear = copy_.mGear;
    t.throttle = copy_.mThrottle;
    t.brake = copy_.mBrake;
    t.latG = copy_.mLocalAcceleration[VEC_X] / G;
    t.abs = copy_.mAntiLockActive;
    t.tc = false;  // the game only tells that the aid is switched on
    return true;
  }

 private:
  Shared mem_{{L"$pcars2$"}, sizeof(SharedMemory)};
  SharedMemory copy_{};
};

class RaceRoom : public Reader {
 public:
  bool read(Telemetry& t) override {
    auto* p = reinterpret_cast<const r3e_shared*>(mem_.get());
    if (!p || p->version_major != R3E_VERSION_MAJOR || p->game_in_menus) return false;
    const float toRpm = 60 / (2 * static_cast<float>(M_PI));
    t.paused = p->game_paused != 0;
    t.speed = p->car_speed * 3.6f;
    t.rpm = static_cast<int>(p->engine_rps * toRpm);
    t.rpmMax = static_cast<int>(p->max_engine_rps * toRpm);
    t.gear = p->gear < -1 ? 0 : p->gear;
    t.throttle = p->throttle;
    t.brake = p->brake;
    t.latG = static_cast<float>(p->player.local_g_force.x);
    t.abs = p->aid_settings.abs == 5;
    t.tc = p->aid_settings.tc == 5;
    const auto& v = p->player.suspension_velocity;
    t.surface = clamp01(fastest(float(v[0]), float(v[1]), float(v[2]), float(v[3])) / 2);
    return t.rpm >= 0 && t.rpm < 25000;
  }

 private:
  Shared mem_{{L"$R3E", L"Local\\$R3E"}, sizeof(r3e_shared)};
};

// Assetto Corsa and Assetto Corsa Competizione share names and layout.
class Assetto : public Reader {
 public:
  explicit Assetto(bool competizione) : competizione_(competizione) {}
  bool read(Telemetry& t) override {
    auto* ph = reinterpret_cast<const SPageFilePhysics*>(physics_.get());
    auto* gr = reinterpret_cast<const SPageFileGraphic*>(graphics_.get());
    auto* st = reinterpret_cast<const SPageFileStatic*>(static_.get());
    if (!ph || !gr || !st || (gr->status != AC_LIVE && gr->status != AC_PAUSE)) return false;
    if (ph->rpms > 25000 || ph->speedKmh > 1000) return false;
    t.paused = gr->status == AC_PAUSE;
    t.speed = ph->speedKmh;
    t.rpm = ph->rpms;
    t.rpmMax = ph->currentMaxRpm > 0 ? ph->currentMaxRpm : st->maxRpm;
    t.gear = ph->gear - 1;
    t.throttle = ph->gas;
    t.brake = ph->brake;
    t.latG = ph->accG[0];
    t.abs = ph->absInAction != 0;
    t.tc = ph->tcinAction != 0;
    float slip = 0;
    for (float s : ph->wheelSlip) slip = std::max(slip, std::fabs(s));
    const auto time = [](int ms) { return ms > 0 && ms < 6000000 ? ms : 0; };  // huge = no lap yet
    t.lapMs = time(gr->iCurrentTime);
    t.lastMs = time(gr->iLastTime);
    t.bestMs = time(gr->iBestTime);
    t.position = gr->position;
    t.lap = gr->completedLaps + 1;
    t.laps = std::clamp(gr->numberOfLaps, 0, 999);
    t.fuel = ph->fuel;
    t.limiter = ph->pitLimiterOn != 0;
    t.drs = ph->drs > 0;
    for (int n = 0; n < 4; n++) t.tyres[n] = static_cast<int>(std::lround(std::clamp(ph->tyreCoreTemperature[n], 0.0f, 255.0f)));
    if (competizione_) {
      // From here on the first Assetto Corsa has another layout. The brake bias
      // is left out: ACC gives it with an offset that changes with the car.
      t.tcLevel = std::clamp(gr->TC, 0, 99);
      t.absLevel = std::clamp(gr->ABS, 0, 99);
      float perLap;  // declared as an int in ACC.h, written as a float by the game
      std::memcpy(&perLap, &gr->fuelXLap, sizeof perLap);
      t.fuelLaps = perLap > 0.01f && perLap < 100 ? ph->fuel / perLap : 0;
    } else {
      t.brakeBias = ph->brakeBias > 0 && ph->brakeBias < 1 ? ph->brakeBias * 100 : 0;
    }
    t.surface = clamp01(std::max(suspension_.update(ph->packetId, ph->suspensionTravel) / 2, slip / 8));
    return true;
  }

 private:
  Shared physics_{{L"Local\\acpmf_physics"}, sizeof(SPageFilePhysics)};
  Shared graphics_{{L"Local\\acpmf_graphics"}, sizeof(SPageFileGraphic)};
  Shared static_{{L"Local\\acpmf_static"}, sizeof(SPageFileStatic)};
  SuspensionSpeed suspension_;
  bool competizione_;
};

class IRacing : public Reader {
 public:
  bool read(Telemetry& t) override {
    const char* base = mem_.get();
    auto* h = reinterpret_cast<const irsdk_header*>(base);
    if (!h || !(h->status & IRSDK_STCONNECTED)) { vars_ = 0; return false; }
    if (vars_ != h->numVars) find(base, *h);
    int latest = 0;
    for (int i = 1; i < std::min(h->numBuf, IRSDK_MAX_BUFS); i++)
      if (h->varBuf[i].tickCount > h->varBuf[latest].tickCount) latest = i;
    const char* data = base + h->varBuf[latest].bufOffset;
    t.rpm = static_cast<int>(value<float>(data, Rpm));
    if (t.rpm <= 0 || t.rpm > 25000) return false;
    t.speed = value<float>(data, Speed) * 3.6f;
    t.gear = value<int32_t>(data, Gear);
    t.throttle = value<float>(data, Throttle);
    t.brake = value<float>(data, Brake);
    t.latG = value<float>(data, LatAccel) / G;
    t.rpmMax = static_cast<int>(value<float>(data, BlinkRpm));
    t.abs = value<bool>(data, AbsActive);
    t.paused = !value<bool>(data, OnTrack);
    return true;
  }

 private:
  enum Var { Rpm, Speed, Gear, Throttle, Brake, LatAccel, BlinkRpm, AbsActive, OnTrack, Count };
  void find(const char* base, const irsdk_header& h) {
    static const char* const names[Count] = {"RPM", "Speed", "Gear", "Throttle", "Brake", "LatAccel",
                                             "PlayerCarSLBlinkRPM", "BrakeABSactive", "IsOnTrack"};
    std::fill(offsets_, offsets_ + Count, -1);
    // 144 bytes each: type, offset, count, a flag and three of padding, name.
    // irsdk_varHeader in ../../src has the name three bytes too early.
    for (int i = 0; i < h.numVars; i++) {
      const char* v = base + h.varHeaderOffset + i * 144;
      for (int n = 0; n < Count; n++)
        if (!std::strncmp(v + 16, names[n], IRSDK_MAX_STRING)) std::memcpy(&offsets_[n], v + 4, 4);
    }
    vars_ = h.numVars;
  }
  template <class T> T value(const char* data, Var v) const {
    T out{};
    if (offsets_[v] >= 0) std::memcpy(&out, data + offsets_[v], sizeof(T));
    return out;
  }
  Shared mem_{{L"Local\\IRSDKMemMapFileName"}, 0};
  int vars_ = 0;
  int offsets_[Count];
};

class EaWrc : public Reader {
 public:
  bool read(Telemetry& t) override {
#pragma pack(push, 1)
    struct Layout {
      uint32_t sequence, version;
      int32_t gear;  // 0 = R, 1 = N
      float velocity[3], acceleration[3];  // left, up, forward
      int32_t idleRpm, maxRpm, rpm;
    };
#pragma pack(pop)
    const char* p = mem_.get();
    if (!p) return false;
    Layout w;
    std::memcpy(&w, p, sizeof w);
    if (w.sequence & 1 || w.version < 1 || w.rpm > 20000) return false;
    t.speed = std::hypot(w.velocity[0], w.velocity[2]) * 3.6f;
    t.rpm = w.rpm;
    t.rpmMax = w.maxRpm;
    t.gear = w.gear - 1;
    t.latG = w.acceleration[0] / G;
    return t.speed <= 400;
  }

 private:
  Shared mem_{{L"Local\\WRC-8wSotWzFKAhBlbW10ZJBKaWMdWszbBXg"}, 0};
};

// Euro Truck Simulator 2 and American Truck Simulator, with scs-sdk-plugin.
class Trucks : public Reader {
 public:
  bool read(Telemetry& t) override {
    auto* p = reinterpret_cast<const SCSGameState*>(mem_.get());
    if (!p || !p->sdkActive || p->scs_values.telemetry_plugin_revision < 10) return false;
    t.paused = p->paused;
    t.speed = std::fabs(p->speed) * 3.6f;
    t.rpm = static_cast<int>(p->engineRpm);
    t.rpmMax = p->engineRpmMax > 0 ? static_cast<int>(p->engineRpmMax) : 2500;
    t.gear = p->gearDashboard;
    t.throttle = p->userThrottle;
    t.brake = p->userBrake;
    t.latG = p->accelerationX / G;
    return t.speed <= 300 && t.rpm <= 10000;
  }

 private:
  Shared mem_{{L"Local\\SCSTelemetry", L"SCSTelemetry"}, sizeof(SCSGameState)};
};

// rFactor 2 and Le Mans Ultimate, with rF2SharedMemoryMapPlugin. The first
// vehicle is taken as the player's, as SimRacePro 3.2.0 does.
class RFactor2 : public Reader {
 public:
  bool read(Telemetry& t) override {
    const char* p = mem_.get();
    if (!p || get<uint32_t>(p, 0) != get<uint32_t>(p, 4) || get<int32_t>(p, 12) <= 0) return false;
    const char* car = p + 16;  // rF2VehicleTelemetry, 4-byte packing
    t.rpm = static_cast<int>(get<double>(car, 356));
    if (t.rpm <= 0 || t.rpm > 25000) return false;
    t.rpmMax = static_cast<int>(get<double>(car, 532));
    t.gear = get<int32_t>(car, 352);
    t.speed = static_cast<float>(std::hypot(get<double>(car, 184), get<double>(car, 200))) * 3.6f;
    t.latG = static_cast<float>(get<double>(car, 208)) / G;
    t.throttle = static_cast<float>(get<double>(car, 388));
    t.brake = static_cast<float>(get<double>(car, 396));
    return true;
  }

 private:
  template <class T> static T get(const char* p, int offset) { T v; std::memcpy(&v, p + offset, sizeof v); return v; }
  Shared mem_{{L"$rFactor2SMMP_Telemetry$"}, 0};
};

template <class T> std::unique_ptr<Reader> make() { return std::make_unique<T>(); }

struct Game {
  const char* name;
  std::vector<const wchar_t*> exes;
  std::unique_ptr<Reader> (*open)();
};
const std::vector<Game>& games() {
  static const std::vector<Game> list = {
      {"F1", {L"F1_25.exe", L"F1_24.exe", L"F1_23.exe", L"F1_22.exe", L"F1_2021.exe", L"F1_2021_dx12.exe", L"F1_2020.exe",
              L"F1_2020_dx12.exe", L"F1_2019.exe", L"F1_2019_dx12.exe", L"F1_2018.exe", L"F1_2018_dx12.exe"}, make<F1>},
      {"AMS2", {L"pcars2.exe", L"pcars3.exe", L"ams2avx.exe", L"ams2.exe"}, make<Ams2>},
      {"RaceRoom", {L"RRRE.exe", L"RRRE64.exe"}, make<RaceRoom>},
      {"ACC", {L"AC2-Win64-Shipping.exe"}, [] { return std::unique_ptr<Reader>(new Assetto(true)); }},
      {"Forza", {L"ForzaMotorsport.exe", L"ForzaHorizon6.exe", L"ForzaHorizon5.exe", L"ForzaHorizon4.exe"}, make<Forza>},
      {"Assetto Corsa", {L"acs.exe"}, [] { return std::unique_ptr<Reader>(new Assetto(false)); }},
      {"iRacing", {L"iRacingSim64DX11.exe", L"iRacingSim64.exe"}, make<IRacing>},
      {"DiRT Rally", {L"dirtrally2.exe", L"dirtrally.exe", L"dirt4.exe", L"dirt3game.exe", L"dirt3.exe", L"dirt2.exe",
                      L"dirt2_game.exe", L"drt.exe", L"dirt5.exe"}, make<Codemasters>},
      {"GRID Autosport", {L"GRID_Autosport.exe", L"gridautosport.exe", L"GRIDAutosport_avx.exe"}, make<Codemasters>},
      {"EA WRC", {L"WRC.exe", L"WRCGenerations.exe"}, make<EaWrc>},
      {"ETS2/ATS", {L"eurotrucks2.exe", L"Euro Truck Simulator 2.exe", L"amtrucks.exe", L"American Truck Simulator.exe"}, make<Trucks>},
      {"BeamNG", {L"BeamNG.drive.x64.exe", L"BeamNG.Drive.exe"}, make<BeamNG>},
      {"rFactor 2", {L"rFactor2.exe", L"LeMansUltimate.exe", L"Le Mans Ultimate.exe"}, make<RFactor2>},
  };
  return list;
}

int findGame() {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return -1;
  int found = -1;
  PROCESSENTRY32W e{};
  e.dwSize = sizeof e;
  for (BOOL ok = Process32FirstW(snap, &e); ok && found < 0; ok = Process32NextW(snap, &e))
    for (size_t i = 0; i < games().size() && found < 0; i++)
      for (auto* exe : games()[i].exes)
        if (!_wcsicmp(exe, e.szExeFile)) found = static_cast<int>(i);
  CloseHandle(snap);
  return found;
}

}  // namespace

// ── GameWatch ────────────────────────────────────────────────────────────

GameWatch::GameWatch() = default;
GameWatch::~GameWatch() = default;

const char* GameWatch::game() const { return running_ < 0 ? "" : games()[running_].name; }
const Telemetry* GameWatch::telemetry() const { return have_ ? &now_ : nullptr; }
void GameWatch::force(const std::string& game) { forced_ = game; }

void GameWatch::open(int index) {
  running_ = index;
  reader_.reset();  // frees the UDP port before the next game wants it
  if (index >= 0) reader_ = games()[index].open();
  have_ = false;
  peakRpm_ = 0;
  now_ = {};
  now_.game = game();
}

void GameWatch::detect() {
  int found = -1;
  if (forced_.empty()) found = findGame();
  else for (size_t i = 0; i < games().size(); i++) if (forced_ == games()[i].name) found = static_cast<int>(i);
  if (found != running_) open(found);
}

void GameWatch::poll() {
  const auto now = Clock::now();
  if (now - checked_ > std::chrono::seconds(1)) {
    checked_ = now;
    detect();
  }
  if (!reader_) return;
  Telemetry next = now_;
  next.paused = false;
  if (reader_->read(next)) {
    next.game = game();
    next.throttle = clamp01(next.throttle);
    next.brake = clamp01(next.brake);
    // Some games do not tell the limit: use the highest seen, once it is one.
    peakRpm_ = std::max(peakRpm_, next.rpm);
    if (next.rpmMax <= 0) next.rpmMax = std::max(peakRpm_, 7000);
    now_ = next;
    have_ = true;
    received_ = now;
  } else if (now - received_ > std::chrono::seconds(3)) {
    have_ = false;
  } else if (now - received_ > std::chrono::milliseconds(300)) {
    now_.paused = true;  // UDP games go quiet when paused
    now_.abs = now_.tc = false;
    now_.surface = 0;
  }
}

std::string GameWatch::json(const Telemetry* t) {
  if (!t) return "null";
  char s[800];
  const auto finite = [](float x) { return std::isfinite(x) ? x : 0.0f; };
  const auto yes = [](bool b) { return b ? "true" : "false"; };
  std::snprintf(s, sizeof s,
                "{\"game\":\"%s\",\"paused\":%s,\"rpm\":%d,\"rpmMax\":%d,\"gear\":%d,\"speed\":%.1f,\"throttle\":%.3f,"
                "\"brake\":%.3f,\"latG\":%.2f,\"abs\":%s,\"tc\":%s,\"limiter\":%s,\"drs\":%s,\"ers\":%s,\"boost\":%s,"
                "\"battery\":%.3f,\"mguk\":%.3f,\"compound\":%d,\"position\":%d,\"lap\":%d,\"laps\":%d,\"lapMs\":%d,"
                "\"lastMs\":%d,\"bestMs\":%d,\"deltaMs\":%d,\"fuel\":%.2f,\"fuelLaps\":%.2f,\"tcLevel\":%d,\"absLevel\":%d,"
                "\"brakeBias\":%.1f,\"tyres\":[%d,%d,%d,%d]}",
                t->game, yes(t->paused), t->rpm, t->rpmMax, t->gear, finite(t->speed), finite(t->throttle), finite(t->brake),
                finite(t->latG), yes(t->abs), yes(t->tc), yes(t->limiter), yes(t->drs), yes(t->ers), yes(t->boost),
                std::clamp(finite(t->battery), 0.0f, 1.0f), std::clamp(finite(t->mguk), -1.0f, 1.0f), t->compound, t->position,
                t->lap, t->laps, t->lapMs, t->lastMs, t->bestMs, t->deltaMs, finite(t->fuel), finite(t->fuelLaps), t->tcLevel,
                t->absLevel, finite(t->brakeBias), t->tyres[0], t->tyres[1], t->tyres[2], t->tyres[3]);
  return s;
}
