/**
  ******************************************************************************
  * @file    gui_settings.c
  * @brief   设置应用的 GUI 分区：外观即时切换、音量调节、只读快照发布与防刷屏日志。
  *
  * @details
  *          全部状态采用静态存储并落入 `.apps_sdram`（ARC-28，NOLOAD，在
  *          gui_settings_init() 完整清零并按快照初始化，HWD-2）。本分区只在
  *          GUI Task 中运行，不阻塞、不碰文件接口、不使用 LVGL。
  ******************************************************************************
  */

#include "APP/apps/settings/gui/gui_settings.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "APP/apps/settings/settings_about.h"
#include "APP/apps/settings/settings_config.h"
#include "APP/apps/settings/settings_snapshot.h"
#include "APP/apps/settings/settings_store.h"
#include "APP/ui_cell/ui_cell.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"
#include "Service/log/log_service.h"

/** @brief Settings 日志静态 tag（DIAG-1）。 */
static const char gui_settings_log_tag[] = "SETTINGS";

/** @brief GUI 分区运行时状态；放 `.apps_sdram`（NOLOAD，由 gui_settings_init 完整初始化）。 */
typedef struct
{
    Settings_SnapshotTypeDef current;
    bool appearance_apply_pending;
    Settings_AppearanceTypeDef pending_appearance;
    bool session_only;
    bool volume_log_dirty;
    uint32_t volume_log_dirty_tick_ms;
    uint8_t volume_last_logged;
    Settings_AboutResultTypeDef about_result;
    uint32_t about_result_seen;
    bool about_visible_sent;
    bool about_visible_dirty;
    bool about_touch_last;
    bool about_cjk_last;
} GUI_SettingsStateTypeDef;

static GUI_SettingsStateTypeDef gui_settings_state
    __attribute__((section(SETTINGS_SDRAM_SECTION), aligned(4)));

/**
 * @brief 把当前系统设置快照转换为 Service GUI 视图纯显示结构并刷新界面。
 */
static void gui_settings_apply_view(void)
{
    Service_GUI_SettingsStateTypeDef view_state;
    uint32_t i;

    view_state.appearance_default = (gui_settings_state.current.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    view_state.volume_percent = gui_settings_state.current.VolumePercent;
    view_state.autolock_index = (uint8_t)gui_settings_state.current.AutoLock;
    for (i = 0U; i < SETTINGS_CUSTOM_KEY_COUNT; i++)
    {
        view_state.key_actions[i] = (uint8_t)gui_settings_state.current.KeyBindings[i];
    }
    view_state.session_only = gui_settings_state.session_only;

    (void)Service_GUI_SettingsApply(&view_state);
}

/**
 * @brief 把当前缓存的 About 前台结果与 GUI 只读状态组装并刷新到 About 卡片。
 */
static void gui_settings_apply_about_view(void)
{
    Service_GUI_SettingsAboutTypeDef about_view;

    settings_about_build_view(&about_view,
                              &gui_settings_state.about_result,
                              gui_settings_state.about_touch_last,
                              gui_settings_state.about_cjk_last);
    (void)Service_GUI_SettingsAboutApply(&about_view);
}

/**
 * @brief 同步 Settings 可见性需求格与 About 结果格，仅在状态变化时刷新 About 卡片。
 * @note  完全无阻塞（ui_cell_try_write / ui_cell_read_if_changed），不调用任何文件或阻塞硬件接口。
 */
static void gui_settings_sync_about(void)
{
    const bool visible = Service_GUI_IsSettingsVisible();
    const bool touch_ok = Service_GUI_IsTouchAvailable();
    const bool cjk_ready = Service_GUI_IsTrackFontCjkReady();
    bool about_dirty = false;

    if (visible != gui_settings_state.about_visible_sent)
    {
        gui_settings_state.about_visible_dirty = true;
    }

    if (gui_settings_state.about_visible_dirty)
    {
        Settings_AboutRequestTypeDef req;

        req.settings_visible = visible;
        if (ui_cell_try_write(&settings_cell_about_request, &req))
        {
            gui_settings_state.about_visible_sent = visible;
            gui_settings_state.about_visible_dirty = false;
        }
    }

    if (ui_cell_read_if_changed(&settings_cell_about_result,
                                &gui_settings_state.about_result,
                                &gui_settings_state.about_result_seen))
    {
        about_dirty = true;
    }

    if ((touch_ok != gui_settings_state.about_touch_last) ||
        (cjk_ready != gui_settings_state.about_cjk_last))
    {
        gui_settings_state.about_touch_last = touch_ok;
        gui_settings_state.about_cjk_last = cjk_ready;
        about_dirty = true;
    }

    if (about_dirty)
    {
        gui_settings_apply_about_view();
    }
}

/**
 * @brief 输出一次外观切换日志。
 * @param[in] appearance 已生效的外观枚举。
 */
static void gui_settings_log_appearance(Settings_AppearanceTypeDef appearance)
{
    const char *name = (appearance == SETTINGS_APPEARANCE_DEFAULT) ? "Default" : "Solid";
    char text[SETTINGS_LOG_LINE_BYTES];

    (void)snprintf(text, sizeof(text), "Appearance -> %s", name);
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, gui_settings_log_tag, text);
}

/**
 * @brief 输出一次系统音量停稳日志。
 * @param[in] volume_percent 当前系统音量百分比（0..100）。
 */
static void gui_settings_log_volume(uint8_t volume_percent)
{
    char text[SETTINGS_LOG_LINE_BYTES];

    (void)snprintf(text, sizeof(text), "Volume -> %u%%", (unsigned)volume_percent);
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, gui_settings_log_tag, text);
}

/**
 * @brief 尝试向 GUI Service 应用目标外观，成功时同步快照、视图并记日志。
 * @param[in] target 目标外观枚举。
 * @param[in] allow_defer_busy 为真时遇到 SERVICE_BUSY 保留待应用标记供后续周期重试。
 * @return Service_GUI_ThemeApply() 的返回状态；目标已生效且无待应用时返回 SERVICE_OK。
 */
static Service_StatusTypeDef gui_settings_apply_appearance(
    Settings_AppearanceTypeDef target,
    bool allow_defer_busy)
{
    Service_StatusTypeDef status;
    uint8_t theme_id;

    if ((uint32_t)target >= SETTINGS_APPEARANCE_COUNT)
    {
        return SERVICE_INVALID_PARAM;
    }

    if ((target == gui_settings_state.current.Appearance) &&
        !gui_settings_state.appearance_apply_pending)
    {
        return SERVICE_OK;
    }

    theme_id = settings_appearance_to_gui_theme(target);
    status = Service_GUI_ThemeApply(theme_id);
    if (status == SERVICE_OK)
    {
        const bool changed = (gui_settings_state.current.Appearance != target);

        gui_settings_state.current.Appearance = target;
        gui_settings_state.appearance_apply_pending = false;
        settings_store_publish(&gui_settings_state.current);
        gui_settings_apply_view();
        if (changed)
        {
            gui_settings_log_appearance(target);
        }
        return SERVICE_OK;
    }

    if ((status == SERVICE_BUSY) && allow_defer_busy)
    {
        gui_settings_state.appearance_apply_pending = true;
        gui_settings_state.pending_appearance = target;
        return SERVICE_BUSY;
    }

    gui_settings_state.appearance_apply_pending = false;
    return status;
}

/**
 * @brief 提交新音量：若数值有变化则当圈更新快照与视图，并刷新停稳日志窗口。
 * @param[in] next_volume 夹紧后的新音量百分比（0..100）。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 */
static void gui_settings_commit_volume(uint8_t next_volume, uint32_t now_ms)
{
    if (next_volume > SETTINGS_VOLUME_MAX)
    {
        next_volume = SETTINGS_VOLUME_MAX;
    }

    if (next_volume == gui_settings_state.current.VolumePercent)
    {
        return;
    }

    gui_settings_state.current.VolumePercent = next_volume;
    settings_store_publish(&gui_settings_state.current);
    gui_settings_apply_view();
    gui_settings_state.volume_log_dirty = true;
    gui_settings_state.volume_log_dirty_tick_ms = now_ms;
}

/**
 * @brief 停稳窗口到期后输出合并后的音量日志；净变化为 0 时不输出。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 */
static void gui_settings_flush_volume_log_if_due(uint32_t now_ms)
{
    if (!gui_settings_state.volume_log_dirty)
    {
        return;
    }

    if ((uint32_t)(now_ms - gui_settings_state.volume_log_dirty_tick_ms) < SETTINGS_LOG_SETTLE_MS)
    {
        return;
    }

    gui_settings_state.volume_log_dirty = false;
    if (gui_settings_state.current.VolumePercent != gui_settings_state.volume_last_logged)
    {
        gui_settings_state.volume_last_logged = gui_settings_state.current.VolumePercent;
        gui_settings_log_volume(gui_settings_state.volume_last_logged);
    }
}

/**
 * @brief 初始化设置应用的 GUI 分区，清零 NOLOAD 状态并把当前快照刷新到 Settings 视图。
 * @note  由 GUI Task 在 Service_GUI_Init() 成功后经应用注册表调用一次。
 */
void gui_settings_init(void)
{
    (void)memset(&gui_settings_state, 0, sizeof(gui_settings_state));
    Settings_SnapshotRead(&gui_settings_state.current);
    gui_settings_state.volume_last_logged = gui_settings_state.current.VolumePercent;
    gui_settings_state.about_touch_last = Service_GUI_IsTouchAvailable();
    gui_settings_state.about_cjk_last = Service_GUI_IsTrackFontCjkReady();
    (void)ui_cell_read_if_changed(&settings_cell_about_result,
                                  &gui_settings_state.about_result,
                                  &gui_settings_state.about_result_seen);
    gui_settings_apply_view();
    gui_settings_apply_about_view();
}

/**
 * @brief 推进设置应用 GUI 分区一步：处理外观切换、音量调节、待重试外观与防刷屏日志。
 * @param[in] input 本圈已消费的 GUI 输入；NULL 视为 NONE。
 * @note  只由 GUI Task 调用，不阻塞、不碰文件接口。
 */
void gui_settings_step(const Service_GUI_InputTypeDef *input)
{
    const Service_GUI_InputCommandTypeDef command =
        (input == NULL) ? SERVICE_GUI_INPUT_NONE : input->command;
    const uint32_t now_ms = (uint32_t)xTaskGetTickCount();

    switch (command)
    {
        case SERVICE_GUI_INPUT_SETTINGS_APPEARANCE:
            if (input->param < SETTINGS_APPEARANCE_COUNT)
            {
                (void)gui_settings_apply_appearance(
                    (Settings_AppearanceTypeDef)input->param,
                    true);
            }
            break;

        case SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN:
            gui_settings_commit_volume(
                settings_volume_step_delta(
                    gui_settings_state.current.VolumePercent,
                    -(int8_t)SETTINGS_VOLUME_STEP),
                now_ms);
            break;

        case SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP:
            gui_settings_commit_volume(
                settings_volume_step_delta(
                    gui_settings_state.current.VolumePercent,
                    (int8_t)SETTINGS_VOLUME_STEP),
                now_ms);
            break;

        case SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT:
            if (input->param < SETTINGS_VOLUME_SEGMENTS)
            {
                gui_settings_commit_volume(
                    settings_volume_from_segment((uint8_t)input->param),
                    now_ms);
            }
            break;

        default:
            break;
    }

    if (gui_settings_state.appearance_apply_pending)
    {
        (void)gui_settings_apply_appearance(gui_settings_state.pending_appearance, true);
    }

    gui_settings_sync_about();
    gui_settings_flush_volume_log_if_due(now_ms);
}

/**
 * @brief 在 Solid 与 Default 之间切换外观（供模拟器 T 键与 Settings 共享同一真值）。
 * @return Service_GUI_ThemeApply() 的返回状态；仅在 SERVICE_OK 时更新已生效快照与视图。
 * @note  只能由 GUI 执行上下文调用。
 */
Service_StatusTypeDef gui_settings_toggle_appearance(void)
{
    const Settings_AppearanceTypeDef next =
        (gui_settings_state.current.Appearance == SETTINGS_APPEARANCE_DEFAULT)
            ? SETTINGS_APPEARANCE_SOLID
            : SETTINGS_APPEARANCE_DEFAULT;

    return gui_settings_apply_appearance(next, false);
}
