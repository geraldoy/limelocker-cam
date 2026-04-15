// FreeRTOS minimal mock for native tests
#pragma once
#include <stdint.h>

typedef void* QueueHandle_t;
typedef void* TaskHandle_t;

// No-op queue operations (native tests don't exercise inter-core queues)
inline QueueHandle_t xQueueCreate(int, int) { return nullptr; }
inline int xQueueSend(QueueHandle_t, const void*, int) { return 1; }
inline int xQueueReceive(QueueHandle_t, void*, int) { return 0; }
inline int uxQueueMessagesWaiting(QueueHandle_t) { return 0; }
