/**
  ******************************************************************************
  * @file    log_task.h
  * @brief   FreeRTOS 日志消费任务入口。
  ******************************************************************************
  */

#ifndef LOG_TASK_H
#define LOG_TASK_H

#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"

TaskHandle_t log_task_create(void);
void log_task(void *handle);

#endif /* LOG_TASK_H */
