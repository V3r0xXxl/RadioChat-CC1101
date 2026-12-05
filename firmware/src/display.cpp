#include "display.h"

#include <WiFi.h>

#include "board_config.h"
#include "channels.h"
#include "state.h"
#include "wifi_manager.h"

#if defined(RC_DISPLAY_TFTESPI)
  #include <TFT_eSPI.h>
  #include "driver/gpio.h"
  static TFT_eSPI GFX;
#else
  #include <M5Unified.h>
  #define GFX M5.Display
#endif

// RGB565
static const uint16_t C_BG   = 0x0000;
static const uint16_t C_FG   = 0xFFFF;
static const uint16_t C_DIM  = 0x8410;
static const uint16_t C_ACC  = 0x04B1;   // teal, header background
static const uint16_t C_WARN = 0xFD20;
static const uint16_t C_OK   = 0x07E0;
static const uint16_t C_ERR  = 0xF800;

static const uint8_t  ROW_H = 16;        // text size 2 on the built-in 6x8 font = 12x16 px
static const uint8_t  CHAR_W = 12;
static const uint8_t  MAX_ROWS = 12;
static const uint8_t  SCREENS = 3;       // 0 main, 1 Wi-Fi, 2 radio
static const uint32_t REVEAL_MS = 30000;
static const uint32_t DRAW_PERIOD_MS = 100;

static uint8_t  g_rows = 8;
static uint8_t  g_cols = 20;
static uint8_t  g_screen = 0;
static uint8_t  g_lastScreen = 255;
static uint32_t g_revealUntil = 0;
static bool     g_revealOn = false;
static uint32_t g_lastDraw = 0;

struct RowCache {
  char     text[40];
  uint16_t fg;
  uint16_t bg;
  bool     valid;
};
static RowCache g_cache[MAX_ROWS];

// ---------------------------------------------------------------------------
// Text helpers. The built-in font has no Cyrillic, so names / messages are shown
// transliterated (the phone UI shows the original text).
// ---------------------------------------------------------------------------
static const char* const CYR_UP[32] = {
  "A", "B", "V", "G", "D", "E", "Zh", "Z", "I", "J", "K", "L", "M", "N", "O", "P",
  "R", "S", "T", "U", "F", "H", "C", "Ch", "Sh", "Sch", "'", "Y", "'", "E", "Ju", "Ja"
};
static const char* const CYR_LO[32] = {
  "a", "b", "v", "g", "d", "e", "zh", "z", "i", "j", "k", "l", "m", "n", "o", "p",
  "r", "s", "t", "u", "f", "h", "c", "ch", "sh", "sch", "'", "y", "'", "e", "ju", "ja"
};

static void asciiize(const char* in, char* out, size_t outLen) {
  size_t o = 0;
  const uint8_t* p = (const uint8_t*)in;
  while (*p && o + 1 < outLen) {
    uint32_t cp;
    uint8_t c = *p;
    if (c < 0x80) {
      cp = c;
      p += 1;
    } else if ((c & 0xE0) == 0xC0 && p[1]) {
      cp = ((c & 0x1F) << 6) | (p[1] & 0x3F);
      p += 2;
    } else if ((c & 0xF0) == 0xE0 && p[1] && p[2]) {
      cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
      p += 3;
    } else if ((c & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
      cp = 0xFFFD;
      p += 4;
    } else {
      cp = 0xFFFD;
      p += 1;
    }
    const char* rep = nullptr;
    char single[2] = {0, 0};
    if (cp == '\n' || cp == '\t') {
      single[0] = ' ';
      rep = single;
    } else if (cp >= 0x20 && cp < 0x7F) {
      single[0] = (char)cp;
      rep = single;
    } else if (cp >= 0x410 && cp <= 0x42F) {
      rep = CYR_UP[cp - 0x410];
    } else if (cp >= 0x430 && cp <= 0x44F) {
      rep = CYR_LO[cp - 0x430];
    } else if (cp == 0x401) {
      rep = "E";
    } else if (cp == 0x451) {
      rep = "e";
    } else {
      rep = "?";
    }
    for (const char* r = rep; *r && o + 1 < outLen; r++) out[o++] = *r;
  }
  out[o] = 0;
}

static void row(uint8_t r, const char* text, uint16_t fg, uint16_t bg = C_BG) {
  if (r >= g_rows || r >= MAX_ROWS) return;
  char buf[40];
  size_t n = g_cols < sizeof(buf) - 1 ? g_cols : sizeof(buf) - 1;
  snprintf(buf, n + 1, "%s", text);
  RowCache& c = g_cache[r];
  if (c.valid && c.fg == fg && c.bg == bg && strcmp(c.text, buf) == 0) return;
  GFX.fillRect(0, r * ROW_H, GFX.width(), ROW_H, bg);
  GFX.setTextColor(fg, bg);
  GFX.drawString(buf, 2, r * ROW_H);
  strlcpy(c.text, buf, sizeof(c.text));
  c.fg = fg;
  c.bg = bg;
  c.valid = true;
}

static void clearCache() {
  for (uint8_t i = 0; i < MAX_ROWS; i++) g_cache[i].valid = false;
  GFX.fillScreen(C_BG);
}

// ---------------------------------------------------------------------------
// Screens
// ---------------------------------------------------------------------------
static void footer(const char* hint) {
  row(g_rows - 1, hint, C_DIM);
}

static void drawMain() {
  char line[64];
  char tmp[RC_MAX_TEXT + RC_MAX_NAME + 8];
  char chName[RC_MAX_NAME + 1] = "";
  char from[RC_MAX_NAME + 1] = "";
  char text[RC_MAX_TEXT + 1] = "";
  bool hasLast, radioReady;
  int rssi, radioErr;
  uint32_t freq;
  uint8_t clients;
  {
    Lock l;
    Channel c;
    if (g_state.selId[0] && channelFindCopy(g_state.selId, c)) strlcpy(chName, c.name, sizeof(chName));
    hasLast = g_state.hasLast;
    strlcpy(from, g_state.lastFrom, sizeof(from));
    strlcpy(text, g_state.lastText, sizeof(text));
    radioReady = g_state.radioReady;
    rssi = g_state.radio.rssi;
    radioErr = g_state.radio.err;
    freq = g_state.radio.freqKHz;
    clients = g_state.wsClients;
  }

  snprintf(line, sizeof(line), "RadioChat %s", RC_BOARD_ID);
  row(0, line, C_FG, C_ACC);
  snprintf(line, sizeof(line), "WiFi AP:%u WS:%u", (unsigned)wifiStationCount(), (unsigned)clients);
  row(1, line, C_FG);
  if (radioReady) snprintf(line, sizeof(line), "Radio: %lu.%03lu MHz", (unsigned long)(freq / 1000), (unsigned long)(freq % 1000));
  else snprintf(line, sizeof(line), "Radio: ERR %d", radioErr);
  row(2, line, radioReady ? C_OK : C_ERR);
  if (radioReady) snprintf(line, sizeof(line), "RSSI: %d dBm", rssi);
  else snprintf(line, sizeof(line), "RSSI: --");
  row(3, line, C_FG);
  asciiize(chName, tmp, sizeof(tmp));
  snprintf(line, sizeof(line), "CH: %s", chName[0] ? tmp : "(none)");
  row(4, line, C_FG);

  // last message, wrapped over the free rows between the channel row and the footer
  uint8_t first = 5;
  uint8_t last = g_rows - 2;
  char wrapped[RC_MAX_TEXT + RC_MAX_NAME + 8];
  if (hasLast) {
    char f[RC_MAX_NAME + 1];
    char t[RC_MAX_TEXT + 1];
    asciiize(from, f, sizeof(f));
    asciiize(text, t, sizeof(t));
    snprintf(wrapped, sizeof(wrapped), "%s: %s", f, t);
  } else {
    snprintf(wrapped, sizeof(wrapped), "No messages yet");
  }
  size_t len = strlen(wrapped);
  for (uint8_t r = first; r <= last; r++) {
    size_t off = (size_t)(r - first) * g_cols;
    char seg[40] = "";
    if (off < len) {
      size_t take = len - off < g_cols ? len - off : g_cols;
      if (take > sizeof(seg) - 1) take = sizeof(seg) - 1;
      memcpy(seg, wrapped + off, take);
      seg[take] = 0;
      if (r == last && off + take < len && take >= 1) seg[take - 1] = '~';   // cut marker
    }
    row(r, seg, hasLast ? C_FG : C_DIM);
  }
#if defined(RC_BOARD_TEMBED)
  footer("turn:screen click:ch");
#else
  footer("A:screen B:channel");
#endif
}

static void drawWifi() {
  char line[64];
  char ssid[24], pass[RC_AP_PASS_MAX + 1];
  bool setupDone;
  {
    Lock l;
    strlcpy(ssid, g_state.ssid, sizeof(ssid));
    strlcpy(pass, g_state.apPass, sizeof(pass));
    setupDone = g_state.setupDone;
  }
  bool show = !setupDone || (g_revealOn && (int32_t)(millis() - g_revealUntil) < 0);
  if (g_revealOn && !show) g_revealOn = false;

  row(0, "Wi-Fi", C_FG, C_ACC);
  snprintf(line, sizeof(line), "%s", ssid);
  row(1, line, C_FG);
  if (show) snprintf(line, sizeof(line), "pw:%s", pass);
  else snprintf(line, sizeof(line), "pw:**********");
  row(2, line, show ? C_WARN : C_DIM);
  row(3, "192.168.4.1", C_FG);
  snprintf(line, sizeof(line), "phones: %u", (unsigned)wifiStationCount());
  row(4, line, C_FG);
  row(5, setupDone ? "" : "Open page, do setup", C_WARN);
#if defined(RC_BOARD_TEMBED)
  footer(show ? "pw visible 30s" : "hold click: show pw");
#else
  footer(show ? "pw visible 30s" : "hold A: show pw");
#endif
}

static void drawRadio() {
  char line[64];
  RadioStats rs;
  bool ready;
  {
    Lock l;
    rs = g_state.radio;
    ready = g_state.radioReady;
  }
  row(0, "Radio", C_FG, C_ACC);
  if (ready) snprintf(line, sizeof(line), "%lu.%03lu MHz", (unsigned long)(rs.freqKHz / 1000), (unsigned long)(rs.freqKHz % 1000));
  else snprintf(line, sizeof(line), "ERR %d: no CC1101", (int)rs.err);
  row(1, line, ready ? C_OK : C_ERR);
  if (ready) snprintf(line, sizeof(line), "RSSI %d dBm", (int)rs.rssi);
  else snprintf(line, sizeof(line), "RSSI --");
  row(2, line, C_FG);
  if (ready) snprintf(line, sizeof(line), "LQI %u", (unsigned)rs.lqi);
  else snprintf(line, sizeof(line), "LQI --");
  row(3, line, C_FG);
  snprintf(line, sizeof(line), "TX %lu RX %lu", (unsigned long)rs.sent, (unsigned long)rs.recv);
  row(4, line, C_FG);
  snprintf(line, sizeof(line), "lost %lu crc %lu", (unsigned long)rs.lost, (unsigned long)rs.crc);
  row(5, line, C_FG);
  snprintf(line, sizeof(line), "air %lu/%lu s", (unsigned long)(rs.dutyUsed / 1000), (unsigned long)(rs.dutyBudget / 1000));
  row(6, line, C_FG);

#if defined(RC_BOARD_TEMBED)
  footer("turn: screen");
#else
  footer("A: screen");
#endif
}

static void redraw() {
  if (g_screen != g_lastScreen) {
    clearCache();
    g_lastScreen = g_screen;
  }
  switch (g_screen) {
    case 0: drawMain(); break;
    case 1: drawWifi(); break;
    default: drawRadio(); break;
  }
}

static void nextScreen(int dir) {
  g_screen = (uint8_t)((g_screen + SCREENS + dir) % SCREENS);
}

static void revealPassword() {
  g_revealOn = true;
  g_revealUntil = millis() + REVEAL_MS;
  g_screen = 1;
}

// ---------------------------------------------------------------------------
// Inputs
// ---------------------------------------------------------------------------
#if defined(RC_BOARD_TEMBED)

static portMUX_TYPE s_encMux = portMUX_INITIALIZER_UNLOCKED;
static volatile int16_t s_encAcc = 0;
static volatile uint8_t s_encPrev = 0;
// Quadrature decoder: index = (previous AB << 2) | current AB, value = -1 / 0 / +1.
static const int8_t ENC_TABLE[16] DRAM_ATTR = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};

static void IRAM_ATTR encIsr() {
  uint8_t cur = (uint8_t)((gpio_get_level((gpio_num_t)RC_PIN_ENC_A) << 1) | gpio_get_level((gpio_num_t)RC_PIN_ENC_B));
  portENTER_CRITICAL_ISR(&s_encMux);
  s_encPrev = (uint8_t)(((s_encPrev << 2) | cur) & 0x0F);
  s_encAcc += ENC_TABLE[s_encPrev];
  portEXIT_CRITICAL_ISR(&s_encMux);
}

static void pollInput(uint32_t now) {
  // rotation
  int16_t acc;
  portENTER_CRITICAL(&s_encMux);
  acc = s_encAcc;
  int16_t steps = acc / RC_ENC_STEPS;
  s_encAcc = acc - steps * RC_ENC_STEPS;
  portEXIT_CRITICAL(&s_encMux);
  if (steps != 0) {
#if RC_ENC_REVERSE
    steps = -steps;
#endif
    nextScreen(steps > 0 ? 1 : -1);
  }

  // push button: short = next channel, long = reveal password
  static bool down = false;
  static bool longDone = false;
  static uint32_t downAt = 0;
  static uint32_t changedAt = 0;
  bool pressed = digitalRead(RC_PIN_ENC_KEY) == LOW;
  if (pressed != down && now - changedAt > 30) {        // 30 ms debounce
    changedAt = now;
    down = pressed;
    if (down) {
      downAt = now;
      longDone = false;
    } else if (!longDone) {
      channelSelectNext();
    }
  }
  if (down && !longDone && now - downAt >= 800) {
    longDone = true;
    revealPassword();
  }
}

#else

static void pollInput(uint32_t now) {
  (void)now;
  M5.update();
  if (M5.BtnA.wasHold()) {
    revealPassword();
  } else if (M5.BtnA.wasClicked()) {
    nextScreen(1);
  }
  if (M5.BtnB.wasClicked()) channelSelectNext();
}

#endif

// ---------------------------------------------------------------------------
void displayBegin() {
#if defined(RC_DISPLAY_TFTESPI)
  pinMode(RC_PIN_TFT_BL, OUTPUT);
  digitalWrite(RC_PIN_TFT_BL, HIGH);
  GFX.init();
  GFX.setRotation(RC_SCREEN_ROTATION);
  // Encoder: both channels interrupt on any edge.
  s_encPrev = (uint8_t)((digitalRead(RC_PIN_ENC_A) << 1) | digitalRead(RC_PIN_ENC_B));
  attachInterrupt(digitalPinToInterrupt(RC_PIN_ENC_A), encIsr, CHANGE);
  attachInterrupt(digitalPinToInterrupt(RC_PIN_ENC_B), encIsr, CHANGE);
#else
  auto cfg = M5.config();
  cfg.serial_baudrate = 0;       // Serial is started in setup()
  cfg.clear_display = true;
  cfg.output_power = false;      // do not switch the Grove / HY2.0 5 V output on
  cfg.internal_imu = false;
  cfg.internal_rtc = false;
  cfg.internal_spk = false;
  cfg.internal_mic = false;      // StickC Plus2: the microphone uses G0, which is the CC1101 CS
  M5.begin(cfg);
  GFX.setRotation(RC_SCREEN_ROTATION);
  GFX.setBrightness(110);
#endif
  GFX.setTextSize(2);          // default datum on both libraries is top-left
  g_cols = (uint8_t)(GFX.width() / CHAR_W);
  g_rows = (uint8_t)(GFX.height() / ROW_H);
  if (g_rows > MAX_ROWS) g_rows = MAX_ROWS;
  GFX.fillScreen(C_BG);
  clearCache();
  redraw();
}

void displayLoop(uint32_t now) {
  pollInput(now);
  if (now - g_lastDraw >= DRAW_PERIOD_MS) {
    g_lastDraw = now;
    redraw();
  }
}
