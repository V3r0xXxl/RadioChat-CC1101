#include "state.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

AppState g_state;
volatile bool g_channelsChanged = false;

static SemaphoreHandle_t s_mutex = nullptr;
static volatile uint32_t s_restartAt = 0;     // 0 = nothing scheduled

Lock::Lock() {
  if (s_mutex) xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY);
}

Lock::~Lock() {
  if (s_mutex) xSemaphoreGiveRecursive(s_mutex);
}

void stateInit() {
  s_mutex = xSemaphoreCreateRecursiveMutex();
  memset(&g_state, 0, sizeof(g_state));
}

void stateSetLast(const char* from, const char* text) {
  Lock l;
  strlcpy(g_state.lastFrom, from ? from : "", sizeof(g_state.lastFrom));
  strlcpy(g_state.lastText, text ? text : "", sizeof(g_state.lastText));
  g_state.hasLast = true;
}

void stateScheduleRestart(uint32_t inMs) {
  uint32_t t = millis() + inMs;
  if (t == 0) t = 1;
  s_restartAt = t;
}

bool stateRestartDue() {
  uint32_t t = s_restartAt;
  return t != 0 && (int32_t)(millis() - t) >= 0;
}
