/**
  ******************************************************************************
  * @file    platform_touch_fault.c
  * @brief   触摸读点失败计数、停用判定与故障报告。
  *
  * @details
  *          只做整数与标志运算，不包含 HAL、FreeRTOS 或日志，主机测试直接覆盖
  *          （Tests/touch）。调用者（platform_touch.c）每次读点后报告成败，按判定
  *          重置 I2C 或停用；GUI Service 在帧路径之外取走报告记日志。
  ******************************************************************************
  */

#include "Platform/touch/platform_touch_fault.h"

#include <stddef.h>

/**
  * @brief  清零计数并设定连续失败上限。
  * @param[out] fault 失败计数状态。
  * @param[in] limit 连续失败上限；传 0 按 1 处理（第一次失败即停用）。
  */
void platform_touch_fault_init(platform_touch_fault_t *fault, uint32_t limit)
{
    if (fault == NULL)
    {
        return;
    }

    fault->limit = (limit == 0u) ? 1u : limit;
    fault->consecutive = 0u;
    fault->disabled = false;
    fault->pending.Events = 0u;
    fault->pending.FirstBusError = 0u;
    fault->pending.RecoveredAfter = 0u;
    fault->pending.DisabledAfter = 0u;
}

/**
  * @brief  记一次读失败并给出判定。
  * @param[in,out] fault 失败计数状态。
  * @param[in] bus_error 本次失败的 PLATFORM_TOUCH_BUS_ERROR_* 组合；只在一轮故障的首次失败时记入报告。
  * @retval PLATFORM_TOUCH_FAULT_RETRY 未达上限：丢弃这一帧、重置 I2C 后继续。
  * @retval PLATFORM_TOUCH_FAULT_DISABLE 已达上限或此前已停用：不再访问 I2C。
  * @note   同一轮故障只在首次失败与停用时各报告一次，不刷屏。
  */
platform_touch_fault_verdict_t platform_touch_fault_on_failure(
    platform_touch_fault_t *fault,
    uint32_t bus_error)
{
    if (fault == NULL)
    {
        return PLATFORM_TOUCH_FAULT_DISABLE;
    }

    if (fault->disabled)
    {
        return PLATFORM_TOUCH_FAULT_DISABLE;
    }

    fault->consecutive++;
    if (fault->consecutive == 1u)
    {
        fault->pending.Events |= PLATFORM_TOUCH_FAULT_EVENT_FAILED;
        fault->pending.FirstBusError = bus_error;
    }

    if (fault->consecutive >= fault->limit)
    {
        fault->disabled = true;
        fault->pending.Events |= PLATFORM_TOUCH_FAULT_EVENT_DISABLED;
        fault->pending.DisabledAfter = fault->consecutive;
        return PLATFORM_TOUCH_FAULT_DISABLE;
    }

    return PLATFORM_TOUCH_FAULT_RETRY;
}

/**
  * @brief  记一次读成功：此前有连续失败时报告恢复并清零计数。
  * @param[in,out] fault 失败计数状态。
  * @note   停用后调用者不再读点，本函数也不会把停用撤销。
  */
void platform_touch_fault_on_success(platform_touch_fault_t *fault)
{
    if ((fault == NULL) || fault->disabled || (fault->consecutive == 0u))
    {
        return;
    }

    fault->pending.Events |= PLATFORM_TOUCH_FAULT_EVENT_RECOVERED;
    fault->pending.RecoveredAfter = fault->consecutive;
    fault->consecutive = 0u;
}

/**
  * @brief  取走自上次取走以来的故障报告。
  * @param[in,out] fault 失败计数状态；取走后待报告清空。
  * @param[out] report 接收报告；无事件时写入全 0。
  * @retval true 有事件，report 有效。
  * @retval false 无事件或参数无效。
  */
bool platform_touch_fault_take_report(platform_touch_fault_t *fault,
                                      Platform_Touch_FaultReportTypeDef *report)
{
    if ((fault == NULL) || (report == NULL))
    {
        return false;
    }

    *report = fault->pending;
    fault->pending.Events = 0u;
    fault->pending.FirstBusError = 0u;
    fault->pending.RecoveredAfter = 0u;
    fault->pending.DisabledAfter = 0u;
    return report->Events != 0u;
}
