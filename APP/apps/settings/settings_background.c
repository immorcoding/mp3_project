/**
  ******************************************************************************
  * @file    settings_background.c
  * @brief   设置应用的后台单步入口：当前阶段未接入持久化写盘，直接等待通知。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_background.h"
#include "APP/tasks/background/background_task_config.h"

/**
 * @brief 注册表的 background_step：当前未启用机内盘双槽持久化，直接等待唤醒通知。
 * @return BACKGROUND_WAIT_FOREVER。
 * @note  后续持久化切片将在本入口接入单步读取与双槽覆写（ARC-22、ADR-0027）。
 */
uint32_t settings_background_step(void)
{
    return BACKGROUND_WAIT_FOREVER;
}
