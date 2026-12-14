/**
  ******************************************************************************
  * @file    log_task.c
  * @brief   FreeRTOS 日志消费任务实现。
  *
  * @details
  *          本任务是 Service_Log ready queue 的唯一消费者；它周期性推进日志核心的
  *          已绑定输出后端，并在每轮最多消费一条任务日志消息。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "APP/tasks/log/log_task.h"

#include "APP/app_config.h"
#include "Service/log/log_service.h"

#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"

/**
  * @brief  周期性推进日志输出并从 Service_Log 转交一条消息。
  * @param  handle 未使用，保留以满足 FreeRTOS TaskFunction_t。
  * @note   本任务不拥有日志消息块；Service_Log_Consume() 完成 ready queue 到
  *         Components/log 的转交，并负责归还消息块。5 ms 周期使 USB 暂忙时
  *         不会忙等，同时保证端口恢复后能尽快继续输出。
  */
void log_task(void *handle)
{
    (void)handle;

    for (;;)
    {
        vTaskDelay(pdMS_TO_TICKS(5));
        (void)Service_Log_Consume();
    }
}

/**
 * @brief  创建日志任务（动态栈）。
 * @return 任务句柄；创建失败（内核堆不足）为 NULL。
 * @note   由 Boot 任务（`app_tasks.c`）调用。必须晚于 `Service_Log_Init()`：任务一运行就消费日志队列。
 */
TaskHandle_t log_task_create(void)
{
    TaskHandle_t task = NULL;

    if (xTaskCreate(log_task,
                    APP_LOG_TASK_NAME,
                    APP_LOG_TASK_STACK_WORDS,
                    NULL,
                    APP_LOG_TASK_PRIORITY,
                    &task) != pdPASS)
    {
        return NULL;
    }

    return task;
}
