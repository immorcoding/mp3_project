/**
  ******************************************************************************
  * @file    settings_about.h
  * @brief   Settings About 卡片跨任务界面数据格子与 5 行只读文本纯格式化接口。
  *
  * @details
  *          只供 APP/apps/settings/ 内部使用（ARC-23）。跨任务交接严格遵守单写者
  *          规则（ARC-24）：需求格（Settings 是否前台可见）由 GUI Task 写并叫醒
  *          前台任务；结果格（SD/Flash 卷状态与结温读数）由前台任务写，GUI 按需
  *          无阻塞读取。
  ******************************************************************************
  */

#ifndef SETTINGS_ABOUT_H
#define SETTINGS_ABOUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "APP/ui_cell/ui_cell.h"
#include "Service/gui/gui_service.h"

/** @brief GUI 写给前台任务的 About 需求格：表达 Settings 页当前是否前台可见。 */
typedef struct
{
    bool settings_visible; /**< true 表示主界面活动且当前逻辑页为 Settings（非 Boot / Lock / 其他页）。 */
} Settings_AboutRequestTypeDef;

/** @brief 前台任务写给 GUI 的 About 结果格：卷只读状态与低频结温读数。 */
typedef struct
{
    bool valid;                 /**< true 表示前台任务已至少发布过一次结果。 */
    bool sd_mounted;            /**< SD 音乐卷当前是否已挂载。 */
    uint64_t sd_capacity_bytes; /**< SD 卡总容量字节数；未挂载或未知时为 0。 */
    bool flash_mounted;         /**< Flash 机内卷当前是否已挂载。 */
    bool temp_valid;            /**< true 表示 temp_mC 为最近一次有效读数。 */
    int32_t temp_mC;            /**< MCU 结温，单位为毫摄氏度。 */
} Settings_AboutResultTypeDef;

extern UiCellTypeDef settings_cell_about_request;
extern UiCellTypeDef settings_cell_about_result;

void settings_about_cells_boot_init(void);
void settings_about_format_firmware(char *out, size_t size, const char *version, const char *build_type);
void settings_about_format_sd(char *out, size_t size, bool mounted, uint64_t capacity_bytes);
void settings_about_format_flash(char *out, size_t size, bool mounted, bool *accent);
void settings_about_format_temp(char *out, size_t size, bool valid, int32_t temp_mC);
void settings_about_format_touch_font(char *out, size_t size, bool touch_available, bool cjk_font_ready);
void settings_about_build_view(
    Service_GUI_SettingsAboutTypeDef *out,
    const Settings_AboutResultTypeDef *result,
    bool touch_available,
    bool cjk_font_ready);

#endif /* SETTINGS_ABOUT_H */
