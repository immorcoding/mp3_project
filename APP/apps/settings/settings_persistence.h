/**
  ******************************************************************************
  * @file    settings_persistence.h
  * @brief   设置应用私有双槽持久化、界面交接格子与后台单步引擎接口。
  *
  * @details
  *          仅限 `APP/apps/settings/` 内部使用（不在 ARC-23 跨应用白名单内）。
  *          GUI 分区只经 `settings_cell_save_request` 向后台提交保存需求，后台作业
  *          只经 `settings_cell_persist_status` 向 GUI 回传恢复结果与 `Session only`
  *          状态；两格各自严格单一写者（ARC-24）。
  ******************************************************************************
  */

#ifndef SETTINGS_PERSISTENCE_H
#define SETTINGS_PERSISTENCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "APP/apps/settings/settings_config.h"
#include "APP/apps/settings/settings_snapshot.h"
#include "APP/ui_cell/ui_cell.h"

#define SETTINGS_FIELD_APPEARANCE       (1U << 0)  /* 本轮会话用户已主动修改界面外观。 */
#define SETTINGS_FIELD_VOLUME           (1U << 1)  /* 本轮会话用户已主动修改系统音量。 */
#define SETTINGS_FIELD_AUTOLOCK         (1U << 2)  /* 本轮会话用户已主动修改自动锁屏档位。 */
#define SETTINGS_FIELD_KEY1             (1U << 3)  /* 本轮会话用户已主动修改 Key 1 绑定。 */
#define SETTINGS_FIELD_KEY2             (1U << 4)  /* 本轮会话用户已主动修改 Key 2 绑定。 */
#define SETTINGS_FIELD_KEY3             (1U << 5)  /* 本轮会话用户已主动修改 Key 3 绑定。 */

/** @brief GUI -> 后台的保存需求格载荷（GUI Task 为唯一写者）。 */
typedef struct
{
    Settings_SnapshotTypeDef Snapshot;  /**< GUI 侧最新的预期系统设置副本。 */
    uint32_t EditSeq;                   /**< 用户主动修改递增序号（初始 0）。 */
    uint32_t LastEditTickMs;            /**< 最近一次用户修改时的 FreeRTOS tick（ms）。 */
    uint32_t FlushSeq;                  /**< 请求立即冲刷未存修改的递增序号（离页/锁屏时递增）。 */
    uint32_t AckedLoadSeq;              /**< GUI 已并入的最近一次后台加载序号。 */
    uint8_t UserEditedMask;             /**< 本轮会话用户已修改的设置项位掩码（SETTINGS_FIELD_*）。 */
} Settings_SaveRequestTypeDef;

/** @brief 后台 -> GUI 的持久化状态与开机恢复格载荷（Background Task 为唯一写者）。 */
typedef struct
{
    Settings_SnapshotTypeDef LoadedSnapshot; /**< 从机内盘恢复出的最新完好设置（HasLoadedRecord 为真时有效）。 */
    uint32_t LoadSeq;                        /**< 每次完成一轮机内盘探测后递增。 */
    uint32_t SavedEditSeq;                   /**< 后台已成功落盘同步的最高 EditSeq。 */
    bool HasLoadedRecord;                    /**< 本轮探测是否命中有效记录。 */
    bool SessionOnly;                        /**< true 表示机内盘未挂载或读写失败，显示 Session only 胶囊。 */
} Settings_PersistStatusTypeDef;

extern UiCellTypeDef settings_cell_save_request;
extern UiCellTypeDef settings_cell_persist_status;

void settings_persistence_boot_init(void);
bool settings_persistence_encode(
    const Settings_SnapshotTypeDef *snapshot,
    uint64_t generation,
    uint8_t out_bytes[SETTINGS_RECORD_BYTES]);
bool settings_persistence_decode(
    const uint8_t *bytes,
    size_t length,
    Settings_SnapshotTypeDef *out_snapshot,
    uint64_t *out_generation);
void settings_persistence_merge_loaded(
    Settings_SnapshotTypeDef *target,
    const Settings_SnapshotTypeDef *loaded,
    uint8_t user_edited_mask);
uint32_t settings_persistence_background_step(void);

#endif /* SETTINGS_PERSISTENCE_H */
