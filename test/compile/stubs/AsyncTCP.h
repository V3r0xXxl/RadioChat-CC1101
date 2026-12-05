// Reduced AsyncTCP 3.x surface: ESPAsyncWebServer's headers only hold AsyncClient pointers and one AsyncServer member,
// and the firmware never calls AsyncTCP directly. The real header needs the lwip stack of ESP-IDF.
#pragma once
#include "Arduino.h"
#include <functional>
enum tcp_state { CLOSED = 0, LISTEN = 1, SYN_SENT = 2, SYN_RCVD = 3, ESTABLISHED = 4, FIN_WAIT_1 = 5, FIN_WAIT_2 = 6, CLOSE_WAIT = 7, CLOSING = 8, LAST_ACK = 9, TIME_WAIT = 10 };
class AsyncClient {
 public:
  bool connected();
  IPAddress remoteIP();
  uint32_t getRemoteAddress();
  uint16_t getRemotePort();
  void close(bool now = false);
};
typedef std::function<void(void*, AsyncClient*)> AcConnectHandler;
class AsyncServer {
 public:
  AsyncServer(IPAddress addr, uint16_t port);
  AsyncServer(uint16_t port);
  ~AsyncServer();
  void onClient(AcConnectHandler cb, void* arg);
  void begin();
  void end();
  void setNoDelay(bool nodelay);
  bool getNoDelay();
  uint8_t status() const;
};
