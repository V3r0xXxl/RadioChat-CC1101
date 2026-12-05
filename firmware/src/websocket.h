// websocket.h - JSON-over-WebSocket protocol between the phone UI and the device.
//
// client -> device : hello{now}, ping, cfg.set, setup.finish, ch.create, ch.join, ch.delete, ch.set,
//                    ch.select, msg.send{.. rt}, msg.react, chat.read, typing, peers.get, hist.get,
//                    hist.clear, file.resume, file.delete, factory.reset
// device -> client : state, pong, status, ch.list, hist, peers, msg.in, msg.mid, msg.status, msg.react,
//                    msg.read, typing, react.fail, file.prog, ok, err
// Frequencies are integers in kHz, rates in bit/s, duty in permille: no floats on the wire.
// Channel passwords travel phone -> device only (over the WPA2 Wi-Fi of the device), are turned
// into a key at once and are never stored; they are never sent over the radio.
#pragma once

#include <Arduino.h>

#include "history.h"

class AsyncWebServer;

void wsAttach(AsyncWebServer& server);   // register the /ws endpoint
void wsLoop(uint32_t now);               // call from loop(): status, key-derivation results, cleanup
void wsBroadcastState();                 // full state to every phone
void wsBroadcastChannels();              // channel list + selection to every phone

// Called by the radio protocol (loop task).
// mid = message id on the radio (0 = none); replyFrom (hex id or nullptr) + replyMid = the message it answers.
void wsNotifyIncoming(const char* chId, const char* fromId, const char* name, const char* text,
                      uint32_t id, int64_t tsMs, uint16_t mid = 0, const char* replyFrom = nullptr,
                      uint16_t replyMid = 0);
// The radio gave our message (client id cid) its message id.
void wsNotifyMid(const char* cid, uint16_t mid);
// Another station reacted / read / is typing.
void wsNotifyReaction(const char* chId, const char* targetFrom, uint16_t targetMid, const char* byId,
                      const char* byName, uint8_t code);
void wsNotifyRead(const char* chId, const char* byId, uint16_t mid);
void wsNotifyTyping(const char* chId, const char* fromId, const char* name);
void wsNotifyReactFailed(const char* chId, uint32_t targetFrom, uint16_t targetMid);
// st: "sent" | "delivered" | "failed"; reason: "" | "retries" | "age" | "channel"
void wsNotifyStatus(const char* cid, const char* st, const char* via, const char* reason);

// An incoming file started (msg.in with an "fl" object); the bytes follow with file.prog.
void wsNotifyIncomingFile(const char* chId, const char* fromId, const char* name, const FileRef& f,
                          uint32_t id, int64_t tsMs);
// Progress of a transfer. dir: true = we send. st: "wait" (no receiver yet) | "run" | "done" | "failed".
// why (failed): "retries" | "rejected" | "corrupt" | "cancelled" | "age" | "storage". waiting: held back by the duty cycle.
void wsNotifyFileProg(const char* chId, const char* fid, bool outgoing, const char* st, uint32_t done,
                      uint32_t total, const char* why, bool waiting);
