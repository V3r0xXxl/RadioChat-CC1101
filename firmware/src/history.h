// history.h - message history kept on the device (LittleFS, /h/<channel id>.jsonl).
//
// Append-only JSON lines. {"k":"m",...} is a message ("f" sender id, "mid" message id, "rf" reply target),
// {"k":"s","i":id,"s":status} updates the status of an earlier message, {"k":"mi","i":id,"mid":n} gives an
// outgoing message the id the radio engine assigned, {"k":"r"} is an emoji reaction, {"k":"rd"} a "read"
// marker received from another station and {"k":"lr","i":id} the last message the user has seen on the
// phone. The file is folded and rewritten when it grows past 24 KB (reactions and markers are kept).
// These files are NOT reachable over HTTP (web_server.cpp serves a fixed list of UI assets).
// Timestamps come from the phone clock (synchronised at every "hello"); 0 = not known yet.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

// Texts: queued, sent, delivered, failed. Files: queued = waiting for a receiver, sent = being transferred,
// delivered = complete; incoming files: receiving, received (failed = 3); deleted = file removed by the user.
enum HistStatus : uint8_t {
  HS_QUEUED = 0, HS_SENT = 1, HS_DELIVERED = 2, HS_FAILED = 3,
  HS_RECEIVING = 4, HS_RECEIVED = 5, HS_DELETED = 7
};

// A message that carries a file (photo / voice / any file); the bytes live in /f/<fid>.bin.
struct FileRef {
  char     fid[9];
  char     name[33];
  uint32_t size;
  uint8_t  kind;      // 0 file, 1 photo, 2 voice
  uint16_t tid;       // transfer id on the radio (needed to resume)
};

// Who wrote a message and which message it answers. (from, mid) names a message on every station.
struct MsgMeta {
  uint32_t from;        // sender id
  uint16_t mid;         // message id (0 = not known yet)
  bool     hasReply;
  uint32_t replyFrom;
  uint16_t replyMid;
};

void     historyBegin();
void     historySyncTime(int64_t phoneNowMs);
int64_t  historyNowMs();                                   // 0 until a phone has told us the time
uint32_t historyAddOut(const char* chId, const char* name, const char* text, const char* cid, int64_t tsMs,
                       const MsgMeta* meta = nullptr);
uint32_t historyAddIn(const char* chId, const char* name, const char* text, int64_t tsMs,
                      const MsgMeta* meta = nullptr);
void     historySetMid(const char* chId, uint32_t id, uint16_t mid);
// code 1..REACT_COUNT = reaction, 0 = taken back. One reaction per (message, author): the last one counts.
void     historyAddReaction(const char* chId, uint32_t targetFrom, uint16_t targetMid, uint32_t by, uint8_t code);
// `by` has read our message `mid` (and every one of ours before it).
void     historyAddRead(const char* chId, uint32_t by, uint16_t mid);
// The user has seen every message up to and including `id` (clears the unread flag).
void     historySetSeen(const char* chId, uint32_t id);
uint32_t historyAddOutFile(const char* chId, const char* name, const FileRef& f, const char* cid, int64_t tsMs);
uint32_t historyAddInFile(const char* chId, const char* name, const FileRef& f, int64_t tsMs, HistStatus st);
// Find the message of a file by its fid: id, direction and reference. False if there is none.
bool     historyFindFile(const char* chId, const char* fid, uint32_t& id, bool& outgoing, FileRef& ref);
void     historySetStatus(const char* chId, uint32_t id, HistStatus st);
void     historyToJson(const char* chId, JsonArray out, size_t maxMessages);
void     historyDelete(const char* chId);
void     historyWipe();                                    // factory reset
