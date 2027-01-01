/**
  ******************************************************************************
  * @file    gui_settings.c
  * @brief   设置应用的 GUI 分区：界面交互、持久化追平、自动锁屏、三键分发、About 同步与防刷屏日志。
  *
  * @details
  *          全部状态采用静态存储并落入 `.apps_sdram`（ARC-28，NOLOAD，在
  *          gui_settings_init() 完整清零并按快照初始化，HWD-2）。本分区只在
  *          GUI Task 中运行，不阻塞、不碰文件接口、不使用 LVGL；涵盖外观切换与
  *          Boot 期忙重试、双槽持久化开机追平与离页/锁屏冲刷、无操作自动锁屏与
  *          切屏忙挂起回锁、三键动作分发与锁屏盲操、About 卡片可见性/结果同步
  *          以及 500 ms 停稳日志合并。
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
#include "APP/apps/settings/settings_keys.h"
#include "APP/apps/settings/settings_persistence.h"
#include "APP/apps/settings/settings_snapshot.h"
#include "APP/apps/settings/settings_store.h"
#include "APP/tasks/playback/playback_contract.h"
#include "APP/ui_cell/ui_cell.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"
#include "Service/log/log_service.h"

/** @brief Settings 日志静态 tag（DIAG-1）。 */
static const char gui_settings_log_tag[] = "SETTINGS";

/** @brief 500 ms 防刷屏停稳日志合并状态（共用音量、自动锁屏与三键绑定）。 */
typedef struct
{
    uint32_t dirty_tick_ms;
    uint8_t last_logged;
    bool dirty;
} GUI_SettingsLogCoalesceTypeDef;

/** @brief GUI 分区运行时状态；放 `.apps_sdram`（NOLOAD，由 gui_settings_init 完整初始化）。 */
typedef struct
{
    Settings_SnapshotTypeDef current;
    bool appearance_apply_pending;
    bool appearance_pending_from_user;
    Settings_AppearanceTypeDef pending_appearance;
    bool lock_apply_pending;
    bool lock_pending_from_key;
    uint8_t lock_pending_key_index;
    bool session_only;
    GUI_SettingsLogCoalesceTypeDef volume_log;
    GUI_SettingsLogCoalesceTypeDef autolock_log;
    GUI_SettingsLogCoalesceTypeDef key_logs[SETTINGS_CUSTOM_KEY_COUNT];

    Settings_AboutResultTypeDef about_result;
    uint32_t about_result_seen;
    bool about_visible_sent;
    bool about_visible_dirty;
    bool about_touch_last;
    bool about_cjk_last;

    uint8_t user_edited_mask;
    uint32_t edit_seq;
    uint32_t last_edit_tick_ms;
    uint32_t flush_seq;
    uint32_t last_flushed_edit_seq;
    uint32_t seen_load_seq;
    uint32_t saved_edit_seq;
    uint32_t persist_status_seen;
    bool save_request_pending_publish;
    bool was_settings_visible;
    bool autolock_timer_active;
    uint32_t autolock_last_activity_ms;
    uint32_t last_touch_activity_count;
} GUI_SettingsStateTypeDef;

static GUI_SettingsStateTypeDef gui_settings_state
    __attribute__((section(SETTINGS_SDRAM_SECTION), aligned(4)));

/**
 * @brief 非阻塞地把当前保存需求写入 settings_cell_save_request；锁忙时保留待发布标志下圈重试。
 */
static void gui_settings_try_publish_save_request(void)
{
    Settings_SaveRequestTypeDef req;

    if (!gui_settings_state.save_request_pending_publish)
    {
        return;
    }

    req.Snapshot = gui_settings_state.current;
    if (gui_settings_state.appearance_apply_pending)
    {
        /* Boot 期间若目标外观尚在等待重试，保存需求携带预期外观而非兜底外观。 */
        req.Snapshot.Appearance = gui_settings_state.pending_appearance;
    }
    req.EditSeq = gui_settings_state.edit_seq;
    req.LastEditTickMs = gui_settings_state.last_edit_tick_ms;
    req.FlushSeq = gui_settings_state.flush_seq;
    req.AckedLoadSeq = gui_settings_state.seen_load_seq;
    req.UserEditedMask = gui_settings_state.user_edited_mask;

    if (ui_cell_try_write(&settings_cell_save_request, &req))
    {
        gui_settings_state.save_request_pending_publish = false;
    }
}

/**
 * @brief 登记一次用户主动修改，更新逐项修改掩码与停稳时间戳并通知后台作业。
 * @param[in] field_bit 被修改设置项的位掩码（SETTINGS_FIELD_*）。
 * @param[in] now_ms 当前 FreeRTOS tick（ms）。
 */
static void gui_settings_note_user_edit(uint8_t field_bit, uint32_t now_ms)
{
    gui_settings_state.user_edited_mask |= field_bit;
    gui_settings_state.edit_seq++;
    gui_settings_state.last_edit_tick_ms = now_ms;
    gui_settings_state.save_request_pending_publish = true;
    gui_settings_try_publish_save_request();
}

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
 * @param[in] visible 当前是否处于主界面前台停稳的 Settings 页。
 * @note  完全无阻塞（ui_cell_try_write / ui_cell_read_if_changed），不调用任何文件或阻塞硬件接口。
 */
static void gui_settings_sync_about(bool visible)
{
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
 * @brief 标记一项停稳日志状态为脏并刷新停稳计时起点。
 * @param[in,out] state 停稳日志合并状态。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 */
static void gui_settings_log_mark_dirty(GUI_SettingsLogCoalesceTypeDef *state, uint32_t now_ms)
{
    state->dirty = true;
    state->dirty_tick_ms = now_ms;
}

/**
 * @brief 判定一项停稳日志是否已满 500 ms 且净值相对上次已记日志发生变化。
 * @param[in,out] state 停稳日志合并状态；到期自动清脏，净变化非 0 时更新 last_logged。
 * @param[in] current_value 当前生效值（百分比或枚举值）。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 * @retval true 已满停稳窗口且净值变化，应输出单条汇总日志。
 * @retval false 未脏、未满停稳窗口，或到期但净变化为 0。
 */
static bool gui_settings_log_take_due(
    GUI_SettingsLogCoalesceTypeDef *state,
    uint8_t current_value,
    uint32_t now_ms)
{
    if (!state->dirty)
    {
        return false;
    }

    if ((uint32_t)(now_ms - state->dirty_tick_ms) < SETTINGS_LOG_SETTLE_MS)
    {
        return false;
    }

    state->dirty = false;
    if (current_value == state->last_logged)
    {
        return false;
    }

    state->last_logged = current_value;
    return true;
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
 * @brief 尝试向 GUI Service 应用目标外观，成功时同步快照、视图并按需记日志与通知落盘。
 * @param[in] target 目标外观枚举。
 * @param[in] allow_defer_busy 为真时遇到 SERVICE_BUSY 保留待应用标记供后续周期重试。
 * @param[in] from_user true 表示由用户操作触发（需记日志并标记写盘），false 表示开机异步追平。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 * @return Service_GUI_ThemeApply() 的返回状态；目标已生效且无待应用时返回 SERVICE_OK。
 */
static Service_StatusTypeDef gui_settings_apply_appearance(
    Settings_AppearanceTypeDef target,
    bool allow_defer_busy,
    bool from_user,
    uint32_t now_ms)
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
        gui_settings_state.appearance_pending_from_user = false;
        settings_store_publish(&gui_settings_state.current);
        gui_settings_apply_view();
        if (from_user && changed)
        {
            gui_settings_log_appearance(target);
            gui_settings_note_user_edit(SETTINGS_FIELD_APPEARANCE, now_ms);
        }
        return SERVICE_OK;
    }

    if (status == SERVICE_BUSY)
    {
        if (allow_defer_busy)
        {
            gui_settings_state.appearance_apply_pending = true;
            gui_settings_state.appearance_pending_from_user = from_user;
            gui_settings_state.pending_appearance = target;
            if (from_user)
            {
                /* 保留用户早改意图，防止晚挂载的盘上旧外观覆盖本次未落地的切换。 */
                gui_settings_state.user_edited_mask |= SETTINGS_FIELD_APPEARANCE;
            }
        }
        /* 非延迟调用遇 SERVICE_BUSY 时只返回忙状态，不误清已挂起的开机追平外观。 */
        return SERVICE_BUSY;
    }

    gui_settings_state.appearance_apply_pending = false;
    gui_settings_state.appearance_pending_from_user = false;
    return status;
}

/**
 * @brief 提交新音量：若数值有变化则当圈更新快照与视图，刷新停稳日志窗口并通知后台落盘。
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
    gui_settings_log_mark_dirty(&gui_settings_state.volume_log, now_ms);
    gui_settings_note_user_edit(SETTINGS_FIELD_VOLUME, now_ms);
}

/**
 * @brief 返回自动锁屏档位的日志显示全称。
 * @param[in] autolock 自动锁屏档位枚举。
 * @return 静态英文档位名称。
 */
static const char *gui_settings_autolock_name(Settings_AutoLockTypeDef autolock)
{
    static const char *const names[SETTINGS_AUTOLOCK_COUNT] = {
        "Off",
        "1 min",
        "3 min",
        "5 min"
    };

    return ((uint32_t)autolock < SETTINGS_AUTOLOCK_COUNT) ? names[autolock] : "Off";
}

/**
 * @brief 输出一次自动锁屏档位停稳日志。
 * @param[in] autolock 当前自动锁屏档位枚举。
 */
static void gui_settings_log_autolock(Settings_AutoLockTypeDef autolock)
{
    char text[SETTINGS_LOG_LINE_BYTES];

    (void)snprintf(text, sizeof(text), "Auto-Lock -> %s", gui_settings_autolock_name(autolock));
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, gui_settings_log_tag, text);
}

/**
 * @brief 提交新自动锁屏档位：若有变化则更新快照与视图，刷新停稳日志窗口并通知后台落盘。
 * @param[in] next_autolock 目标自动锁屏档位枚举。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 */
static void gui_settings_commit_autolock(Settings_AutoLockTypeDef next_autolock, uint32_t now_ms)
{
    if (((uint32_t)next_autolock >= SETTINGS_AUTOLOCK_COUNT) ||
        (next_autolock == gui_settings_state.current.AutoLock))
    {
        return;
    }

    gui_settings_state.current.AutoLock = next_autolock;
    settings_store_publish(&gui_settings_state.current);
    gui_settings_apply_view();
    gui_settings_log_mark_dirty(&gui_settings_state.autolock_log, now_ms);
    gui_settings_note_user_edit(SETTINGS_FIELD_AUTOLOCK, now_ms);
}

/**
 * @brief 返回自定义按键动作的日志显示名称。
 * @param[in] action 按键动作枚举。
 * @return 静态英文动作名称。
 */
static const char *gui_settings_key_action_name(Settings_KeyActionTypeDef action)
{
    static const char *const names[SETTINGS_KEY_ACTION_COUNT] = {
        "Lock Screen",
        "Play / Pause",
        "Next Track",
        "Previous Track",
        "Volume +",
        "Volume -",
        "None"
    };

    return ((uint32_t)action < SETTINGS_KEY_ACTION_COUNT)
               ? names[action]
               : names[SETTINGS_KEY_ACTION_NONE];
}

/**
 * @brief 返回指定键槽下标对应的逐项用户修改位掩码。
 * @param[in] key_index 键槽下标（0..2）。
 * @return SETTINGS_FIELD_KEY1..3；越界返回 0。
 */
static uint8_t gui_settings_key_field_bit(uint8_t key_index)
{
    static const uint8_t bits[SETTINGS_CUSTOM_KEY_COUNT] = {
        SETTINGS_FIELD_KEY1,
        SETTINGS_FIELD_KEY2,
        SETTINGS_FIELD_KEY3
    };

    return (key_index < SETTINGS_CUSTOM_KEY_COUNT) ? bits[key_index] : 0U;
}

/**
 * @brief 输出一次自定义按键绑定变更停稳日志。
 * @param[in] key_index 键槽下标（0..2）。
 * @param[in] action 当前绑定的动作枚举。
 */
static void gui_settings_log_key_binding(uint8_t key_index, Settings_KeyActionTypeDef action)
{
    char text[SETTINGS_LOG_LINE_BYTES];

    (void)snprintf(text,
                   sizeof(text),
                   "Key %u bind -> %s",
                   (unsigned)key_index + 1U,
                   gui_settings_key_action_name(action));
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, gui_settings_log_tag, text);
}

/**
 * @brief 步进切换指定键槽的绑定动作：当圈更新快照与视图，刷新停稳日志窗口并通知后台落盘。
 * @param[in] key_index 键槽下标（0..2）。
 * @param[in] forward true 向后循环，false 向前循环。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 */
static void gui_settings_cycle_key_binding(uint8_t key_index, bool forward, uint32_t now_ms)
{
    Settings_KeyActionTypeDef next_action;

    if (key_index >= SETTINGS_CUSTOM_KEY_COUNT)
    {
        return;
    }

    next_action = settings_key_action_step(gui_settings_state.current.KeyBindings[key_index], forward);
    gui_settings_state.current.KeyBindings[key_index] = next_action;
    settings_store_publish(&gui_settings_state.current);
    gui_settings_apply_view();
    gui_settings_log_mark_dirty(&gui_settings_state.key_logs[key_index], now_ms);
    gui_settings_note_user_edit(gui_settings_key_field_bit(key_index), now_ms);
}

/**
 * @brief 输出一次自定义按键触发日志（含键号、动作名与锁屏标志；队列满降级时记 WARN）。
 * @param[in] key_index 键槽下标（0..2）。
 * @param[in] action 执行的绑定动作枚举。
 * @param[in] locked true 表示触发时处于 Lock 锁屏态。
 * @param[in] dropped true 表示播放命令队列满被丢弃。
 */
static void gui_settings_log_key_press(
    uint8_t key_index,
    Settings_KeyActionTypeDef action,
    bool locked,
    bool dropped)
{
    char text[SETTINGS_LOG_LINE_BYTES];

    (void)snprintf(text,
                   sizeof(text),
                   "Key %u -> %s%s (locked=%u)",
                   (unsigned)key_index + 1U,
                   gui_settings_key_action_name(action),
                   dropped ? " dropped" : "",
                   locked ? 1U : 0U);
    (void)Service_Log_Post(
        dropped ? SERVICE_LOG_LEVEL_WARN : SERVICE_LOG_LEVEL_INFO,
        gui_settings_log_tag,
        text);
}

/**
 * @brief 通过播放任务公开控制合同投递不带序号（Seq = 0）的播放盲操命令。
 * @param[in] kind 播放命令种类（TOGGLE / NEXT / PREV）。
 * @return playback_command_send() 的返回状态。
 */
static Playback_StatusTypeDef gui_settings_send_playback_command(Playback_CommandKindTypeDef kind)
{
    Playback_CommandTypeDef cmd;

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Kind = kind;
    cmd.Seq = 0U;
    return playback_command_send(&cmd);
}

/**
 * @brief 若当前存在尚未落盘同步且未发起过冲刷的用户修改，递增冲刷序号并立即唤醒后台。
 */
static void gui_settings_request_flush_if_dirty(void)
{
    if ((gui_settings_state.edit_seq != gui_settings_state.saved_edit_seq) &&
        (gui_settings_state.edit_seq != gui_settings_state.last_flushed_edit_seq))
    {
        gui_settings_state.last_flushed_edit_seq = gui_settings_state.edit_seq;
        gui_settings_state.flush_seq++;
        gui_settings_state.save_request_pending_publish = true;
        gui_settings_try_publish_save_request();
    }
}

/**
 * @brief 输出一次自动锁屏触发日志。
 * @param[in] autolock 触发本次自动锁屏的档位枚举。
 */
static void gui_settings_log_autolock_triggered(Settings_AutoLockTypeDef autolock)
{
    char text[SETTINGS_LOG_LINE_BYTES];

    (void)snprintf(text,
                   sizeof(text),
                   "Auto-lock -> Lock (%s)",
                   gui_settings_autolock_name(autolock));
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, gui_settings_log_tag, text);
}

/**
 * @brief 向 GUI Service 发起回锁屏请求；遇切屏动画在途（SERVICE_BUSY）时挂起并在后续周期自动重试。
 * @param[in] from_key true 表示由自定义锁屏按键发起，false 表示由无操作自动锁屏发起。
 * @param[in] key_index from_key 为真时的键槽下标（0..2）。
 */
static void gui_settings_request_lock(bool from_key, uint8_t key_index)
{
    Service_StatusTypeDef status;

    gui_settings_request_flush_if_dirty();
    status = Service_GUI_LockScreen();
    if (status == SERVICE_OK)
    {
        gui_settings_state.lock_apply_pending = false;
        gui_settings_state.lock_pending_from_key = false;
        gui_settings_state.autolock_timer_active = false;
        if (from_key)
        {
            gui_settings_log_key_press(key_index, SETTINGS_KEY_ACTION_LOCK_SCREEN, false, false);
        }
        else
        {
            gui_settings_log_autolock_triggered(gui_settings_state.current.AutoLock);
        }
        return;
    }

    if (status == SERVICE_BUSY)
    {
        gui_settings_state.lock_apply_pending = true;
        gui_settings_state.lock_pending_from_key = from_key;
        gui_settings_state.lock_pending_key_index = key_index;
        return;
    }

    gui_settings_state.lock_apply_pending = false;
    gui_settings_state.lock_pending_from_key = false;
}

/**
 * @brief 按当前屏幕阶段与生效绑定执行单次自定义按键按下事件（仅在 GUI Task 调用）。
 * @param[in] key_id 自定义按键编号（SETTINGS_KEY_1..3）。
 * @param[in] screen_state 当前屏幕阶段（非 BOOT）。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 */
static void gui_settings_dispatch_key(
    Settings_KeyIdTypeDef key_id,
    Service_GUI_ScreenStateTypeDef screen_state,
    uint32_t now_ms)
{
    const uint8_t key_index = (uint8_t)key_id;
    const bool locked = (screen_state == SERVICE_GUI_SCREEN_LOCK);
    const Settings_KeyActionTypeDef action = gui_settings_state.current.KeyBindings[key_index];
    Playback_StatusTypeDef pb_status;

    switch (action)
    {
        case SETTINGS_KEY_ACTION_LOCK_SCREEN:
            if (locked)
            {
                /* 已处于 Lock 屏再次按锁屏键保持锁屏，绝不误解锁。 */
                gui_settings_log_key_press(key_index, action, true, false);
            }
            else
            {
                gui_settings_request_lock(true, key_index);
            }
            break;

        case SETTINGS_KEY_ACTION_PLAY_PAUSE:
            pb_status = gui_settings_send_playback_command(PLAYBACK_COMMAND_TOGGLE);
            gui_settings_log_key_press(key_index, action, locked, (pb_status != PLAYBACK_OK));
            break;

        case SETTINGS_KEY_ACTION_NEXT_TRACK:
            pb_status = gui_settings_send_playback_command(PLAYBACK_COMMAND_NEXT);
            gui_settings_log_key_press(key_index, action, locked, (pb_status != PLAYBACK_OK));
            break;

        case SETTINGS_KEY_ACTION_PREV_TRACK:
            pb_status = gui_settings_send_playback_command(PLAYBACK_COMMAND_PREV);
            gui_settings_log_key_press(key_index, action, locked, (pb_status != PLAYBACK_OK));
            break;

        case SETTINGS_KEY_ACTION_VOLUME_UP:
            gui_settings_commit_volume(
                settings_volume_step_delta(
                    gui_settings_state.current.VolumePercent,
                    (int8_t)SETTINGS_VOLUME_STEP),
                now_ms);
            gui_settings_log_key_press(key_index, action, locked, false);
            break;

        case SETTINGS_KEY_ACTION_VOLUME_DOWN:
            gui_settings_commit_volume(
                settings_volume_step_delta(
                    gui_settings_state.current.VolumePercent,
                    -(int8_t)SETTINGS_VOLUME_STEP),
                now_ms);
            gui_settings_log_key_press(key_index, action, locked, false);
            break;

        case SETTINGS_KEY_ACTION_NONE:
        default:
            gui_settings_log_key_press(key_index, SETTINGS_KEY_ACTION_NONE, locked, false);
            break;
    }
}

/**
 * @brief 停稳窗口到期后统一冲刷合并后的音量、自动锁屏与三键绑定变更日志；净变化为 0 时不输出。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 */
static void gui_settings_flush_coalesced_logs(uint32_t now_ms)
{
    uint32_t i;

    if (gui_settings_log_take_due(&gui_settings_state.volume_log,
                                  gui_settings_state.current.VolumePercent,
                                  now_ms))
    {
        gui_settings_log_volume(gui_settings_state.volume_log.last_logged);
    }

    if (gui_settings_log_take_due(&gui_settings_state.autolock_log,
                                  (uint8_t)gui_settings_state.current.AutoLock,
                                  now_ms))
    {
        gui_settings_log_autolock((Settings_AutoLockTypeDef)gui_settings_state.autolock_log.last_logged);
    }

    for (i = 0U; i < SETTINGS_CUSTOM_KEY_COUNT; i++)
    {
        if (gui_settings_log_take_due(&gui_settings_state.key_logs[i],
                                      (uint8_t)gui_settings_state.current.KeyBindings[i],
                                      now_ms))
        {
            gui_settings_log_key_binding(
                (uint8_t)i,
                (Settings_KeyActionTypeDef)gui_settings_state.key_logs[i].last_logged);
        }
    }
}

/**
 * @brief 非阻塞消费后台持久化状态格：同步 Session only 标志、已存序号与开机异步追平记录。
 * @param[in] now_ms 当前系统毫秒时钟（1 kHz FreeRTOS tick）。
 * @param[out] appearance_attempted 若本步已调用过一次外观应用则置为 true，避免同圈重复调用。
 */
static void gui_settings_poll_persist_status(uint32_t now_ms, bool *appearance_attempted)
{
    Settings_PersistStatusTypeDef status;
    bool view_dirty = false;

    if (!ui_cell_read_if_changed(&settings_cell_persist_status,
                                 &status,
                                 &gui_settings_state.persist_status_seen))
    {
        return;
    }

    gui_settings_state.saved_edit_seq = status.SavedEditSeq;

    if (status.SessionOnly != gui_settings_state.session_only)
    {
        gui_settings_state.session_only = status.SessionOnly;
        view_dirty = true;
    }

    if (status.LoadSeq != gui_settings_state.seen_load_seq)
    {
        gui_settings_state.seen_load_seq = status.LoadSeq;

        if (status.HasLoadedRecord)
        {
            const Settings_AppearanceTypeDef prev_appearance = gui_settings_state.current.Appearance;
            const bool appearance_untouched =
                ((gui_settings_state.user_edited_mask & SETTINGS_FIELD_APPEARANCE) == 0U);

            /* 先按逐项修改掩码回填未改动项，但外观须经 ThemeApply 成功后再写入 current。 */
            settings_persistence_merge_loaded(&gui_settings_state.current,
                                              &status.LoadedSnapshot,
                                              gui_settings_state.user_edited_mask);
            gui_settings_state.current.Appearance = prev_appearance;

            if ((gui_settings_state.user_edited_mask & SETTINGS_FIELD_VOLUME) == 0U)
            {
                gui_settings_state.volume_log.last_logged = gui_settings_state.current.VolumePercent;
            }
            if ((gui_settings_state.user_edited_mask & SETTINGS_FIELD_AUTOLOCK) == 0U)
            {
                gui_settings_state.autolock_log.last_logged = (uint8_t)gui_settings_state.current.AutoLock;
            }
            {
                uint32_t i;

                for (i = 0U; i < SETTINGS_CUSTOM_KEY_COUNT; i++)
                {
                    if ((gui_settings_state.user_edited_mask & gui_settings_key_field_bit((uint8_t)i)) == 0U)
                    {
                        gui_settings_state.key_logs[i].last_logged = (uint8_t)gui_settings_state.current.KeyBindings[i];
                    }
                }
            }

            settings_store_publish(&gui_settings_state.current);
            view_dirty = true;

            if (appearance_untouched)
            {
                const Service_StatusTypeDef apply_status =
                    gui_settings_apply_appearance(status.LoadedSnapshot.Appearance,
                                                  true,
                                                  false,
                                                  now_ms);

                *appearance_attempted = true;
                if ((apply_status == SERVICE_OK) &&
                    (status.LoadedSnapshot.Appearance != prev_appearance))
                {
                    /* ThemeApply 成功时内部已刷新一次视图，无需重复刷新。 */
                    view_dirty = false;
                }
            }
        }

        if (gui_settings_state.edit_seq != 0U)
        {
            gui_settings_state.save_request_pending_publish = true;
        }
    }

    if (view_dirty)
    {
        gui_settings_apply_view();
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
    gui_settings_state.volume_log.last_logged = gui_settings_state.current.VolumePercent;
    gui_settings_state.autolock_log.last_logged = (uint8_t)gui_settings_state.current.AutoLock;
    {
        uint32_t i;

        for (i = 0U; i < SETTINGS_CUSTOM_KEY_COUNT; i++)
        {
            gui_settings_state.key_logs[i].last_logged = (uint8_t)gui_settings_state.current.KeyBindings[i];
        }
    }
    gui_settings_state.about_touch_last = Service_GUI_IsTouchAvailable();
    gui_settings_state.about_cjk_last = Service_GUI_IsTrackFontCjkReady();
    (void)ui_cell_read_if_changed(&settings_cell_about_result,
                                  &gui_settings_state.about_result,
                                  &gui_settings_state.about_result_seen);
    gui_settings_state.was_settings_visible = Service_GUI_IsSettingsVisible();
    gui_settings_state.last_touch_activity_count = Service_GUI_TouchActivityCount();
    gui_settings_apply_view();
    gui_settings_apply_about_view();
}

/**
 * @brief 推进设置应用 GUI 分区一步：消费后台恢复状态、处理界面点按、重试待应用外观与防刷屏日志。
 * @param[in] input 本圈已消费的 GUI 输入；NULL 视为 NONE。
 * @note  只由 GUI Task 调用，不阻塞、不碰文件接口。
 */
void gui_settings_step(const Service_GUI_InputTypeDef *input)
{
    const Service_GUI_InputCommandTypeDef command =
        (input == NULL) ? SERVICE_GUI_INPUT_NONE : input->command;
    const uint32_t now_ms = (uint32_t)xTaskGetTickCount();
    const uint32_t touch_count = Service_GUI_TouchActivityCount();
    const bool had_touch_activity = (touch_count != gui_settings_state.last_touch_activity_count);
    bool had_user_activity = had_touch_activity || (command != SERVICE_GUI_INPUT_NONE);
    bool appearance_attempted = false;

    gui_settings_state.last_touch_activity_count = touch_count;
    gui_settings_poll_persist_status(now_ms, &appearance_attempted);

    switch (command)
    {
        case SERVICE_GUI_INPUT_SETTINGS_APPEARANCE:
            if (input->param < SETTINGS_APPEARANCE_COUNT)
            {
                (void)gui_settings_apply_appearance(
                    (Settings_AppearanceTypeDef)input->param,
                    true,
                    true,
                    now_ms);
                appearance_attempted = true;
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

        case SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK:
            if (input->param < SETTINGS_AUTOLOCK_COUNT)
            {
                gui_settings_commit_autolock(
                    (Settings_AutoLockTypeDef)input->param,
                    now_ms);
            }
            break;

        case SERVICE_GUI_INPUT_SETTINGS_KEY_PREV:
            if (input->param < SETTINGS_CUSTOM_KEY_COUNT)
            {
                gui_settings_cycle_key_binding((uint8_t)input->param, false, now_ms);
            }
            break;

        case SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT:
            if (input->param < SETTINGS_CUSTOM_KEY_COUNT)
            {
                gui_settings_cycle_key_binding((uint8_t)input->param, true, now_ms);
            }
            break;

        default:
            break;
    }

    if (!appearance_attempted && gui_settings_state.appearance_apply_pending)
    {
        (void)gui_settings_apply_appearance(gui_settings_state.pending_appearance,
                                            true,
                                            gui_settings_state.appearance_pending_from_user,
                                            now_ms);
    }

    if (gui_settings_state.lock_apply_pending)
    {
        if (had_user_activity && !gui_settings_state.lock_pending_from_key)
        {
            /* 自动锁屏挂起期间用户重新交互，取消挂起并交给下方重新计倒计时。 */
            gui_settings_state.lock_apply_pending = false;
        }
        else
        {
            gui_settings_request_lock(gui_settings_state.lock_pending_from_key,
                                      gui_settings_state.lock_pending_key_index);
        }
    }

    {
        Settings_KeyIdTypeDef key_id;

        while (settings_keys_pop(&key_id))
        {
            const Service_GUI_ScreenStateTypeDef key_screen = Service_GUI_GetScreenState();

            if (key_screen == SERVICE_GUI_SCREEN_BOOT)
            {
                /* 启动视觉序列（Boot / BootReveal）结束前直接忽略并丢弃按键，不延迟补发。 */
                continue;
            }

            had_user_activity = true;
            gui_settings_dispatch_key(key_id, key_screen, now_ms);
        }
    }

    {
        const Service_GUI_ScreenStateTypeDef screen_state = Service_GUI_GetScreenState();
        const uint32_t timeout_ms = settings_autolock_timeout_ms(gui_settings_state.current.AutoLock);

        if ((screen_state != SERVICE_GUI_SCREEN_MAIN) ||
            (timeout_ms == 0U) ||
            gui_settings_state.lock_apply_pending)
        {
            gui_settings_state.autolock_timer_active = false;
        }
        else if (!gui_settings_state.autolock_timer_active || had_user_activity)
        {
            gui_settings_state.autolock_timer_active = true;
            gui_settings_state.autolock_last_activity_ms = now_ms;
        }
        else if ((uint32_t)(now_ms - gui_settings_state.autolock_last_activity_ms) >= timeout_ms)
        {
            gui_settings_request_lock(false, 0U);
        }
    }

    {
        const bool settings_visible = Service_GUI_IsSettingsVisible();

        if (gui_settings_state.was_settings_visible && !settings_visible)
        {
            /* 离开 Settings 页或切回锁屏且仍有未落盘修改时，立即唤醒后台跳过停稳等待。 */
            gui_settings_request_flush_if_dirty();
        }
        gui_settings_state.was_settings_visible = settings_visible;

        gui_settings_try_publish_save_request();
        gui_settings_sync_about(settings_visible);
    }

    gui_settings_flush_coalesced_logs(now_ms);
}

/**
 * @brief 在 Solid 与 Default 之间切换外观（供模拟器 T 键与 Settings 共享同一真值）。
 * @return Service_GUI_ThemeApply() 的返回状态；仅在 SERVICE_OK 时更新已生效快照与视图。
 * @note  只能由 GUI 执行上下文调用。
 */
Service_StatusTypeDef gui_settings_toggle_appearance(void)
{
    const uint32_t now_ms = (uint32_t)xTaskGetTickCount();
    const Settings_AppearanceTypeDef next =
        (gui_settings_state.current.Appearance == SETTINGS_APPEARANCE_DEFAULT)
            ? SETTINGS_APPEARANCE_SOLID
            : SETTINGS_APPEARANCE_DEFAULT;

    return gui_settings_apply_appearance(next, false, true, now_ms);
}
