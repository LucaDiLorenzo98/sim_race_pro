#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

using BoardFrame = std::array<uint8_t, 64>;

// The configuration interface of the board (firmware-v2/docs/PROTOCOL.md):
// finds it, reopens it after a disconnection, moves whole frames.
class Usb {
 public:
  std::function<void(const BoardFrame&)> onFrame;  // from the USB thread
  std::function<void(bool)> onConnected;           // from the USB thread

  void start();
  void stop();
  bool connected() const { return connected_; }
  bool send(const uint8_t* frame);  // 64 bytes; false if it was not written

 private:
  void run();
  std::thread thread_;
  std::mutex write_;
  std::atomic<bool> connected_{false}, stopping_{false};
  void* device_ = nullptr;
  void* wake_ = nullptr;
};
