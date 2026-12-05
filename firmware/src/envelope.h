// envelope.h - what travels inside an encrypted DATA message and inside a control packet.
//
// Pure C++ like proto_core: no Arduino, no crypto. Protocol 0.4 puts a one-byte envelope in front of
// the text so a message can be a reply, and so a reaction can travel as a (very short) message.
//
// DATA plaintext (at most MAX_TEXT = 200 bytes):
//
//   byte 0   bits 0..1 kind: 0 text, 1 reaction      bit 2: reply flag (text only)      bits 3..7: 0
//   text     [ reply target: sender id (4) + message id (2) ]  UTF-8 text
//   reaction target sender id (4), target message id (2), emoji code (1)      -> always 8 bytes
//
// A reply / reaction names its target by (sender id, message id): the pair every station already knows
// about a message, because the message id travels in every fragment header.
//
// CONTROL packet payload (type T_CTRL, unreliable, never acknowledged, never retransmitted):
//
//   byte 0   sub type: 1 READ  = "I have read this message": author id (4) + message id (2)
//                      2 TYPING = "I am typing"            (no more bytes)
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace rcp {

enum EnvKind : uint8_t { EK_TEXT = 0, EK_REACT = 1 };

constexpr uint8_t REACT_COUNT = 12;                // emoji codes 1..12 (0 = take my reaction back); table is in app.js
constexpr size_t ENV_MAX = 200;                    // = MAX_TEXT
constexpr size_t ENV_TEXT_MAX = ENV_MAX - 1;       // text bytes in a plain message
constexpr size_t ENV_TEXT_MAX_REPLY = ENV_MAX - 7; // text bytes in a reply
constexpr size_t ENV_REACT_LEN = 8;

struct Envelope {
  uint8_t kind;
  bool hasRef;               // text: is a reply; reaction: always true
  uint32_t refSender;
  uint16_t refMid;
  uint8_t code;              // reaction only
  const uint8_t* text;       // text only: points into the input buffer
  size_t textLen;
};

// Structure only: the caller still has to check the text for valid UTF-8.
bool envParse(const uint8_t* in, size_t len, Envelope& e);
// Return the length written, 0 if it does not fit / is not valid.
size_t envBuildText(uint8_t* out, size_t cap, const uint8_t* text, size_t textLen, bool reply, uint32_t refSender,
                    uint16_t refMid);
size_t envBuildReact(uint8_t* out, size_t cap, uint32_t refSender, uint16_t refMid, uint8_t code);

enum CtrlSub : uint8_t { CS_READ = 1, CS_TYPING = 2 };
constexpr size_t CTRL_READ_LEN = 7;
constexpr size_t CTRL_TYPING_LEN = 1;

struct Ctrl {
  uint8_t sub;
  uint32_t author;           // READ: whose message was read
  uint16_t mid;
};

bool ctrlParse(const uint8_t* in, size_t len, Ctrl& c);
size_t ctrlBuildRead(uint8_t* out, size_t cap, uint32_t author, uint16_t mid);
size_t ctrlBuildTyping(uint8_t* out, size_t cap);

}  // namespace rcp
