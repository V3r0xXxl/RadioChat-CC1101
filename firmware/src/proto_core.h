// proto_core.h - RadioChat packet format and reliability engine.
//
// Pure C++ (no Arduino, no radio, no crypto): the I/O is done by the caller through
// peek() / commit() / onRx(), so the whole state machine is unit-tested on a PC with a
// simulated lossy radio (see test/host/).
//
// Wire format (all integers big endian), at most 63 bytes (CC1101 FIFO is 64 bytes):
//
//   offset size field
//   0      1    version (high nibble) | type (low nibble): 1 DATA, 2 ACK, 3 ANN, 4..7 file transfer, 8 CTRL
//   1      4    channel id
//   5      4    sender id
//   9      4    counter        (unique per packet sent by this sender; also the AEAD nonce)
//   13     2    message id     (stable over retransmissions of the same message)
//   15     1    fragment index (high nibble) | fragment count - 1 (low nibble)
//   16     n    payload        (ciphertext; n <= 39)
//   16+n   8    authentication tag (AES-256-GCM, truncated to 64 bit; the 16 header bytes are AAD)
//
// The CC1101 adds preamble, sync word, a length byte and a hardware CRC-16 around this.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace rcp {

constexpr uint8_t VERSION = 2;           // 0.4: envelope in DATA, T_CTRL; not compatible with version 1
constexpr uint8_t T_DATA = 1;
constexpr uint8_t T_ACK = 2;
constexpr uint8_t T_ANN = 3;
constexpr uint8_t T_FOFFER = 4;      // file transfer, see proto_file.h
constexpr uint8_t T_FMETA = 5;
constexpr uint8_t T_FDATA = 6;
constexpr uint8_t T_FACK = 7;
constexpr uint8_t T_CTRL = 8;        // "read" markers and "typing": one packet, no acknowledgement, no retransmission

constexpr size_t HDR_LEN = 16;
constexpr size_t TAG_LEN = 8;
constexpr size_t MAX_PACKET = 63;
constexpr size_t MAX_PAYLOAD = MAX_PACKET - HDR_LEN - TAG_LEN;   // 39
constexpr size_t MAX_TEXT = 200;
constexpr uint8_t MAX_FRAGS = 6;                                  // ceil(200 / 39)
constexpr size_t MAX_NAME = 32;

constexpr uint8_t MAX_OUT = 4;            // messages in flight
constexpr uint8_t MAX_RX = 4;             // messages being reassembled
constexpr uint8_t MAX_PEERS = 16;
constexpr uint8_t MAX_ACKS = 4;
constexpr uint8_t MAX_CTRL = 4;           // control packets waiting for the radio
constexpr uint8_t MAX_CHANNELS = 8;
constexpr uint8_t MAX_TRIES = 5;          // transmission rounds per message
constexpr uint32_t MAX_AGE_MS = 10UL * 60UL * 1000UL;     // a message that waited this long fails
constexpr uint32_t RX_TIMEOUT_MS = 30000UL;
constexpr uint32_t ANN_PERIOD_MS = 20UL * 60UL * 1000UL;
constexpr size_t PEER_RECORD = 12;        // exported bytes per peer: chan, sender, highest counter

struct Header {
  uint8_t type;
  uint32_t chan;
  uint32_t sender;
  uint32_t counter;
  uint16_t msgid;
  uint8_t idx;
  uint8_t cnt;       // 1..MAX_FRAGS
};

// A packet before encryption / after decryption.
struct Plain {
  Header h;
  uint8_t payload[MAX_PAYLOAD];
  uint8_t plen;
};

void packHeader(const Header& h, uint8_t out[HDR_LEN]);
bool parseHeader(const uint8_t* in, size_t len, Header& h);     // false if malformed / unknown version
inline size_t wireLength(size_t payloadLen) { return HDR_LEN + payloadLen + TAG_LEN; }

enum Status : uint8_t {
  ST_SENT = 1,        // every fragment has been transmitted once
  ST_DELIVERED = 2,   // acknowledged by a receiver
  ST_FAILED = 3
};
enum Reason : uint8_t {
  R_NONE = 0,
  R_RETRIES = 1,      // no (complete) acknowledgement after MAX_TRIES rounds
  R_AGE = 2,          // could not be sent in time (duty cycle, busy channel)
  R_CHANNEL = 3       // channel removed
};

struct Hooks {
  void* user;
  uint32_t (*random)(void* user);
  uint32_t (*airMs)(void* user, size_t wireLen);               // time on air of one packet
  // A complete, authenticated, de-duplicated message (the envelope is still in front of the text; see envelope.h).
  void (*onDeliver)(void* user, uint32_t chan, uint32_t sender, uint16_t msgid, const uint8_t* data, size_t len);
  // A control packet (T_CTRL); optional (nullptr = ignore them).
  void (*onCtrl)(void* user, uint32_t chan, uint32_t sender, const uint8_t* data, size_t len);
  void (*onStatus)(void* user, uint32_t handle, Status st, Reason why);
  void (*onPeer)(void* user, uint32_t chan, uint32_t sender, const uint8_t* name, size_t len);
  size_t (*getName)(void* user, uint8_t* buf, size_t max);     // our announce name, 0 = do not announce
};

struct Stats {
  uint32_t txPackets;   // every transmitted packet, retransmissions included
  uint32_t rxPackets;   // authenticated packets accepted
  uint32_t retries;     // retransmission rounds
  uint32_t lost;        // messages that failed to send + messages never completed on receive
  uint32_t replays;     // authenticated packets rejected by the replay window
  uint32_t duplicates;  // messages received again (acknowledged, not delivered twice)
  uint32_t delivered;   // our messages acknowledged
  uint32_t received;    // messages delivered to the application
};

class Engine {
 public:
  Stats stats;

  void init(const Hooks& hooks, uint32_t selfId);
  uint32_t selfId() const { return self_; }

  // Channels known on this device; `active` = on the radio profile we are tuned to now
  // (name announcements are only sent for active channels).
  void setChannels(const uint32_t* ids, const bool* active, uint8_t n, uint32_t now);
  void requestAnnounce(uint32_t now);
  void dropChannel(uint32_t chan, uint32_t now);

  // 0 ok, -1 queue full, -2 empty / too long. `msgidOut` (optional) receives the message id: the
  // other stations name the message by (our id, this id) when they reply / react / mark it as read.
  int submit(uint32_t chan, const uint8_t* text, size_t len, uint32_t handle, uint32_t now,
             uint16_t* msgidOut = nullptr);

  // One unreliable control packet (T_CTRL). A pending packet of the same channel with the same non-zero
  // `replaceKey` is replaced instead of queued (typing). It is dropped unsent after `ttlMs`.
  // 0 ok, -1 queue full, -2 empty / too long.
  int submitCtrl(uint32_t chan, const uint8_t* data, size_t len, uint8_t replaceKey, uint32_t ttlMs, uint32_t now);

  // Transmit side: peek() describes the next packet to send (counter left 0 for the caller
  // to fill in); commit() records that it went on air; defer() postpones the next peek.
  bool peek(uint32_t now, Plain& out);
  void commit(uint32_t now);
  void defer(uint32_t until);

  // An authenticated packet. Returns false for our own echo and for replays: such a packet must
  // not be passed on to anything else (the file engine relies on this).
  bool onRx(uint32_t now, const Plain& p);
  void tick(uint32_t now);                   // timeouts

  // Channel that needs the radio right now (pending transmission or an ACK wait), if any.
  bool pendingChannel(uint32_t& chan) const;
  bool idle() const;

  // Replay-window persistence (see README: counters survive reboots).
  size_t exportPeers(uint8_t* buf, size_t max) const;
  void importPeers(const uint8_t* buf, size_t len);
  bool peersDirty() const { return peersDirty_; }
  void clearPeersDirty() { peersDirty_ = false; }

 private:
  struct Out {
    bool used;
    bool sentReported;
    uint32_t chan;
    uint32_t handle;
    uint16_t msgid;
    uint8_t cnt;
    uint8_t len;
    uint8_t text[MAX_TEXT];
    uint8_t need;       // fragments still to transmit in this round
    uint8_t acked;      // fragments confirmed by the best acknowledging peer
    uint8_t tries;
    uint32_t ackPeer;
    uint32_t deadline;  // 0 = not waiting for an ACK
    uint32_t born;
  };
  struct Rx {
    bool used;
    uint32_t chan, sender;
    uint16_t msgid;
    uint8_t cnt;
    uint8_t have;
    uint8_t len[MAX_FRAGS];
    uint8_t data[MAX_FRAGS][MAX_PAYLOAD];
    uint32_t born;
  };
  struct Done {
    uint16_t msgid;
    uint8_t cnt;
  };
  struct Peer {
    bool used;
    bool seen;
    uint32_t chan, sender;
    uint32_t hi;
    uint32_t bitmap;
    uint32_t lastUse;
    Done done[8];
    uint8_t doneHead;
    uint8_t doneCount;
  };
  struct Ack {
    bool used;
    uint32_t chan, peer;
    uint16_t msgid;
    uint8_t mask;
    uint32_t due;
  };
  struct CtrlOut {
    bool used;
    uint8_t key;
    uint8_t len;
    uint32_t chan;
    uint32_t expire;
    uint32_t born;
    uint8_t data[MAX_PAYLOAD];
  };
  struct Ann {
    uint32_t chan;
    bool active;
    uint32_t due;
  };
  enum Kind : uint8_t { K_NONE, K_ACK, K_DATA, K_ANN, K_CTRL };

  Hooks hk_;
  uint32_t self_ = 0;
  uint16_t nextMsgId_ = 1;
  uint32_t holdUntil_ = 0;
  bool hold_ = false;
  bool peersDirty_ = false;
  uint32_t tickCounter_ = 0;

  Out out_[MAX_OUT];
  Rx rx_[MAX_RX];
  Peer peers_[MAX_PEERS];
  Ack acks_[MAX_ACKS];
  CtrlOut ctrl_[MAX_CTRL];
  Ann ann_[MAX_CHANNELS];
  uint8_t annCount_ = 0;

  Kind lastKind_ = K_NONE;
  uint8_t lastIdx_ = 0;
  uint8_t lastFrag_ = 0;

  uint32_t rnd(uint32_t mod);
  Peer* findPeer(uint32_t chan, uint32_t sender, bool create, uint32_t now);
  bool acceptCounter(Peer& p, uint32_t c);
  bool isDone(const Peer& p, uint16_t msgid, uint8_t* cnt) const;
  void scheduleAck(uint32_t chan, uint32_t peer, uint16_t msgid, uint8_t mask, uint32_t due);
  void failOut(Out& o, Reason why);
  void onData(uint32_t now, const Plain& p);
  void onAck(uint32_t now, const Plain& p);
  void onAnn(uint32_t now, const Plain& p, bool newPeer);
  uint32_t ackTimeout(const Out& o);
  void startRound(Out& o);
};

}  // namespace rcp
