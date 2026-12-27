#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "server.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

constexpr size_t MAX_HEADERS = 16 * 1024, MAX_BODY = 4 * 1024 * 1024, MAX_MESSAGE = 64 * 1024;

bool sendAll(SOCKET s, const char* p, size_t n) {
  while (n) {
    const int sent = ::send(s, p, static_cast<int>(std::min<size_t>(n, 1 << 20)), 0);
    if (sent <= 0) return false;
    p += sent;
    n -= sent;
  }
  return true;
}
bool recvAll(SOCKET s, void* p, size_t n) {
  for (char* at = static_cast<char*>(p); n;) {
    const int got = recv(s, at, static_cast<int>(n), 0);
    if (got <= 0) return false;
    at += got;
    n -= got;
  }
  return true;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
  return s;
}
std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::string acceptKey(const std::string& key) {
  std::string text = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  UCHAR hash[20];
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE h = nullptr;
  BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, nullptr, 0);
  BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0);
  BCryptHashData(h, reinterpret_cast<PUCHAR>(text.data()), static_cast<ULONG>(text.size()), 0);
  BCryptFinishHash(h, hash, sizeof hash, 0);
  BCryptDestroyHash(h);
  BCryptCloseAlgorithmProvider(alg, 0);
  char out[64];
  DWORD size = sizeof out;
  CryptBinaryToStringA(hash, sizeof hash, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, out, &size);
  return std::string(out, size);
}

const char* reason(int status) {
  switch (status) {
    case 200: return "OK";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 413: return "Payload Too Large";
    default: return "Error";
  }
}
void reply(SOCKET s, const Response& r) {
  sendAll(s, "HTTP/1.1 ", 9);
  std::string head = std::to_string(r.status) + " " + reason(r.status) + "\r\nContent-Type: " + r.type +
                     "\r\nContent-Length: " + std::to_string(r.body.size()) +
                     "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nConnection: close\r\n\r\n";
  if (sendAll(s, head.data(), head.size())) sendAll(s, r.body.data(), r.body.size());
  shutdown(s, SD_SEND);
}

std::vector<char> frame(int opcode, const void* data, size_t size) {
  std::vector<char> f{static_cast<char>(0x80 | opcode)};
  if (size < 126) f.push_back(static_cast<char>(size));
  else {
    f.push_back(126);
    f.push_back(static_cast<char>(size >> 8));
    f.push_back(static_cast<char>(size));
  }
  f.insert(f.end(), static_cast<const char*>(data), static_cast<const char*>(data) + size);
  return f;
}

}  // namespace

bool Server::start(uint16_t port) {
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
  port_ = port;
  const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  BOOL exclusive = TRUE;
  setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<char*>(&exclusive), sizeof exclusive);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = htons(port);
  if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) || listen(s, 16)) {
    closesocket(s);
    return false;
  }
  listener_ = s;
  thread_ = std::thread(&Server::accept, this);
  return true;
}

void Server::stop() {
  closesocket(listener_);
  if (thread_.joinable()) thread_.join();
  std::lock_guard lock(client_);
  if (socket_ != INVALID_SOCKET) shutdown(socket_, SD_BOTH);
}

void Server::accept() {
  for (;;) {
    const SOCKET s = ::accept(listener_, nullptr, nullptr);
    if (s == INVALID_SOCKET) return;
    std::thread([this, s] { serve(s); closesocket(s); }).detach();
  }
}

bool Server::allowed(const std::map<std::string, std::string>& headers, bool needOrigin) const {
  const std::string port = ":" + std::to_string(port_);
  const auto get = [&](const char* name) { const auto i = headers.find(name); return i == headers.end() ? std::string() : i->second; };
  const std::string host = get("host"), origin = get("origin");
  if (host != "127.0.0.1" + port && host != "localhost" + port) return false;
  return origin.empty() ? !needOrigin : origin == "http://" + host;
}

void Server::serve(uintptr_t s) {
  DWORD timeout = 5000;
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&timeout), sizeof timeout);
  std::string in;
  size_t end;
  while ((end = in.find("\r\n\r\n")) == std::string::npos) {
    char part[4096];
    const int got = recv(s, part, sizeof part, 0);
    if (got <= 0 || in.size() > MAX_HEADERS) return;
    in.append(part, got);
  }
  Request r;
  std::map<std::string, std::string> headers;
  size_t at = in.find("\r\n");
  const std::string first = in.substr(0, at);
  const size_t a = first.find(' '), b = first.find(' ', a + 1);
  if (a == std::string::npos || b == std::string::npos) return reply(s, {400});
  r.method = first.substr(0, a);
  r.path = first.substr(a + 1, b - a - 1);
  r.path = r.path.substr(0, r.path.find('?'));
  while (at < end) {
    const size_t next = in.find("\r\n", at + 2);
    const std::string line = in.substr(at + 2, next - at - 2);
    const size_t colon = line.find(':');
    if (colon != std::string::npos) headers[lower(line.substr(0, colon))] = trim(line.substr(colon + 1));
    at = next;
  }

  const bool socket = r.path == "/ws";
  if (!allowed(headers, socket || r.method != "GET")) return reply(s, {403});
  if (socket) {
    const auto key = headers.find("sec-websocket-key");
    if (key == headers.end() || lower(headers["upgrade"]) != "websocket") return reply(s, {400});
    return webSocket(s, key->second);
  }
  const size_t length = std::strtoul(headers["content-length"].c_str(), nullptr, 10);
  if (length > MAX_BODY) return reply(s, {413});
  r.body = in.substr(end + 4, length);
  if (r.body.size() < length) {
    const size_t have = r.body.size();
    r.body.resize(length);
    if (!recvAll(s, r.body.data() + have, length - have)) return;
  }
  reply(s, onRequest(r));
}

void Server::webSocket(uintptr_t s, const std::string& key) {
  const std::string head = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                           acceptKey(key) + "\r\n\r\n";
  DWORD forever = 0, slow = 2000;
  BOOL now = TRUE;
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char*>(&forever), sizeof forever);
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<char*>(&slow), sizeof slow);
  setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<char*>(&now), sizeof now);
  {
    std::lock_guard order(serial_);
    {
      std::lock_guard lock(client_);
      if (socket_ != INVALID_SOCKET) {
        // One page at a time talks to the board: the newest one. 4001 tells the other why.
        const auto bye = frame(8, "\x0f\xa1", 2);
        sendAll(socket_, bye.data(), bye.size());
        shutdown(socket_, SD_BOTH);
      }
      if (!sendAll(s, head.data(), head.size())) { socket_ = INVALID_SOCKET; return; }
      socket_ = s;
    }
    onClient(true);
  }

  std::vector<uint8_t> message;
  int kind = 0;
  for (;;) {
    uint8_t h[2], mask[4];
    if (!recvAll(s, h, 2) || !(h[1] & 0x80)) break;  // browsers always mask
    uint64_t size = h[1] & 0x7f;
    if (size == 126) {
      uint8_t n[2];
      if (!recvAll(s, n, 2)) break;
      size = n[0] << 8 | n[1];
    } else if (size == 127) break;  // nothing we expect is that long
    if (message.size() + size > MAX_MESSAGE || !recvAll(s, mask, 4)) break;
    std::vector<uint8_t> part(static_cast<size_t>(size));
    if (!recvAll(s, part.data(), part.size())) break;
    for (size_t i = 0; i < part.size(); i++) part[i] ^= mask[i & 3];
    const int opcode = h[0] & 0x0f;
    if (opcode == 8) break;
    if (opcode == 9) { send(10, part.data(), part.size()); continue; }
    if (opcode == 10) continue;
    if (opcode) { kind = opcode; message.clear(); }
    message.insert(message.end(), part.begin(), part.end());
    if (h[0] & 0x80) {
      if (kind == 2) onBinary(message.data(), message.size());
      message.clear();
    }
  }

  std::lock_guard order(serial_);
  bool last = false;
  {
    std::lock_guard lock(client_);
    if (socket_ == s) { socket_ = INVALID_SOCKET; last = true; }
  }
  if (last) onClient(false);
}

bool Server::hasClient() {
  std::lock_guard lock(client_);
  return socket_ != INVALID_SOCKET;
}

void Server::send(int opcode, const void* data, size_t size) {
  std::lock_guard lock(client_);
  if (socket_ == INVALID_SOCKET || size > 65535) return;
  const auto f = frame(opcode, data, size);
  if (!sendAll(socket_, f.data(), f.size())) shutdown(socket_, SD_BOTH);  // its thread cleans up
}
