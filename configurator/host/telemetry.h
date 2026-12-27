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
