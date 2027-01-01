/**
  ******************************************************************************
  * @file    test_settings_app.c
  * @brief   Settings 应用主机行为测试：只读快照默认值、外观即时切换、音量调节与防刷屏日志。
  ******************************************************************************
  */

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "APP/apps/settings/gui/gui_settings.h"
#include "APP/apps/settings/settings_app.h"
#include "APP/apps/settings/settings_background.h"
#include "APP/apps/settings/settings_foreground.h"
#include "APP/apps/settings/settings_snapshot.h"
#include "APP/tasks/background/background_task.h"
#include "APP/tasks/background/background_task_config.h"
#include "APP/tasks/foreground/foreground_task.h"
#include "APP/tasks/foreground/foreground_task_config.h"
#include "APP/tasks/playback/playback_contract.h"
#include "APP/tasks/volume/volume_event.h"
#include "Platform/temp/platform_temp.h"
#include "Service/filesystem/filesystem_file.h"
#include "Service/gui/gui_service.h"
#include "Service/log/log_service.h"
#include "freertos_stub.h"
#include "lock_env_stub.h"

/**
 * @brief volume_status 最小替身：本套件不测机内盘读写，固定报告未挂载。
 * @param[in] volume 卷编号。
 * @return 未挂载、序号 0。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    const Volume_StatusTypeDef unmounted = {false, 0U};

    (void)volume;
    return unmounted;
}

/**
 * @brief background_task_wake 最小替身。
 */
void background_task_wake(void)
{
}

/**
 * @brief Service_Filesystem_OpenFile 最小替身：无盘环境返回 SERVICE_NOT_READY。
 * @param[in] volume 卷编号。
 * @param[in] path 相对路径。
 * @param[in] mode 打开方式。
 * @param[out] file 文件句柄。
 * @return SERVICE_NOT_READY。
 */
Service_StatusTypeDef Service_Filesystem_OpenFile(
    Service_Filesystem_VolumeTypeDef volume,
    const char *path,
    Service_Filesystem_FileModeTypeDef mode,
    Service_Filesystem_FileHandleTypeDef *file)
{
    (void)volume;
    (void)path;
    (void)mode;
    (void)file;
    return SERVICE_NOT_READY;
}

/**
 * @brief Service_Filesystem_ReadFile 最小替身。
 * @param[in] file 文件句柄。
 * @param[out] buffer 缓冲。
 * @param[in] requested 请求字节数。
 * @param[out] transferred 实读字节数。
 * @return SERVICE_INVALID_HANDLE。
 */
Service_StatusTypeDef Service_Filesystem_ReadFile(
    Service_Filesystem_FileHandleTypeDef file,
    void *buffer,
    uint32_t requested,
    uint32_t *transferred)
{
    (void)file;
    (void)buffer;
    (void)requested;
    if (transferred != NULL)
    {
        *transferred = 0U;
    }
    return SERVICE_INVALID_HANDLE;
}

/**
 * @brief Service_Filesystem_WriteFile 最小替身。
 * @param[in] file 文件句柄。
 * @param[in] buffer 缓冲。
 * @param[in] requested 请求字节数。
 * @param[out] transferred 实写字节数。
 * @return SERVICE_INVALID_HANDLE。
 */
Service_StatusTypeDef Service_Filesystem_WriteFile(
    Service_Filesystem_FileHandleTypeDef file,
    const void *buffer,
    uint32_t requested,
    uint32_t *transferred)
{
    (void)file;
    (void)buffer;
    (void)requested;
    if (transferred != NULL)
    {
        *transferred = 0U;
    }
    return SERVICE_INVALID_HANDLE;
}

/**
 * @brief Service_Filesystem_SeekFile 最小替身。
 * @param[in] file 文件句柄。
 * @param[in] offset 目标偏移。
 * @return SERVICE_INVALID_HANDLE。
 */
Service_StatusTypeDef Service_Filesystem_SeekFile(
    Service_Filesystem_FileHandleTypeDef file,
    uint64_t offset)
{
    (void)file;
    (void)offset;
    return SERVICE_INVALID_HANDLE;
}

/**
 * @brief Service_Filesystem_SyncFile 最小替身。
 * @param[in] file 文件句柄。
 * @return SERVICE_INVALID_HANDLE。
 */
Service_StatusTypeDef Service_Filesystem_SyncFile(Service_Filesystem_FileHandleTypeDef file)
{
    (void)file;
    return SERVICE_INVALID_HANDLE;
}

/**
 * @brief Service_Filesystem_CloseFile 最小替身。
 * @param[in] file 文件句柄。
 * @return SERVICE_INVALID_HANDLE。
 */
Service_StatusTypeDef Service_Filesystem_CloseFile(Service_Filesystem_FileHandleTypeDef file)
{
    (void)file;
    return SERVICE_INVALID_HANDLE;
}

/** @brief 假 GUI Service 状态：记录 ThemeApply 与 SettingsApply 的可见调用。 */
typedef struct
{
    uint32_t theme_apply_calls;
    uint8_t last_theme_id;
    Service_StatusTypeDef next_theme_status;
    uint32_t settings_apply_calls;
    Service_GUI_SettingsStateTypeDef last_settings_state;
} FakeGuiServiceTypeDef;

static FakeGuiServiceTypeDef fake_gui;

/**
 * @brief 复位测试替身、FreeRTOS 桩与日志桩，并执行一次完整的 boot_init + gui_init。
 */
static void reset_test_env(void)
{
    freertos_stub_reset();
    lock_env_log_reset();
    (void)memset(&fake_gui, 0, sizeof(fake_gui));
    fake_gui.last_theme_id = 0xFFU;
    fake_gui.next_theme_status = SERVICE_OK;

    settings_boot_init();
    gui_settings_init();
}

/**
 * @brief Service_GUI_ThemeApply 的测试替身：记录映射后的主题号并返回脚本化状态码。
 * @param[in] id Service GUI 主题号（0 = Default，1 = Solid）。
 * @return 当前测试设定的返回状态。
 */
Service_StatusTypeDef Service_GUI_ThemeApply(uint8_t id)
{
    fake_gui.theme_apply_calls++;
    fake_gui.last_theme_id = id;
    return fake_gui.next_theme_status;
}

/**
 * @brief Service_GUI_SettingsApply 的测试替身：记录最近一次刷新到视图的纯显示参数。
 * @param[in] state 视图显示参数。
 * @retval SERVICE_OK 已记录。
 * @retval SERVICE_INVALID_PARAM state 为空。
 */
Service_StatusTypeDef Service_GUI_SettingsApply(const Service_GUI_SettingsStateTypeDef *state)
{
    if (state == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }

    fake_gui.settings_apply_calls++;
    fake_gui.last_settings_state = *state;
    return SERVICE_OK;
}

/**
 * @brief About 显示刷新最小桩（详细 About 验证位于 test_settings_about.c）。
 * @param[in] about About 显示参数。
 * @return SERVICE_OK。
 */
Service_StatusTypeDef Service_GUI_SettingsAboutApply(const Service_GUI_SettingsAboutTypeDef *about)
{
    (void)about;
    return SERVICE_OK;
}

/**
 * @brief Settings 可见性最小桩（默认不可见）。
 * @return false。
 */
bool Service_GUI_IsSettingsVisible(void)
{
    return false;
}

/**
 * @brief 触摸可用性最小桩。
 * @return true。
 */
bool Service_GUI_IsTouchAvailable(void)
{
    return true;
}

/**
 * @brief 12 px 中文字库就绪最小桩。
 * @return true。
 */
bool Service_GUI_IsTrackFontCjkReady(void)
{
    return true;
}

/**
 * @brief Service_GUI_GetScreenState 最小替身：本套件默认处于 Main 主界面。
 * @return SERVICE_GUI_SCREEN_MAIN。
 */
Service_GUI_ScreenStateTypeDef Service_GUI_GetScreenState(void)
{
    return SERVICE_GUI_SCREEN_MAIN;
}

/**
 * @brief Service_GUI_TouchActivityCount 最小替身。
 * @return 0。
 */
uint32_t Service_GUI_TouchActivityCount(void)
{
    return 0U;
}

/**
 * @brief Service_GUI_LockScreen 最小替身。
 * @return SERVICE_OK。
 */
Service_StatusTypeDef Service_GUI_LockScreen(void)
{
    return SERVICE_OK;
}

/**
 * @brief playback_command_send 最小替身：本套件不测按键盲操播放分发。
 * @param[in] command 播放命令。
 * @return PLAYBACK_OK。
 */
Playback_StatusTypeDef playback_command_send(const Playback_CommandTypeDef *command)
{
    (void)command;
    return PLAYBACK_OK;
}

/**
 * @brief 前台任务叫醒最小桩。
 */
void foreground_task_wake(void)
{
}

/**
 * @brief 卷容量快照最小桩。
 * @param[in] volume 卷编号。
 * @param[out] capacity_bytes 输出 0。
 * @return true。
 */
bool volume_event_capacity(Volume_IdTypeDef volume, uint64_t *capacity_bytes)
{
    (void)volume;
    if (capacity_bytes != NULL)
    {
        *capacity_bytes = 0ULL;
    }
    return true;
}

/**
 * @brief 结温读取最小桩。
 * @param[out] temperature_mC 未使用。
 * @return PLATFORM_TEMP_ERROR。
 */
Platform_StatusTypeDef Platform_Temp_Read(int32_t *temperature_mC)
{
    (void)temperature_mC;
    return PLATFORM_TEMP_ERROR;
}

/**
 * @brief 构造一次 GUI 输入并推进 gui_settings_step。
 * @param[in] command 输入命令。
 * @param[in] param 命令参数。
 */
static void step_input(Service_GUI_InputCommandTypeDef command, uint16_t param)
{
    Service_GUI_InputTypeDef input;

    input.command = command;
    input.param = param;
    gui_settings_step(&input);
}

/**
 * @brief 验证 boot_init 后只读快照返回出厂默认设置，且空指针调用安全无崩溃，gui_init 同步初始视图。
 */
static void test_boot_defaults_and_null_snapshot_read(void)
{
    Settings_SnapshotTypeDef snap;

    reset_test_env();

    Settings_SnapshotRead(NULL);

    (void)memset(&snap, 0xA5, sizeof(snap));
    Settings_SnapshotRead(&snap);

    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == SETTINGS_VOLUME_DEFAULT);
    assert(snap.VolumePercent == 60U);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_OFF);
    assert(snap.KeyBindings[0] == SETTINGS_KEY_ACTION_LOCK_SCREEN);
    assert(snap.KeyBindings[1] == SETTINGS_KEY_ACTION_PLAY_PAUSE);
    assert(snap.KeyBindings[2] == SETTINGS_KEY_ACTION_NEXT_TRACK);

    assert(fake_gui.settings_apply_calls == 1U);
    assert(fake_gui.last_settings_state.appearance_default == false);
    assert(fake_gui.last_settings_state.volume_percent == 60U);
    assert(fake_gui.last_settings_state.autolock_index == 0U);
    assert(fake_gui.last_settings_state.key_actions[0] == (uint8_t)SETTINGS_KEY_ACTION_LOCK_SCREEN);
    assert(fake_gui.last_settings_state.key_actions[1] == (uint8_t)SETTINGS_KEY_ACTION_PLAY_PAUSE);
    assert(fake_gui.last_settings_state.key_actions[2] == (uint8_t)SETTINGS_KEY_ACTION_NEXT_TRACK);
    assert(fake_gui.last_settings_state.session_only == false);
}

/**
 * @brief 验证点按 Appearance 胶囊时显式映射相反的 GUI 主题枚举、即时同步快照与视图、重复点按静默无刷屏。
 */
static void test_appearance_click_maps_theme_and_syncs_snapshot(void)
{
    Settings_SnapshotTypeDef snap;

    reset_test_env();

    /* 初始为 Solid，重复点按 Solid 不应调用 ThemeApply，也不投日志。 */
    step_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_SOLID);
    assert(fake_gui.theme_apply_calls == 0U);
    assert(lock_env_log_count() == 0U);

    /* 点按 Default（枚举 1）必须映射到 SERVICE_GUI_THEME_DEFAULT（0U）。 */
    step_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_DEFAULT);
    assert(fake_gui.theme_apply_calls == 1U);
    assert(fake_gui.last_theme_id == SERVICE_GUI_THEME_DEFAULT);
    assert(fake_gui.last_settings_state.appearance_default == true);

    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(lock_env_log_count() == 1U);
    assert(strcmp(lock_env_log_tag(0U), "SETTINGS") == 0);
    assert(lock_env_log_level(0U) == SERVICE_LOG_LEVEL_INFO);
    assert(strstr(lock_env_log_text(0U), "Default") != NULL);

    /* 点按 Solid（枚举 0）必须映射到 SERVICE_GUI_THEME_SOLID（1U）。 */
    step_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_SOLID);
    assert(fake_gui.theme_apply_calls == 2U);
    assert(fake_gui.last_theme_id == SERVICE_GUI_THEME_SOLID);
    assert(fake_gui.last_settings_state.appearance_default == false);

    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(lock_env_log_count() == 2U);
    assert(strstr(lock_env_log_text(1U), "Solid") != NULL);
}

/**
 * @brief 验证模拟器 T 键入口与界面点击共享同一外观真值，且失败/BUSY 时不污染快照。
 */
static void test_appearance_toggle_hotkey_and_error_handling(void)
{
    Settings_SnapshotTypeDef snap;

    reset_test_env();

    /* Boot 期间 ThemeApply 返回 SERVICE_BUSY：T 键不改已生效快照。 */
    fake_gui.next_theme_status = SERVICE_BUSY;
    assert(gui_settings_toggle_appearance() == SERVICE_BUSY);
    assert(fake_gui.last_theme_id == SERVICE_GUI_THEME_DEFAULT);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(lock_env_log_count() == 0U);

    /* 正常切换：T 键 Solid -> Default，再由界面点按 Solid 切回。 */
    fake_gui.next_theme_status = SERVICE_OK;
    assert(gui_settings_toggle_appearance() == SERVICE_OK);
    assert(fake_gui.last_theme_id == SERVICE_GUI_THEME_DEFAULT);
    assert(fake_gui.last_settings_state.appearance_default == true);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);

    /* 界面点按切换时若 ThemeApply 返回硬错误（例如毛玻璃失败回滚），快照与视图保持原外观。 */
    fake_gui.next_theme_status = SERVICE_INVALID_PARAM;
    step_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_SOLID);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(fake_gui.last_settings_state.appearance_default == true);

    /* 界面点按遇到 Boot SERVICE_BUSY 时保留待应用意图，待 Boot 结束后下一圈自动追平。 */
    fake_gui.next_theme_status = SERVICE_BUSY;
    step_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_SOLID);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);

    fake_gui.next_theme_status = SERVICE_OK;
    step_input(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_gui.last_theme_id == SERVICE_GUI_THEME_SOLID);
    assert(fake_gui.last_settings_state.appearance_default == false);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
}

/**
 * @brief 验证音量 -/+（步长 5、边界夹紧 0..100）与 10 格分段直达（10%..100%）当圈同步快照与视图。
 */
static void test_volume_step_segments_and_clamping(void)
{
    Settings_SnapshotTypeDef snap;
    uint32_t i;

    reset_test_env();

    /* 60% -> -5 -> 55%，快照与视图立即同步。 */
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 55U);
    assert(fake_gui.last_settings_state.volume_percent == 55U);

    /* 55% -> +5 -> 60% -> +5 -> 65%。 */
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 65U);
    assert(fake_gui.last_settings_state.volume_percent == 65U);

    /* 第 1 格（下标 0）直达 10%，第 10 格（下标 9）直达 100%，越界下标忽略不破坏状态。 */
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 10U);
    assert(fake_gui.last_settings_state.volume_percent == 10U);

    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 9U);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 100U);
    assert(fake_gui.last_settings_state.volume_percent == 100U);

    /* 100% 再按 + 保持 100%，不额外刷新视图。 */
    {
        const uint32_t calls_before = fake_gui.settings_apply_calls;

        step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
        Settings_SnapshotRead(&snap);
        assert(snap.VolumePercent == 100U);
        assert(fake_gui.settings_apply_calls == calls_before);
    }

    /* 越界分段下标（>= 10）忽略。 */
    {
        const uint32_t calls_before = fake_gui.settings_apply_calls;

        step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 10U);
        Settings_SnapshotRead(&snap);
        assert(snap.VolumePercent == 100U);
        assert(fake_gui.settings_apply_calls == calls_before);
    }

    /* 连续减到 0% 后再按 - 保持 0%，且不再额外刷新视图。 */
    for (i = 0U; i < 20U; i++)
    {
        step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN, 0U);
    }
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 0U);
    assert(fake_gui.last_settings_state.volume_percent == 0U);

    {
        const uint32_t calls_before = fake_gui.settings_apply_calls;

        step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN, 0U);
        Settings_SnapshotRead(&snap);
        assert(snap.VolumePercent == 0U);
        assert(fake_gui.settings_apply_calls == calls_before);
    }
}

/**
 * @brief 验证连续调音量在 500 ms 停稳窗口内合并为单条 SETTINGS 日志，净变化为 0 或空转周期不刷屏。
 */
static void test_volume_log_coalescing_and_anti_spam(void)
{
    reset_test_env();

    /* 在 200 ms 内连按 4 次音量加（60 -> 80）：窗口内不刷屏。 */
    freertos_stub_set_tick(1000U);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    freertos_stub_set_tick(1050U);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    freertos_stub_set_tick(1100U);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    freertos_stub_set_tick(1200U);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    assert(lock_env_log_count() == 0U);

    /* 未满 500 ms（1699 ms）仍不输出。 */
    freertos_stub_set_tick(1699U);
    step_input(SERVICE_GUI_INPUT_NONE, 0U);
    assert(lock_env_log_count() == 0U);

    /* 满 500 ms（1700 ms）只输出一条汇总日志 `Volume -> 80%`。 */
    freertos_stub_set_tick(1700U);
    step_input(SERVICE_GUI_INPUT_NONE, 0U);
    assert(lock_env_log_count() == 1U);
    assert(strcmp(lock_env_log_tag(0U), "SETTINGS") == 0);
    assert(lock_env_log_level(0U) == SERVICE_LOG_LEVEL_INFO);
    assert(strstr(lock_env_log_text(0U), "80%") != NULL);

    /* 后续空转周期不再重复输出。 */
    freertos_stub_set_tick(3000U);
    step_input(SERVICE_GUI_INPUT_NONE, 0U);
    assert(lock_env_log_count() == 1U);

    /* 窗口内加完又减回 80%（净变化为 0），到期后不输出多余日志。 */
    freertos_stub_set_tick(3100U);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    freertos_stub_set_tick(3200U);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN, 0U);
    freertos_stub_set_tick(4000U);
    step_input(SERVICE_GUI_INPUT_NONE, 0U);
    assert(lock_env_log_count() == 1U);

    /* 边界无变化点击（100% 时再按 +）：点 100% 停稳记 1 条，之后 100% 再按 + 不记。 */
    freertos_stub_set_tick(4100U);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 9U);
    freertos_stub_set_tick(4600U);
    step_input(SERVICE_GUI_INPUT_NONE, 0U);
    assert(lock_env_log_count() == 2U);
    assert(strstr(lock_env_log_text(1U), "100%") != NULL);

    freertos_stub_set_tick(4700U);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    freertos_stub_set_tick(5500U);
    step_input(SERVICE_GUI_INPUT_NONE, 0U);
    assert(lock_env_log_count() == 2U);
}

/**
 * @brief 验证前后台空闲步进返回等待通知哨兵，且再次 boot_init 整块复位 NOLOAD 状态。
 */
static void test_idle_steps_and_boot_reinit(void)
{
    Settings_SnapshotTypeDef snap;

    reset_test_env();
    assert(settings_foreground_step() == FOREGROUND_WAIT_FOREVER);
    assert(settings_background_step() == BACKGROUND_WAIT_FOREVER);

    step_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_DEFAULT);
    step_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 9U);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 100U);

    /* 模拟重启再次 boot_init：NOLOAD 快照须恢复出厂默认，不残留上次会话值。 */
    settings_boot_init();
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == SETTINGS_VOLUME_DEFAULT);
}

/**
 * @brief 运行 Settings 主机行为测试套件。
 * @return 全部断言通过返回 0。
 */
int main(void)
{
    test_boot_defaults_and_null_snapshot_read();
    test_appearance_click_maps_theme_and_syncs_snapshot();
    test_appearance_toggle_hotkey_and_error_handling();
    test_volume_step_segments_and_clamping();
    test_volume_log_coalescing_and_anti_spam();
    test_idle_steps_and_boot_reinit();
    puts("set_app_tests: all tests passed");
    return 0;
}
