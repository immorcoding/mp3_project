/**
  ******************************************************************************
  * @file    settings_foreground.c
  * @brief   设置应用的前台单步入口：当前阶段无周期采样，直接等待通知。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_foreground.h"
#include "APP/tasks/foreground/foreground_task_config.h"

/**
 * @brief 注册表的 foreground_step：当前无后台只读状态采集任务，直接等待唤醒通知。
 * @return FOREGROUND_WAIT_FOREVER。
 * @note  本函数不碰 Flash 卷，符合 ARC-26 前台一步规则。
 */
uint32_t settings_foreground_step(void)
{
    return FOREGROUND_WAIT_FOREVER;
}
