/**
  ******************************************************************************
  * @file    settings_keys.h
  * @brief   自定义物理按键事件统一公开触发入口（供模拟器键盘 1/2/3 与后续硬件按键任务调用）。
  *
  * @details
  *          本头不在 ARC-23 跨应用白名单内，仅供非其他应用上下文（如 PC 模拟器或后续
  *          硬件按键扫描任务）投递按键按下事件。事件经无锁单生产者/单消费者静态队列
  *          交给 GUI Task 在 gui_settings_step() 中顺序消费，保证 LVGL 切屏绝不跨线程调用。
  ******************************************************************************
  */

#ifndef SETTINGS_KEYS_H
#define SETTINGS_KEYS_H

#include <stdbool.h>

#include "APP/apps/settings/settings_snapshot.h"
#include "Service/service.h"

/** @brief 自定义物理按键通道编号。 */
typedef enum
{
    SETTINGS_KEY_1 = 0U, /**< 自定义按键 1（出厂默认 Lock Screen）。 */
    SETTINGS_KEY_2 = 1U, /**< 自定义按键 2（出厂默认 Play / Pause）。 */
    SETTINGS_KEY_3 = 2U  /**< 自定义按键 3（出厂默认 Next Track）。 */
} Settings_KeyIdTypeDef;

Service_StatusTypeDef Settings_KeyPress(Settings_KeyIdTypeDef key);

void settings_keys_boot_init(void);
bool settings_keys_pop(Settings_KeyIdTypeDef *out_key);

#endif /* SETTINGS_KEYS_H */
