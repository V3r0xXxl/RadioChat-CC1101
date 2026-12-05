// filexfer.h - glue between the file engine (proto_file), LittleFS, history, the radio scheduler
// and the phone UI. Everything except fxSubmit / fxBusy / fxResume runs in the loop() task.
#pragma once

#include <Arduino.h>

#include "proto_core.h"

void fxBegin(uint32_t selfId);                     // after storage / history, before the first protocolLoop
void fxLoop(uint32_t now);                         // timers, queue of new files, saving partial transfers, progress
bool fxOnRx(uint32_t now, const rcp::Plain& p);    // FOFFER / FMETA / FDATA / FACK that passed authentication
bool fxPeek(uint32_t now, rcp::Plain& out, bool allowData);
void fxCommit(uint32_t now);
void fxDefer(uint32_t until);
bool fxPendingChannel(uint32_t& chan);
void fxDropChannel(uint32_t chan, uint32_t now);
void fxDutyWait(bool waiting);                     // the scheduler is waiting for the legal duty cycle

// Other tasks (HTTP upload, WebSocket). nullptr on success, else "busy" | "no_channel" | "no_file" | "bad_file".
const char* fxSubmit(const char* chId, const char* fid, uint16_t tid, uint8_t kind, uint32_t size,
                     const uint8_t hash[32], const char* name, uint32_t histId);
const char* fxResume(const char* chId, const char* fid);   // send an unfinished / failed file again, same transfer id
bool fxBusy();                                     // an outgoing file is queued or being transferred
bool fxActiveFid(const char* fid);                 // that outgoing file is queued or being transferred
