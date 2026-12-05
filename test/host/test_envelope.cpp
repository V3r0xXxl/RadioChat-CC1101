// Host test of envelope.cpp: the message envelope (text / reply / reaction) and the control payloads.
#include <cstdio>
#include <cstring>
#include <string>

#include "envelope.h"
using namespace rcp;

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("  FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); g_fail++; } } while (0)

int main() {
  uint8_t buf[256];
  Envelope e;

  printf("1. plain text\n");
  size_t n = envBuildText(buf, sizeof(buf), (const uint8_t*)"hi", 2, false, 0, 0);
  CHECK(n == 3 && buf[0] == 0, "1 byte of overhead");
  CHECK(envParse(buf, n, e) && e.kind == EK_TEXT && !e.hasRef && e.textLen == 2 && !memcmp(e.text, "hi", 2), "round trip");

  printf("2. reply\n");
  n = envBuildText(buf, sizeof(buf), (const uint8_t*)"ok", 2, true, 0xA1B2C3D4, 0xBEEF);
  CHECK(n == 9 && buf[0] == 0x04, "7 bytes of overhead");
  CHECK(envParse(buf, n, e) && e.hasRef && e.refSender == 0xA1B2C3D4 && e.refMid == 0xBEEF && e.textLen == 2, "reply target kept");

  printf("3. limits\n");
  std::string big(ENV_TEXT_MAX, 'x');
  CHECK(envBuildText(buf, sizeof(buf), (const uint8_t*)big.data(), big.size(), false, 0, 0) == ENV_MAX, "199 bytes of text fit");
  CHECK(envBuildText(buf, sizeof(buf), (const uint8_t*)big.data(), big.size() + 1, false, 0, 0) == 0, "200 bytes of text do not");
  std::string big2(ENV_TEXT_MAX_REPLY, 'x');
  CHECK(envBuildText(buf, sizeof(buf), (const uint8_t*)big2.data(), big2.size(), true, 1, 1) == ENV_MAX, "193 bytes of reply text fit");
  CHECK(envBuildText(buf, sizeof(buf), (const uint8_t*)big2.data(), big2.size() + 1, true, 1, 1) == 0, "194 do not");
  CHECK(envBuildText(buf, sizeof(buf), (const uint8_t*)"", 0, false, 0, 0) == 0, "empty text refused");
  CHECK(envBuildText(buf, 2, (const uint8_t*)"abc", 3, false, 0, 0) == 0, "buffer too small refused");

  printf("4. reaction\n");
  n = envBuildReact(buf, sizeof(buf), 0x00001001, 0x0102, 3);
  CHECK(n == ENV_REACT_LEN, "8 bytes");
  CHECK(envParse(buf, n, e) && e.kind == EK_REACT && e.refSender == 0x1001 && e.refMid == 0x0102 && e.code == 3, "round trip");
  n = envBuildReact(buf, sizeof(buf), 1, 2, 0);
  CHECK(n == 8 && envParse(buf, n, e) && e.code == 0, "code 0 = reaction taken back");
  CHECK(envBuildReact(buf, sizeof(buf), 1, 2, REACT_COUNT + 1) == 0, "unknown emoji code refused when building");
  n = envBuildReact(buf, sizeof(buf), 1, 2, REACT_COUNT);
  buf[7] = REACT_COUNT + 1;
  CHECK(!envParse(buf, n, e), "unknown emoji code rejected when parsing");

  printf("5. malformed envelopes are rejected\n");
  CHECK(!envParse(buf, 0, e), "empty");
  uint8_t bad[10] = {0};
  bad[0] = 0x08;
  CHECK(!envParse(bad, 4, e), "reserved bit set");
  bad[0] = 0x02;
  CHECK(!envParse(bad, 4, e), "unknown kind");
  bad[0] = 0x00;
  CHECK(!envParse(bad, 1, e), "text without text");
  bad[0] = 0x04;
  CHECK(!envParse(bad, 5, e), "reply truncated");
  CHECK(!envParse(bad, 7, e), "reply without text");
  CHECK(envParse(bad, 8, e), "reply with 1 byte of text");
  bad[0] = 0x01;
  CHECK(!envParse(bad, 7, e) && !envParse(bad, 9, e), "reaction has exactly 8 bytes");
  bad[0] = 0x05;
  CHECK(!envParse(bad, 8, e), "reaction cannot be a reply");
  uint8_t huge[ENV_MAX + 1] = {0};
  CHECK(!envParse(huge, sizeof(huge), e), "longer than MAX_TEXT");

  printf("6. control payloads\n");
  Ctrl c;
  n = ctrlBuildRead(buf, sizeof(buf), 0xCAFEBABE, 0x1234);
  CHECK(n == CTRL_READ_LEN && ctrlParse(buf, n, c) && c.sub == CS_READ && c.author == 0xCAFEBABE && c.mid == 0x1234, "READ round trip");
  n = ctrlBuildTyping(buf, sizeof(buf));
  CHECK(n == 1 && ctrlParse(buf, n, c) && c.sub == CS_TYPING, "TYPING round trip");
  CHECK(!ctrlParse(buf, 2, c), "TYPING with a tail rejected");
  buf[0] = CS_READ;
  CHECK(!ctrlParse(buf, 6, c), "READ too short rejected");
  buf[0] = 9;
  CHECK(!ctrlParse(buf, 1, c), "unknown sub type ignored");
  CHECK(!ctrlParse(buf, 0, c), "empty rejected");

  printf("%s\n", g_fail ? "FAILED" : "ALL PASSED");
  return g_fail ? 1 : 0;
}
