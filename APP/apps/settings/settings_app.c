/**
  ******************************************************************************
  * @file    settings_app.c
  * @brief   设置应用的 Boot 入口实现。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_app.h"
#include "APP/apps/settings/settings_about.h"
#include "APP/apps/settings/settings_foreground.h"
#include "APP/apps/settings/settings_keys.h"
#include "APP/apps/settings/settings_persistence.h"
#include "APP/apps/settings/settings_store.h"

/**
 * @brief 注册表的 boot_init：在创建任务前初始化设置应用静态存储、按键队列、界面数据格子、私有短锁与持久化状态。
 * @note  仅做静态内存清零/默认值写入、界面格子与静态互斥量创建，不碰文件接口、不阻塞。
 */
void settings_boot_init(void)
{
    settings_store_boot_init();
    settings_keys_boot_init();
    settings_about_cells_boot_init();
    settings_foreground_boot_init();
    settings_persistence_boot_init();
}
