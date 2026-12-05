// files.h - storage of transferred files in LittleFS (/f) and the HTTP endpoints /up and /dl.
//
//   /f/<fid>.bin   complete file (sent by us, or received and SHA-256 verified)
//   /f/<fid>.part  incoming file, written at its final offsets while chunks arrive
//   /f/<fid>.st    state of an unfinished incoming transfer (which chunks are present)
//   /f/up.tmp      upload from the phone while it is being received
// fid = first 4 bytes of SHA-256(channel | sender | transfer id | file hash) as 8 hex digits.
// Nothing under /f is reachable by URL except through /dl, which only serves complete .bin files.
#pragma once

#include <Arduino.h>

class AsyncWebServer;

constexpr uint32_t FILES_RESERVE = 40 * 1024;     // flash kept free for history, settings and the next chunk of work

void filesBegin();                                // after storageBegin(): create /f, remove leftovers of an interrupted upload
void filesHttpRegister(AsyncWebServer& server);   // POST /up, GET /dl
bool filesValidFid(const char* s);                // exactly 8 lower-case hex digits
void filesFid(uint32_t chan, uint32_t owner, uint16_t tid, const uint8_t hash[32], char out[9]);
void filesPath(const char* fid, const char* ext, char* out, size_t n);
void filesRemove(const char* fid);                // .bin, .part and .st
void filesWipe();                                 // factory reset
uint32_t filesFreeBytes();                        // LittleFS free space minus FILES_RESERVE
