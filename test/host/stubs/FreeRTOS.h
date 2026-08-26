#ifndef STUB_FREERTOS_H
#define STUB_FREERTOS_H
#include "basic_types.h"
#define pdPASS            1
#define pdTRUE            1
#define tskIDLE_PRIORITY  0
#define portTICK_RATE_MS  1
void *pvPortMalloc(size_t n);
void  vPortFree(void *p);
#endif
