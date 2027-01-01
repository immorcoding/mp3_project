/**
  ******************************************************************************
  * @file    settings_store.h
  * @brief   设置应用私有快照存储与纯归约辅助（仅限 APP/apps/settings/ 内部使用）。
  ******************************************************************************
  */

#ifndef SETTINGS_STORE_H
#define SETTINGS_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include "APP/apps/settings/settings_snapshot.h"

void settings_store_boot_init(void);
void settings_store_defaults(Settings_SnapshotTypeDef *snapshot);
bool settings_snapshot_is_valid(const Settings_SnapshotTypeDef *snapshot);
void settings_store_publish(const Settings_SnapshotTypeDef *snapshot);
uint8_t settings_volume_step_delta(uint8_t current, int8_t delta);
uint8_t settings_volume_from_segment(uint8_t segment_index);
uint8_t settings_appearance_to_gui_theme(Settings_AppearanceTypeDef appearance);
uint32_t settings_autolock_timeout_ms(Settings_AutoLockTypeDef autolock);
Settings_KeyActionTypeDef settings_key_action_step(
    Settings_KeyActionTypeDef current,
    bool forward);

#endif /* SETTINGS_STORE_H */
