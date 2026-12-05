// Subset of the Arduino-ESP32 2.0.17 DNSServer API (prototypes copied from libraries/DNSServer/src/DNSServer.h).
#pragma once
#include "Arduino.h"
enum class DNSReplyCode { NoError = 0, FormError = 1, ServerFailure = 2, NonExistentDomain = 3, NotImplemented = 4, Refused = 5, YXDomain = 6, YXRRSet = 7, NXRRSet = 8 };
class DNSServer {
 public:
  DNSServer();
  ~DNSServer();
  void processNextRequest();
  void setErrorReplyCode(const DNSReplyCode& replyCode);
  void setTTL(const uint32_t& ttl);
  bool start(const uint16_t& port, const String& domainName, const IPAddress& resolvedIP);
  void stop();
};
