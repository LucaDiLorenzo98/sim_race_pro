#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

struct Request { std::string method, path, body; };
struct Response { int status = 200; std::string type = "text/plain", body; };

// HTTP and one WebSocket client on 127.0.0.1. Pages of other sites cannot use
// it: the Host and Origin headers must name this server.
class Server {
 public:
  std::function<Response(const Request&)> onRequest;
  std::function<void(bool)> onClient;                      // a page came or went
  std::function<void(const uint8_t*, size_t)> onBinary;    // from the page

  bool start(uint16_t port);
  void stop();
  bool hasClient();
  void sendText(const std::string& s) { send(1, s.data(), s.size()); }
  void sendBinary(const void* data, size_t size) { send(2, data, size); }

 private:
  void accept();
  void serve(uintptr_t socket);
  void webSocket(uintptr_t socket, const std::string& key);
  void send(int opcode, const void* data, size_t size);
  bool allowed(const std::map<std::string, std::string>& headers, bool needOrigin) const;

  uint16_t port_ = 0;
  uintptr_t listener_ = ~uintptr_t{0};
  std::thread thread_;
  std::mutex client_;                      // guards the two below and writing
  uintptr_t socket_ = ~uintptr_t{0};
  std::mutex serial_;                      // onClient calls, in order
};
