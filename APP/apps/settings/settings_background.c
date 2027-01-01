/**
  ******************************************************************************
  * @file    settings_background.c
  * @brief   设置应用的后台单步入口：驱动机内盘双槽持久化状态机。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_background.h"
#include "APP/apps/settings/settings_persistence.h"

/**
 * @brief 注册表的 background_step：按单步预算推进机内盘双槽读取与原位覆写同步。
 * @return 距离下一次调用的建议等待毫秒数，空闲时为 BACKGROUND_WAIT_FOREVER。
 * @note  单步至多一次耗时文件调用，遵循 ARC-22 与 ADR-0027。
 */
uint32_t settings_background_step(void)
{
    return settings_persistence_background_step();
}
