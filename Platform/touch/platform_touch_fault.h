/**
  ******************************************************************************
  * @file    platform_touch_fault.h
  * @brief   触摸读点失败计数、停用判定与故障报告（Platform Touch 私有，不依赖 HAL）。
  *
  * @details
  *          HWD-7：读失败只丢这一帧并重置 I2C；从连续失败的第一次起计时，连续
  *          失败满停用时长才停用（用户 2026-12-14 决定按时间算，不按次数折算）；
  *          任何一次读成功清零。时间由调用者传入，本块只做计数与判定，
  *          I2C 重置与日志由调用者做。
  ******************************************************************************
  */

#ifndef PLATFORM_TOUCH_FAULT_H
#define PLATFORM_TOUCH_FAULT_H

#include <stdbool.h>
#include <stdint.h>

#include "Platform/touch/platform_touch.h"

/** @brief 一次读失败之后调用者该做什么。 */
typedef enum
{
    PLATFORM_TOUCH_FAULT_RETRY = 0, /**< 丢弃这一帧、重置 I2C，下一帧继续读。 */
    PLATFORM_TOUCH_FAULT_DISABLE    /**< 连续失败已满停用时长：停用触摸，不再访问 I2C。 */
} platform_touch_fault_verdict_t;

/** @brief 失败计数状态；字段只由本块函数读写。 */
typedef struct
{
    uint32_t disable_ms;                        /**< 连续失败持续满此毫秒数即停用。 */
    uint32_t consecutive;                       /**< 当前连续失败次数。 */
    uint32_t first_failure_ms;                  /**< 本轮连续失败第一次的时刻（毫秒）。 */
    bool disabled;                              /**< 已停用。 */
    Platform_Touch_FaultReportTypeDef pending;  /**< 尚未取走的故障报告。 */
} platform_touch_fault_t;

void platform_touch_fault_init(platform_touch_fault_t *fault, uint32_t disable_ms);
platform_touch_fault_verdict_t platform_touch_fault_on_failure(
    platform_touch_fault_t *fault,
    uint32_t bus_error,
    uint32_t now_ms);
void platform_touch_fault_on_success(platform_touch_fault_t *fault);
bool platform_touch_fault_take_report(platform_touch_fault_t *fault,
                                      Platform_Touch_FaultReportTypeDef *report);

#endif /* PLATFORM_TOUCH_FAULT_H */
