#ifndef STUB_TASK_H
#define STUB_TASK_H
#include "FreeRTOS.h"
typedef void *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
int  xTaskCreate(TaskFunction_t fn, const char *name, unsigned short stack,
                 void *arg, unsigned prio, TaskHandle_t *out);
void vTaskDelay(unsigned ticks);
void vTaskDelete(TaskHandle_t t);
#endif
