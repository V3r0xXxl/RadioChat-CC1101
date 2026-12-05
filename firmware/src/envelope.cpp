#include "envelope.h"

#include <string.h>

namespace rcp {

static inline void put32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}
static inline uint32_t get32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

bool envParse(const uint8_t* in, size_t len, Envelope& e) {
  memset(&e, 0, sizeof(e));
  if (!in || len == 0 || len > ENV_MAX) return false;
  uint8_t b = in[0];
  if (b & 0xF8) return false;                          // reserved bits must be zero
  uint8_t kind = b & 0x03;
  bool reply = (b & 0x04) != 0;
  if (kind == EK_REACT) {
    if (reply || len != ENV_REACT_LEN) return false;
    e.kind = EK_REACT;
    e.hasRef = true;
    e.refSender = get32(in + 1);
    e.refMid = (uint16_t)((in[5] << 8) | in[6]);
    e.code = in[7];
    return e.code <= REACT_COUNT;
  }
  if (kind != EK_TEXT) return false;
  size_t off = 1;
  e.kind = EK_TEXT;
  if (reply) {
    if (len < 7) return false;
    e.hasRef = true;
    e.refSender = get32(in + 1);
    e.refMid = (uint16_t)((in[5] << 8) | in[6]);
    off = 7;
  }
  if (len <= off) return false;                        // an empty text is not a message
  e.text = in + off;
  e.textLen = len - off;
  return true;
}

size_t envBuildText(uint8_t* out, size_t cap, const uint8_t* text, size_t textLen, bool reply, uint32_t refSender,
                    uint16_t refMid) {
  size_t head = reply ? 7 : 1;
  if (!out || !text || textLen == 0 || textLen > ENV_MAX - head || head + textLen > cap) return 0;
  out[0] = reply ? 0x04 : 0x00;
  if (reply) {
    put32(out + 1, refSender);
    out[5] = (uint8_t)(refMid >> 8);
    out[6] = (uint8_t)refMid;
  }
  memcpy(out + head, text, textLen);
  return head + textLen;
}

size_t envBuildReact(uint8_t* out, size_t cap, uint32_t refSender, uint16_t refMid, uint8_t code) {
  if (!out || cap < ENV_REACT_LEN || code > REACT_COUNT) return 0;
  out[0] = EK_REACT;
  put32(out + 1, refSender);
  out[5] = (uint8_t)(refMid >> 8);
  out[6] = (uint8_t)refMid;
  out[7] = code;
  return ENV_REACT_LEN;
}

bool ctrlParse(const uint8_t* in, size_t len, Ctrl& c) {
  memset(&c, 0, sizeof(c));
  if (!in || len == 0) return false;
  c.sub = in[0];
  if (c.sub == CS_READ) {
    if (len != CTRL_READ_LEN) return false;
    c.author = get32(in + 1);
    c.mid = (uint16_t)((in[5] << 8) | in[6]);
    return true;
  }
  if (c.sub == CS_TYPING) return len == CTRL_TYPING_LEN;
  return false;                                        // unknown sub type: ignore (forward compatibility)
}

size_t ctrlBuildRead(uint8_t* out, size_t cap, uint32_t author, uint16_t mid) {
  if (!out || cap < CTRL_READ_LEN) return 0;
  out[0] = CS_READ;
  put32(out + 1, author);
  out[5] = (uint8_t)(mid >> 8);
  out[6] = (uint8_t)mid;
  return CTRL_READ_LEN;
}

size_t ctrlBuildTyping(uint8_t* out, size_t cap) {
  if (!out || cap < CTRL_TYPING_LEN) return 0;
  out[0] = CS_TYPING;
  return CTRL_TYPING_LEN;
}

}  // namespace rcp
