// protocol.h - glue between the protocol engine (proto_core), crypto, the radio and the phone UI.
//
// All engine state lives in the loop() task. Other tasks talk to it through two small
// FreeRTOS queues (outgoing messages, control commands).
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

void protocolBegin();                         // after radioBegin() and channelsBegin()
void protocolLoop(uint32_t now);              // call from loop()

// Queue a text for transmission. nullptr on success, otherwise an error code:
// "no_radio" (CC1101 not working), "busy" (queue full), "no_channel", "bad_text".
// replyFrom / replyMid (0 = none) name the message this one answers.
const char* protocolSubmit(const char* chId, const char* text, const char* cid, uint32_t clientId,
                           uint32_t histId, uint32_t replyFrom = 0, uint16_t replyMid = 0);
// Emoji reaction (code 1..12, 0 = take it back) to the message (targetFrom, targetMid). Same error codes.
const char* protocolReact(const char* chId, uint32_t targetFrom, uint16_t targetMid, uint8_t code);
// "I have read your message (author, mid)" - only if the channel has read receipts on. Fire and forget.
const char* protocolSendRead(const char* chId, uint32_t author, uint16_t mid);
// "I am typing" - only if the channel has typing on; rate limited, dropped when the air time is short.
const char* protocolSendTyping(const char* chId);
// Stations heard on any channel: {ch, from, name, ago (s)}.
void protocolPeersToJson(JsonArray out);
void protocolChannelRemoved(const char* chId);
void protocolNameChanged();                   // announce the new name to the other stations

// Name a station announced on a channel (or its short id when it has not announced itself yet).
const char* protocolPeerName(uint32_t chan, uint32_t sender, char* fallback, size_t n);
