/**
  ******************************************************************************
  * @file    settings_snapshot.h
  * @brief   系统设置公开只读快照头（ARC-23 跨应用白名单唯一例外）。
  *
  * @details
  *          其他应用与任务只能包含本头并按值调用 Settings_SnapshotRead() 读取最新
  *          已生效的系统设置副本；本头不暴露任何写入口、内部锁、文件令牌或界面
  *          交接单元（ADR-0027）。
  ******************************************************************************
  */

#ifndef SETTINGS_SNAPSHOT_H
#define SETTINGS_SNAPSHOT_H

#include <stdbool.h>
#include <stdint.h>

#define SETTINGS_CUSTOM_KEY_COUNT       (3U)    /* 自定义物理按键通道数（Key 1..3）。 */
#define SETTINGS_VOLUME_MIN             (0U)    /* 系统音量百分比下限。 */
#define SETTINGS_VOLUME_MAX             (100U)  /* 系统音量百分比上限。 */
#define SETTINGS_VOLUME_STEP            (5U)    /* 音量 -/+ 与按键步进单步增量。 */
#define SETTINGS_VOLUME_DEFAULT         (60U)   /* 出厂与冷启动默认系统音量百分比。 */
#define SETTINGS_APPEARANCE_COUNT       (2U)    /* 有效界面外观枚举个数。 */
#define SETTINGS_AUTOLOCK_COUNT         (4U)    /* 有效自动锁屏档位枚举个数。 */
#define SETTINGS_KEY_ACTION_COUNT       (7U)    /* 有效自定义按键动作枚举个数。 */

/** @brief 界面外观枚举；冷启动与出厂默认采用 Solid。 */
typedef enum
{
    SETTINGS_APPEARANCE_SOLID = 0U,   /**< 近黑纯色外观（出厂默认）。 */
    SETTINGS_APPEARANCE_DEFAULT = 1U  /**< 系统壁纸与音乐页局部毛玻璃外观。 */
} Settings_AppearanceTypeDef;

/** @brief 无操作自动回锁屏档位；出厂默认关闭。 */
typedef enum
{
    SETTINGS_AUTOLOCK_OFF = 0U,    /**< 关闭自动锁屏（出厂默认）。 */
    SETTINGS_AUTOLOCK_1_MIN = 1U,  /**< 无操作 1 分钟回锁屏。 */
    SETTINGS_AUTOLOCK_3_MIN = 2U,  /**< 无操作 3 分钟回锁屏。 */
    SETTINGS_AUTOLOCK_5_MIN = 3U   /**< 无操作 5 分钟回锁屏。 */
} Settings_AutoLockTypeDef;

/** @brief 自定义物理按键单击绑定动作。 */
typedef enum
{
    SETTINGS_KEY_ACTION_LOCK_SCREEN = 0U,  /**< 锁屏（Key 1 出厂默认）。 */
    SETTINGS_KEY_ACTION_PLAY_PAUSE = 1U,   /**< 播放/暂停（Key 2 出厂默认）。 */
    SETTINGS_KEY_ACTION_NEXT_TRACK = 2U,   /**< 下一首（Key 3 出厂默认）。 */
    SETTINGS_KEY_ACTION_PREV_TRACK = 3U,   /**< 上一首。 */
    SETTINGS_KEY_ACTION_VOLUME_UP = 4U,    /**< 音量加。 */
    SETTINGS_KEY_ACTION_VOLUME_DOWN = 5U,  /**< 音量减。 */
    SETTINGS_KEY_ACTION_NONE = 6U          /**< 无动作。 */
} Settings_KeyActionTypeDef;

/** @brief 跨模块按值读取的系统设置只读快照。 */
typedef struct
{
    Settings_AppearanceTypeDef Appearance;                         /**< 当前生效的界面外观。 */
    uint8_t                    VolumePercent;                      /**< 当前系统音量百分比（0..100）。 */
    Settings_AutoLockTypeDef   AutoLock;                           /**< 当前自动锁屏档位。 */
    Settings_KeyActionTypeDef  KeyBindings[SETTINGS_CUSTOM_KEY_COUNT]; /**< Key 1..3 的单击动作绑定。 */
} Settings_SnapshotTypeDef;

void Settings_SnapshotRead(Settings_SnapshotTypeDef *snapshot);

#endif /* SETTINGS_SNAPSHOT_H */
