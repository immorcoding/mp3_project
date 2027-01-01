/**
  ******************************************************************************
  * @file    settings_app.c
  * @brief   设置应用的 Boot 入口实现。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_app.h"
#include "APP/apps/settings/settings_store.h"

/**
 * @brief 注册表的 boot_init：在创建任务前初始化设置应用静态存储与私有短锁。
 * @note  仅做静态内存清零/默认值写入与静态互斥量创建，不碰文件接口、不阻塞。
 */
void settings_boot_init(void)
{
    settings_store_boot_init();
}
