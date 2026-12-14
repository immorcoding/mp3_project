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
  * @brief  清零计数并设定停用时长。
  * @param[out] fault 失败计数状态。
  * @param[in] disable_ms 连续失败持续满此毫秒数即停用；传 0 则第一次失败即停用。
  */
void platform_touch_fault_init(platform_touch_fault_t *fault, uint32_t disable_ms)
{
    if (fault == NULL)
    {
        return;
    }

    fault->disable_ms = disable_ms;
    fault->consecutive = 0u;
    fault->first_failure_ms = 0u;
    fault->disabled = false;
    fault->pending.Events = 0u;
    fault->pending.FirstBusError = 0u;
    fault->pending.RecoveredAfter = 0u;
    fault->pending.DisabledAfter = 0u;
    fault->pending.DisabledAfterMs = 0u;
}

/**
  * @brief  记一次读失败并给出判定。
  * @param[in,out] fault 失败计数状态。
  * @param[in] bus_error 本次失败的 PLATFORM_TOUCH_BUS_ERROR_* 组合；只在一轮故障的首次失败时记入报告。
  * @param[in] now_ms 本次失败的时刻（毫秒，单调递增，允许 32 位回绕）。
  * @retval PLATFORM_TOUCH_FAULT_RETRY 连续失败未满停用时长：丢弃这一帧、重置 I2C 后继续。
  * @retval PLATFORM_TOUCH_FAULT_DISABLE 已满停用时长或此前已停用：不再访问 I2C。
  * @note   同一轮故障只在首次失败与停用时各报告一次，不刷屏。
  */
platform_touch_fault_verdict_t platform_touch_fault_on_failure(
    platform_touch_fault_t *fault,
    uint32_t bus_error,
    uint32_t now_ms)
{
    uint32_t elapsed_ms;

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
        fault->first_failure_ms = now_ms;
    }

    /* 无符号相减：毫秒计数回绕时经过时长仍对。 */
    elapsed_ms = now_ms - fault->first_failure_ms;
    if (elapsed_ms >= fault->disable_ms)
    {
        fault->disabled = true;
        fault->pending.Events |= PLATFORM_TOUCH_FAULT_EVENT_DISABLED;
        fault->pending.DisabledAfter = fault->consecutive;
        fault->pending.DisabledAfterMs = elapsed_ms;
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
    fault->pending.DisabledAfterMs = 0u;
    return report->Events != 0u;
}
