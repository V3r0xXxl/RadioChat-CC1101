// proto_file.h - file transfer over the radio (photo, voice, any small file).
//
// Pure C++ (no Arduino / ESP-IDF), tested on a PC with a lossy simulated radio.
// All packets are normal RadioChat packets (same header, same AES-256-GCM, same replay window);
// only the type and the payload differ:
//
//   FOFFER  payload 37 B : kind(1) | size(4) | SHA-256 of the file (32)
//   FMETA   payload <=32 : file name, UTF-8
//   FDATA   payload <=39 : chunk index(2, bit 15 = "please acknowledge") | up to 37 data bytes
//   FACK    payload 11 B : owner(4) | base(2) | bitmap(4) | status(1)
//             base   = first chunk the receiver is missing (= chunk count when complete)
//             bitmap = bit k set when chunk base+1+k has arrived
//             status = 0 progress, 1 complete and SHA-256 verified, 2 hash mismatch, 3 refused
//   The transfer id is the header's msgid field; the owner is the sender of the offer.
//
// Flow: the sender offers, the first station that answers becomes its partner (other stations
// that overhear that answer stay silent and only listen), then the sender transmits windows of
// up to 24 chunks, the last one flagged; the partner answers with FACK; only the missing chunks
// are repeated. Re-sending an offer with the same id resumes a transfer: the receiver answers
// with what it already has. Whatever the engine needs from the outside (flash access, clock
// source, randomness) comes through FileHooks.
#pragma once

#include "proto_core.h"

namespace rcp {

constexpr size_t   FILE_CHUNK = MAX_PAYLOAD - 2;                 // 37 data bytes per packet
constexpr uint32_t FILE_MAX = 32768;                             // hard limit, see README
constexpr uint16_t FILE_MAX_CHUNKS = (FILE_MAX + FILE_CHUNK - 1) / FILE_CHUNK;   // 886
constexpr size_t   FILE_BITMAP = (FILE_MAX_CHUNKS + 7) / 8;      // 111 bytes
constexpr uint8_t  FILE_WINDOW = 24;                             // chunks per window (<= 32)
constexpr uint8_t  FILE_TRIES = 6;                               // timeouts in a row before giving up
constexpr size_t   FILE_NAME_MAX = 32;
constexpr size_t   FILE_HASH = 32;
constexpr uint8_t  FILE_MAX_IN = 2;                              // incoming transfers kept at once
constexpr uint32_t FILE_MAX_AGE_MS = 6UL * 3600UL * 1000UL;      // sender gives up
constexpr uint32_t FILE_IN_IDLE_MS = 6UL * 3600UL * 1000UL;      // receiver forgets a stalled transfer
constexpr size_t   FILE_STATE_MAX = 1 + 4 + 4 + 2 + 1 + 4 + FILE_HASH + 1 + FILE_NAME_MAX + FILE_BITMAP;

enum FileKind : uint8_t { FK_FILE = 0, FK_PHOTO = 1, FK_VOICE = 2 };
enum FileEvent : uint8_t { FE_START = 1, FE_PROGRESS = 2, FE_DONE = 3, FE_FAILED = 4 };
enum FileReason : uint8_t {
  FR_NONE = 0, FR_RETRIES = 1, FR_REJECTED = 2, FR_CORRUPT = 3, FR_CANCELLED = 4, FR_AGE = 5, FR_STORAGE = 6
};

struct FileOutInfo {
  uint16_t tid;
  uint32_t chan;
  FileEvent ev;
  FileReason why;
  uint32_t done;          // bytes the partner has confirmed
  uint32_t size;
  bool linked;            // a receiver answered the offer
};

struct FileInInfo {
  uint8_t slot;
  uint32_t chan, sender;
  uint16_t tid;
  uint8_t kind;
  uint32_t size;
  uint32_t done;          // bytes received
  char name[FILE_NAME_MAX + 1];
  FileEvent ev;
  FileReason why;
  bool passive;           // another station is the partner; we only listen
};

struct FileHooks {
  void* user;
  uint32_t (*random)(void*);
  uint32_t (*airMs)(void*, size_t wireLen);
  // sender: read `len` bytes of the file with this id at `offset`; return the number read (len or 0)
  size_t (*readOut)(void*, uint16_t tid, uint32_t offset, uint8_t* buf, size_t len);
  void (*onOut)(void*, const FileOutInfo&);
  // receiver: may we take this file? (free space); the storage for `slot` is prepared here
  bool (*accept)(void*, uint8_t slot, uint32_t chan, uint32_t sender, uint16_t tid, uint8_t kind, uint32_t size,
                 const uint8_t hash[FILE_HASH]);
  bool (*writeIn)(void*, uint8_t slot, uint32_t offset, const uint8_t* data, size_t len);
  bool (*verifyIn)(void*, uint8_t slot, const uint8_t hash[FILE_HASH]);   // SHA-256 of the stored file == hash?
  void (*onIn)(void*, const FileInInfo&);
};

class FileEngine {
 public:
  void init(const FileHooks& hooks, uint32_t selfId);

  // Start (or resume, with the same id) sending a file. 0 ok, -1 another file is being sent,
  // -2 bad parameters.
  int submit(uint32_t chan, uint16_t tid, uint8_t kind, uint32_t size, const uint8_t hash[FILE_HASH],
             const char* name, size_t nameLen, uint32_t now);
  void cancelOut(uint16_t tid, uint32_t now);
  void dropChannel(uint32_t chan, uint32_t now);

  // Like Engine: peek() proposes the next packet, then commit() or defer(). `allowData` is false
  // while the text engine has something to say: acknowledgements are still allowed.
  bool peek(uint32_t now, Plain& out, bool allowData);
  void commit(uint32_t now);
  void defer(uint32_t until);

  // An authenticated, replay-checked FOFFER / FMETA / FDATA / FACK packet.
  void onRx(uint32_t now, const Plain& p);
  void tick(uint32_t now);

  bool pendingChannel(uint32_t& chan) const;
  bool busyOut() const { return out_.used; }

  // Partial incoming transfers survive a restart: export after changes, import at boot.
  bool takeDirty(uint8_t& slot);
  size_t exportIn(uint8_t slot, uint8_t* buf, size_t max) const;
  bool importIn(const uint8_t* buf, size_t len, uint8_t& slotOut);

 private:
  enum OutState : uint8_t { OS_OFFER, OS_META, OS_WAIT_OFFER, OS_WINDOW, OS_WAIT_ACK };
  enum Kind : uint8_t { K_NONE, K_OFFER, K_META, K_CHUNK, K_ACK };

  struct Out {
    bool used;
    OutState state;
    uint32_t chan;
    uint16_t tid;
    uint8_t kind;
    uint32_t size;
    uint16_t nchunks;
    uint8_t hash[FILE_HASH];
    char name[FILE_NAME_MAX + 1];
    uint8_t nameLen;
    uint32_t partner;
    uint8_t acked[FILE_BITMAP];
    uint16_t ackedCount;
    uint16_t base;                // first chunk not yet acknowledged
    uint16_t win[FILE_WINDOW];
    uint8_t winLen, winPos;
    uint8_t tries;
    uint32_t deadline;
    uint32_t born;
    size_t lastWire;
  };

  struct In {
    bool used;
    bool complete, failed, passive, metaSeen, dirty, started;
    uint32_t chan, sender;
    uint16_t tid;
    uint8_t kind;
    uint32_t size;
    uint16_t nchunks;
    uint8_t hash[FILE_HASH];
    char name[FILE_NAME_MAX + 1];
    uint8_t have[FILE_BITMAP];
    uint16_t haveCount;
    uint16_t base;
    uint32_t lastRx;
  };

  static constexpr uint8_t MAX_FACKS = 4;
  struct Fack {
    bool used;
    int8_t slot;                  // >=0: built from this incoming transfer; -1: fixed answer
    uint32_t chan, owner;
    uint16_t tid;
    uint8_t status;               // for slot -1
    uint32_t due;
  };
  struct Done {                   // finished transfers: a repeated offer is answered "complete"
    bool used;
    uint32_t chan, owner;
    uint16_t tid;
    uint8_t hash4[4];
  };

  uint32_t rnd(uint32_t n) { return n ? hk_.random(hk_.user) % n : 0; }
  uint32_t ackDelay();
  uint32_t ackTimeout(uint8_t tries);
  void failOut(FileReason why);
  void emitOut(FileEvent ev, FileReason why);
  void emitIn(uint8_t slot, FileEvent ev, FileReason why);
  uint32_t outBytes() const;
  void planWindow();
  void scheduleFack(int8_t slot, uint32_t chan, uint32_t owner, uint16_t tid, uint8_t status, uint32_t due);
  void cancelFack(uint32_t chan, uint32_t owner, uint16_t tid);
  int findIn(uint32_t chan, uint32_t sender, uint16_t tid) const;
  int freeSlot(uint32_t now);
  void rememberDone(const In& in);
  bool wasDone(uint32_t chan, uint32_t owner, uint16_t tid, const uint8_t* hash) const;
  void releaseIn(uint8_t slot, FileReason why);
  void onOffer(uint32_t now, const Plain& p);
  void onMeta(uint32_t now, const Plain& p);
  void onData(uint32_t now, const Plain& p);
  void onFack(uint32_t now, const Plain& p);
  bool buildFack(const Fack& f, Plain& out) const;

  FileHooks hk_;
  uint32_t self_ = 0;
  Out out_;
  In in_[FILE_MAX_IN];
  Fack facks_[MAX_FACKS];
  Done done_[4];
  uint8_t doneNext_ = 0;
  Kind lastKind_ = K_NONE;
  uint8_t lastIdx_ = 0;
  bool hold_ = false;
  uint32_t holdUntil_ = 0;
};

}  // namespace rcp
