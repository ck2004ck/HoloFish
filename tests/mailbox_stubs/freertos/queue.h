#pragma once
#include "M5Unified.h"
inline int xQueuePeek(QueueHandle_t q,void* item,unsigned){if(q->items.empty())return pdFALSE;memcpy(item,q->items.front().data(),q->size);return pdTRUE;}
inline int xQueueOverwrite(QueueHandle_t q,const void* item){q->items.clear();return xQueueSend(q,item,0);}
