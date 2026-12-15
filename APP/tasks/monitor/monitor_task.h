/**
  ******************************************************************************
  * @file    monitor_task.h
  * @brief   FreeRTOS 监控任务入口。
  ******************************************************************************
  */

#ifndef MONITOR_TASK_H
#define MONITOR_TASK_H

#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"

TaskHandle_t monitor_task_create(void);
void monitor_task(void *handle);

#endif /* MONITOR_TASK_H */
