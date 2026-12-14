/**
 ******************************************************************************
 * @file    app_task_loop.h
 * @brief   前台、后台任务一圈共用的两个小函数：毫秒换成等待 tick、向任务发叫醒通知。
 *
 * @details
 *          两个任务的循环结构相同（调一遍单步函数、取最小返回值当睡眠时长、等通知），区别只有“一直等”的哨兵值、通知槽与叫醒位，
 *          所以换算与叫醒各写一份在这里，两个 `*_loop.c` 只传自己的常量。只含 FreeRTOS 头，主机测试经共用 FreeRTOS 桩编译。
 ******************************************************************************
 */

#ifndef APP_TASK_LOOP_H
#define APP_TASK_LOOP_H

#include <stdint.h>

#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"

/**
 * @brief  毫秒换成等待 tick。
 * @param[in] wait_ms 毫秒；0 马上，等于 `forever_ms` 一直等通知。
 * @param[in] forever_ms “一直等”的哨兵值（各任务自己的 `*_WAIT_FOREVER`）。
 * @return tick 数。非零毫秒向上取整，不会变成 0；有限的等待不会等于 `portMAX_DELAY`。
 * @note   `INCLUDE_vTaskSuspend` 为 0，`portMAX_DELAY` 在内核里只是约 49.7 天的有限超时，到期后任务多跑一圈，无害。
 */
static inline TickType_t app_task_loop_wait_ticks(uint32_t wait_ms, uint32_t forever_ms)
{
    uint64_t ticks;

    if (wait_ms == forever_ms)
    {
        return portMAX_DELAY;
    }

    ticks = (((uint64_t)wait_ms * (uint64_t)configTICK_RATE_HZ) + 999ULL) / 1000ULL;
    if (ticks >= (uint64_t)portMAX_DELAY)
    {
        return (TickType_t)(portMAX_DELAY - 1U);
    }

    return (TickType_t)ticks;
}

/**
 * @brief  向任务的一个通知槽置位叫醒位（`eSetBits`：连叫几次合并成一次醒）。
 * @param[in] task 要叫醒的任务；NULL（任务还没绑定句柄）时什么都不做，因为任务第一圈本来就调所有单步函数。
 * @param[in] notify_index 该任务的唯一等待槽。
 * @param[in] wake_flag 叫醒位。
 * @note   任务上下文调用，不得从 ISR 调用。
 */
static inline void app_task_loop_wake(TaskHandle_t task, UBaseType_t notify_index, uint32_t wake_flag)
{
    if (task != NULL)
    {
        (void)xTaskNotifyIndexed(task, notify_index, wake_flag, eSetBits);
    }
}

#endif /* APP_TASK_LOOP_H */
