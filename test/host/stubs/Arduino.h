#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
typedef int BaseType_t;
#define pdPASS 1
inline BaseType_t xTaskCreate(void (*)(void*), const char*, uint32_t, void*, int, void*) { return 0; }
inline void vTaskDelete(void*) {}
inline void vTaskDelay(int) {}
