#pragma once
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// Live data of the running game, in the units the page and the board want.
struct Telemetry {
  const char* game = "";   // the names in src/config.ts, GAMES
  bool paused = false;
  int rpm = 0, rpmMax = 0; // rpmMax 0 = the game does not tell
  int gear = 0;            // -1 = R, 0 = N
  float speed = 0;         // km/h
  float throttle = 0, brake = 0;  // 0..1
  float latG = 0;
  bool abs = false, tc = false;
  float surface = 0;       // 0..1, how rough the road is under the wheels
  // For the display; 0 or false = the game does not tell.
  bool limiter = false;    // pit limiter
  bool drs = false;        // wing open
  bool ers = false;        // battery and mguk are real
  bool boost = false;      // overtake mode in use
  float battery = 0;       // 0..1
  float mguk = 0;          // -1 = harvesting at full power, 1 = pushing
  int compound = 0;        // 1 soft, 2 medium, 3 hard, 4 intermediate, 5 wet
  int position = 0, lap = 0, laps = 0;
  int lapMs = 0, lastMs = 0, bestMs = 0;
  int deltaMs = 0;         // against the best lap, negative = faster
  float fuel = 0;          // litres or kg, as the game counts it
  float fuelLaps = 0;
  int tcLevel = 0, absLevel = 0;
  float brakeBias = 0;     // % at the front
  int tyres[4] = {};       // °C: front left, front right, rear left, rear right
};

// Reads one game. Opened when its process starts, destroyed when it ends.
class Reader {
 public:
  virtual ~Reader() = default;
  // False when the game has sent nothing new worth showing.
  virtual bool read(Telemetry& t) = 0;
};

// Finds the running game and reads it. Call poll() from one thread.
class GameWatch {
 public:
  GameWatch();
  ~GameWatch();
  void poll();
  const char* game() const;            // "" when none is running
  const Telemetry* telemetry() const;  // null in menus and with no game
  static std::string json(const Telemetry* t);
  // For the tests: behaves as if this game were running.
  void force(const std::string& game);

 private:
  void detect();
  void open(int index);
  int running_ = -1;
  std::string forced_;
  std::unique_ptr<Reader> reader_;
  Telemetry now_;
  bool have_ = false;
  int peakRpm_ = 0;
  std::chrono::steady_clock::time_point checked_, received_;
};
