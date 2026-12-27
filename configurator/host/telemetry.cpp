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

// F1 2018 and later, UDP 20777. The header grew in 2019, 2020 and 2023.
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
    if (id != 6) return false;  // car telemetry
    const int car = year >= 2021 ? 60 : year == 2020 ? 58 : year == 2019 ? 66 : 53;
    const int p = header + player * car;
    if (p + 22 > size_) return false;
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
    t.rpmMax = 15000;
    return true;
  }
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
    t.surface = clamp01(std::max(suspension_.update(ph->packetId, ph->suspensionTravel) / 2, slip / 8));
    return true;
  }

 private:
  Shared physics_{{L"Local\\acpmf_physics"}, sizeof(SPageFilePhysics)};
  Shared graphics_{{L"Local\\acpmf_graphics"}, sizeof(int) * 2};
  Shared static_{{L"Local\\acpmf_static"}, sizeof(SPageFileStatic)};
  SuspensionSpeed suspension_;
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
      {"ACC", {L"AC2-Win64-Shipping.exe"}, make<Assetto>},
      {"Forza", {L"ForzaMotorsport.exe", L"ForzaHorizon6.exe", L"ForzaHorizon5.exe", L"ForzaHorizon4.exe"}, make<Forza>},
      {"Assetto Corsa", {L"acs.exe"}, make<Assetto>},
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
  char s[320];
  const auto finite = [](float x) { return std::isfinite(x) ? x : 0.0f; };
  std::snprintf(s, sizeof s,
                "{\"game\":\"%s\",\"paused\":%s,\"rpm\":%d,\"rpmMax\":%d,\"gear\":%d,\"speed\":%.1f,\"throttle\":%.3f,"
                "\"brake\":%.3f,\"latG\":%.2f,\"abs\":%s,\"tc\":%s}",
                t->game, t->paused ? "true" : "false", t->rpm, t->rpmMax, t->gear, finite(t->speed), finite(t->throttle),
                finite(t->brake), finite(t->latG), t->abs ? "true" : "false", t->tc ? "true" : "false");
  return s;
}
