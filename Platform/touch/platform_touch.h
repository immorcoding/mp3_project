/**
  ******************************************************************************
  * @file    platform_touch.h
  * @brief   当前 PCB 触摸控制器的 Platform Interface。
  ******************************************************************************
  */

#ifndef PLATFORM_TOUCH_H
#define PLATFORM_TOUCH_H

#include <stdbool.h>
#include <stdint.h>

#include "Platform/platform.h"

/** @brief 当前触摸控制器报告的第一触点原始坐标。 */
typedef struct
{
    bool IsPressed;
    uint16_t X;
    uint16_t Y;
} Platform_Touch_RawPointTypeDef;

/* Platform_Touch_FaultReportTypeDef.Events 的位：自上次取走以来发生过的故障事件。 */
#define PLATFORM_TOUCH_FAULT_EVENT_FAILED     0x01u  /**< 一轮故障的首次读失败（连续失败计数从 0 变 1）。 */
#define PLATFORM_TOUCH_FAULT_EVENT_RECOVERED  0x02u  /**< 失败后又读成功，连续失败计数清零。 */
#define PLATFORM_TOUCH_FAULT_EVENT_DISABLED   0x04u  /**< 连续失败满停用时长，触摸已停用且不再重试。 */

/* Platform_Touch_FaultReportTypeDef.FirstBusError 的位：首次失败时总线报告的错误种类，可多位同时出现。 */
#define PLATFORM_TOUCH_BUS_ERROR_BERR     0x01u  /**< 总线错误（非法 START/STOP）。 */
#define PLATFORM_TOUCH_BUS_ERROR_ARLO     0x02u  /**< 仲裁丢失。 */
#define PLATFORM_TOUCH_BUS_ERROR_NACK     0x04u  /**< 从机不应答。 */
#define PLATFORM_TOUCH_BUS_ERROR_TIMEOUT  0x08u  /**< 传输超时。 */
#define PLATFORM_TOUCH_BUS_ERROR_OTHER    0x10u  /**< 其他错误（溢出、外设忙等）。 */
#define PLATFORM_TOUCH_BUS_ERROR_INJECTED 0x20u  /**< Debug 故障注入钩子造出的失败，未访问 I2C。 */

/**
 * @brief 触摸读点故障报告：自上次取走以来的故障事件及其数值。
 * @note  每轮故障最多产生首次失败、恢复、停用三类事件，供调用者在 GUI 帧路径之外记日志。
 */
typedef struct
{
    uint32_t Events;          /**< PLATFORM_TOUCH_FAULT_EVENT_* 的组合；0 表示无事件。 */
    uint32_t FirstBusError;   /**< FAILED 事件时首次失败的 PLATFORM_TOUCH_BUS_ERROR_* 组合。 */
    uint32_t RecoveredAfter;  /**< RECOVERED 事件时恢复前的连续失败次数。 */
    uint32_t DisabledAfter;   /**< DISABLED 事件时停用前的连续失败次数。 */
    uint32_t DisabledAfterMs; /**< DISABLED 事件时从本轮第一次失败到停用的毫秒数。 */
} Platform_Touch_FaultReportTypeDef;

Platform_StatusTypeDef Platform_Touch_Init(void);
bool Platform_Touch_IsAvailable(void);
Platform_StatusTypeDef Platform_Touch_ReadID(uint8_t *chip_id);
Platform_StatusTypeDef Platform_Touch_ReadRawPoint(
    Platform_Touch_RawPointTypeDef *point);
bool Platform_Touch_TakeFaultReport(Platform_Touch_FaultReportTypeDef *report);

#endif /* PLATFORM_TOUCH_H */
