#pragma once
#include "../native_stubs/M5Unified.h"
#include <atomic>
using TaskHandle_t=void*;using BaseType_t=int;using portMUX_TYPE=int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) ((void)0)
#define portEXIT_CRITICAL(p) ((void)0)
#define pdMS_TO_TICKS(n) (n)
constexpr int pdPASS=1;
inline TaskHandle_t xTaskGetCurrentTaskHandle(){return (void*)1;}
inline int xTaskCreatePinnedToCore(void(*)(void*),const char*,unsigned,void*,unsigned,TaskHandle_t* out,int){*out=(void*)1;return 1;}
inline int xQueuePeek(QueueHandle_t q,void* out,unsigned){if(q->items.empty())return 0;memcpy(out,q->items.front().data(),q->size);return 1;}
inline void xQueueOverwrite(QueueHandle_t q,const void* item){q->items.clear();xQueueSend(q,item,0);}
struct MockESP{unsigned getFreeHeap(){return 120000;}unsigned getMinFreeHeap(){return 90000;}};static MockESP ESP;
