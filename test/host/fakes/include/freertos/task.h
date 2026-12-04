#ifndef FAKE_FREERTOS_TASK_H
#define FAKE_FREERTOS_TASK_H

#include "freertos/FreeRTOS.h"

TickType_t xTaskGetTickCount(void);
/* Advances the fake clock instead of sleeping. */
void vTaskDelay(TickType_t ticks);

#endif
