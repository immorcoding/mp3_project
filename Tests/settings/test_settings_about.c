/**
  ******************************************************************************
  * @file    test_settings_about.c
  * @brief   Settings About 本机/存储只读状态格式化、卷变化映射与前台低频结温采样主机测试。
  *
  * @details
  *          在独立任务句柄下分别驱动 GUI 分区与前台单步，经真实的 `ui_cell` 格子交接，
  *          同时验证单写者约束（Debug 断言）、卷状态与容量映射、前台可见时 2 s 低频
  *          结温采样节拍、离屏/锁屏零采样保证、ADC 忙重试、错误回退与锁忙重试。
  ******************************************************************************
  */

#include <assert.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "APP/apps/settings/gui/gui_settings.h"
#include "APP/apps/settings/settings_about.h"
#include "APP/apps/settings/settings_app.h"
#include "APP/apps/settings/settings_foreground.h"
#include "APP/tasks/background/background_task.h"
#include "APP/tasks/foreground/foreground_task.h"
#include "APP/tasks/foreground/foreground_task_config.h"
#include "APP/tasks/playback/playback_contract.h"
#include "APP/tasks/volume/volume_event.h"
#include "APP/ui_cell/ui_cell.h"
#include "Platform/temp/platform_temp.h"
#include "Service/filesystem/filesystem_file.h"
#include "Service/gui/gui_service.h"
#include "freertos_stub.h"
#include "lock_env_stub.h"

/** @brief 测试替身状态：假卷、假结温、假 GUI 查询与回显观测。 */
typedef struct
{
    Volume_StatusTypeDef volumes[VOLUME_ID_COUNT];
    uint64_t capacities[VOLUME_ID_COUNT];
    bool capacity_read_fail;

    Platform_StatusTypeDef temp_status;
    int32_t temp_mC;
    uint32_t temp_read_calls;

    bool settings_visible;
    bool touch_available;
    bool cjk_font_ready;

    uint32_t wake_calls;
    uint32_t about_apply_calls;
    Service_GUI_SettingsAboutTypeDef last_about;
} AboutTestEnvTypeDef;

static AboutTestEnvTypeDef test_env;
static TaskHandle_t gui_task_handle;
static TaskHandle_t fg_task_handle;
static SemaphoreHandle_t ui_cell_mutex_handle;

/**
 * @brief 前台任务叫醒桩：记录被 GUI 需求格唤醒的次数。
 */
void foreground_task_wake(void)
{
    test_env.wake_calls++;
}

/**
 * @brief 后台任务叫醒最小桩（本套件不测机内盘持久化后台）。
 */
void background_task_wake(void)
{
}

/**
 * @brief Service_Filesystem_OpenFile 最小桩。
 * @param[in] volume 卷编号。
 * @param[in] path 相对路径。
 * @param[in] mode 打开模式。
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
 * @brief Service_Filesystem_ReadFile 最小桩。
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
 * @brief Service_Filesystem_WriteFile 最小桩。
 * @param[in] file 文件句柄。
 * @param[in] buffer 输入缓冲。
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
 * @brief Service_Filesystem_SeekFile 最小桩。
 * @param[in] file 文件句柄。
 * @param[in] offset 偏移。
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
 * @brief Service_Filesystem_SyncFile 最小桩。
 * @param[in] file 文件句柄。
 * @return SERVICE_INVALID_HANDLE。
 */
Service_StatusTypeDef Service_Filesystem_SyncFile(Service_Filesystem_FileHandleTypeDef file)
{
    (void)file;
    return SERVICE_INVALID_HANDLE;
}

/**
 * @brief Service_Filesystem_CloseFile 最小桩。
 * @param[in] file 文件句柄。
 * @return SERVICE_INVALID_HANDLE。
 */
Service_StatusTypeDef Service_Filesystem_CloseFile(Service_Filesystem_FileHandleTypeDef file)
{
    (void)file;
    return SERVICE_INVALID_HANDLE;
}

/**
 * @brief 假卷状态查询：返回测试脚本设置的挂载位与序号。
 * @param[in] volume 卷编号。
 * @return 当前脚本化卷状态。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    Volume_StatusTypeDef empty = {false, 0U};

    if ((unsigned)volume >= (unsigned)VOLUME_ID_COUNT)
    {
        return empty;
    }

    return test_env.volumes[volume];
}

/**
 * @brief 假卷容量快照查询：返回测试脚本设置的字节数或模拟偶发读失败。
 * @param[in] volume 卷编号。
 * @param[out] capacity_bytes 接收字节数。
 * @return 读取成功为真。
 */
bool volume_event_capacity(Volume_IdTypeDef volume, uint64_t *capacity_bytes)
{
    if (((unsigned)volume >= (unsigned)VOLUME_ID_COUNT) || (capacity_bytes == NULL))
    {
        return false;
    }

    if (test_env.capacity_read_fail)
    {
        return false;
    }

    *capacity_bytes = test_env.capacities[volume];
    return true;
}

/**
 * @brief 假平台结温采样：统计调用次数并按脚本返回状态与毫摄氏度。
 * @param[out] temperature_mC 输出温度。
 * @return 当前脚本化平台状态。
 */
Platform_StatusTypeDef Platform_Temp_Read(int32_t *temperature_mC)
{
    test_env.temp_read_calls++;
    if ((temperature_mC != NULL) && (test_env.temp_status == PLATFORM_OK))
    {
        *temperature_mC = test_env.temp_mC;
    }
    return test_env.temp_status;
}

/**
 * @brief Service_GUI_ThemeApply 替身（本测试不聚焦主题切换）。
 * @param[in] id 主题号。
 * @return SERVICE_OK。
 */
Service_StatusTypeDef Service_GUI_ThemeApply(uint8_t id)
{
    (void)id;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_SettingsApply 替身。
 * @param[in] state 设置显示参数。
 * @return SERVICE_OK。
 */
Service_StatusTypeDef Service_GUI_SettingsApply(const Service_GUI_SettingsStateTypeDef *state)
{
    (void)state;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_SettingsAboutApply 替身：记录最近一次送达视图的 5 行 About 状态。
 * @param[in] about About 5 行只读显示参数。
 * @retval SERVICE_OK 已记录。
 * @retval SERVICE_INVALID_PARAM about 为空。
 */
Service_StatusTypeDef Service_GUI_SettingsAboutApply(const Service_GUI_SettingsAboutTypeDef *about)
{
    if (about == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }

    test_env.about_apply_calls++;
    test_env.last_about = *about;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_IsSettingsVisible 替身：反映当前是否处于主界面 Settings 前台可见态。
 * @return 可见返回 true。
 */
bool Service_GUI_IsSettingsVisible(void)
{
    return test_env.settings_visible;
}

/**
 * @brief Service_GUI_IsTouchAvailable 替身。
 * @return 触摸可用返回 true。
 */
bool Service_GUI_IsTouchAvailable(void)
{
    return test_env.touch_available;
}

/**
 * @brief Service_GUI_IsTrackFontCjkReady 替身。
 * @return 12 px 中文字库就绪返回 true。
 */
bool Service_GUI_IsTrackFontCjkReady(void)
{
    return test_env.cjk_font_ready;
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
 * @brief playback_command_send 最小替身：本套件专注 About 与结温采样。
 * @param[in] command 播放命令。
 * @return PLAYBACK_OK。
 */
Playback_StatusTypeDef playback_command_send(const Playback_CommandTypeDef *command)
{
    (void)command;
    return PLAYBACK_OK;
}

/**
 * @brief 在 GUI 任务上下文中推进一次空输入步进。
 */
static void run_gui_step(void)
{
    Service_GUI_InputTypeDef input = {SERVICE_GUI_INPUT_NONE, 0U};

    freertos_stub_set_current_task(gui_task_handle);
    gui_settings_step(&input);
}

/**
 * @brief 在前台任务上下文中推进一次 settings_foreground_step。
 * @return 返回下次等待毫秒数。
 */
static uint32_t run_fg_step(void)
{
    freertos_stub_set_current_task(fg_task_handle);
    return settings_foreground_step();
}

/**
 * @brief 复位全部桩与两个任务句柄，并完整执行 boot_init + gui_init。
 */
static void reset_env(void)
{
    freertos_stub_reset();
    lock_env_log_reset();
    (void)memset(&test_env, 0, sizeof(test_env));
    test_env.temp_status = PLATFORM_OK;
    test_env.temp_mC = 41800;
    test_env.touch_available = true;
    test_env.cjk_font_ready = true;

    gui_task_handle = freertos_stub_task_create();
    fg_task_handle = freertos_stub_task_create();
    assert((gui_task_handle != NULL) && (fg_task_handle != NULL));

    ui_cell_boot_init();
    if (ui_cell_mutex_handle == NULL)
    {
        ui_cell_mutex_handle = freertos_stub_last_created_semaphore();
    }
    assert(ui_cell_mutex_handle != NULL);

    settings_boot_init();

    freertos_stub_set_current_task(gui_task_handle);
    gui_settings_init();
}

/**
 * @brief 验证 Firmware 版本与构建类型拼接及空指针/空串兜底，且不含非 ASCII 缺字字符。
 */
static void test_format_firmware(void)
{
    char buf[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES];

    settings_about_format_firmware(buf, sizeof(buf), "88b8dd5e", "Debug");
    assert(strcmp(buf, "88b8dd5e Debug") == 0);

    settings_about_format_firmware(buf, sizeof(buf), "88b8dd5e-dirty", "Release");
    assert(strcmp(buf, "88b8dd5e-dirty Release") == 0);

    settings_about_format_firmware(buf, sizeof(buf), NULL, "Debug");
    assert(strcmp(buf, "unknown Debug") == 0);

    settings_about_format_firmware(buf, sizeof(buf), "", "");
    assert(strcmp(buf, "unknown") == 0);

    settings_about_format_firmware(buf, sizeof(buf), "0.12.0", NULL);
    assert(strcmp(buf, "0.12.0") == 0);
}

/**
 * @brief 验证 SD Card 状态与纯整数容量格式化（No Card、未知容量 Ready、KB/MB/GB 及四舍五入进位）。
 */
static void test_format_sd_card(void)
{
    char buf[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES];

    settings_about_format_sd(buf, sizeof(buf), false, 31914983424ULL);
    assert(strcmp(buf, "No Card") == 0);

    settings_about_format_sd(buf, sizeof(buf), true, 0ULL);
    assert(strcmp(buf, "Ready") == 0);

    /* 典型 32 GB TF 卡：31914983424 / 1024^3 = 29.723 GiB -> 29.7 GB。 */
    settings_about_format_sd(buf, sizeof(buf), true, 31914983424ULL);
    assert(strcmp(buf, "Ready / 29.7 GB") == 0);

    /* 整 64 GiB 与 1 GiB。 */
    settings_about_format_sd(buf, sizeof(buf), true, 64ULL * 1024ULL * 1024ULL * 1024ULL);
    assert(strcmp(buf, "Ready / 64.0 GB") == 0);

    settings_about_format_sd(buf, sizeof(buf), true, 1024ULL * 1024ULL * 1024ULL);
    assert(strcmp(buf, "Ready / 1.0 GB") == 0);

    /* MB 与进位到 1.0 GB 的边界。 */
    settings_about_format_sd(buf, sizeof(buf), true, 512ULL * 1024ULL * 1024ULL);
    assert(strcmp(buf, "Ready / 512.0 MB") == 0);

    settings_about_format_sd(buf, sizeof(buf), true, 1024ULL * 1024ULL * 1024ULL - 1024ULL);
    assert(strcmp(buf, "Ready / 1.0 GB") == 0);

    /* KB 级别与极小非零容量下限 1 KB。 */
    settings_about_format_sd(buf, sizeof(buf), true, 64ULL * 1024ULL);
    assert(strcmp(buf, "Ready / 64 KB") == 0);

    settings_about_format_sd(buf, sizeof(buf), true, 100ULL);
    assert(strcmp(buf, "Ready / 1 KB") == 0);
}

/**
 * @brief 验证 Internal Flash 就绪（默认色）与不可用（强调色）映射。
 */
static void test_format_internal_flash(void)
{
    char buf[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES];
    bool accent = true;

    settings_about_format_flash(buf, sizeof(buf), true, &accent);
    assert(strcmp(buf, "Ready") == 0);
    assert(accent == false);

    settings_about_format_flash(buf, sizeof(buf), false, &accent);
    assert(strcmp(buf, "Unavailable") == 0);
    assert(accent == true);
}

/**
 * @brief 验证 MCU Temp 毫摄氏度纯整数格式化（无效 --、正负一位小数四舍五入与 -0.0 C 规避）。
 */
static void test_format_mcu_temp(void)
{
    char buf[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES];

    settings_about_format_temp(buf, sizeof(buf), false, 41800);
    assert(strcmp(buf, "--") == 0);

    settings_about_format_temp(buf, sizeof(buf), true, 41800);
    assert(strcmp(buf, "41.8 C") == 0);

    settings_about_format_temp(buf, sizeof(buf), true, 41849);
    assert(strcmp(buf, "41.8 C") == 0);

    settings_about_format_temp(buf, sizeof(buf), true, 41850);
    assert(strcmp(buf, "41.9 C") == 0);

    settings_about_format_temp(buf, sizeof(buf), true, 0);
    assert(strcmp(buf, "0.0 C") == 0);

    settings_about_format_temp(buf, sizeof(buf), true, -49);
    assert(strcmp(buf, "0.0 C") == 0);

    settings_about_format_temp(buf, sizeof(buf), true, -5250);
    assert(strcmp(buf, "-5.3 C") == 0);
}

/**
 * @brief 验证 Touch / Font 四种状态组合均为纯 ASCII 且文案清晰。
 */
static void test_format_touch_font(void)
{
    char buf[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES];

    settings_about_format_touch_font(buf, sizeof(buf), true, true);
    assert(strcmp(buf, "OK / CJK 12px") == 0);

    settings_about_format_touch_font(buf, sizeof(buf), true, false);
    assert(strcmp(buf, "OK / Built-in") == 0);

    settings_about_format_touch_font(buf, sizeof(buf), false, true);
    assert(strcmp(buf, "Disabled / CJK 12px") == 0);

    settings_about_format_touch_font(buf, sizeof(buf), false, false);
    assert(strcmp(buf, "Disabled / Built-in") == 0);
}

/**
 * @brief 验证跨任务卷状态变化（Flash 挂载、SD 插入/拔出/换卡）经 ui_cell 映射到 About 5 行，且不可见期间零采样结温。
 */
static void test_volume_mapping_and_sd_hotplug_updates_about(void)
{
    reset_env();

    /* gui_init 立刻写出初始 About（卷未挂载、温度 --、覆盖固件版本与默认 Touch/Font）。 */
    assert(test_env.about_apply_calls == 1U);
    assert(strcmp(test_env.last_about.firmware, "testfw Host") == 0);
    assert(strcmp(test_env.last_about.sd_card, "No Card") == 0);
    assert(strcmp(test_env.last_about.internal_flash, "Unavailable") == 0);
    assert(test_env.last_about.internal_flash_accent == true);
    assert(strcmp(test_env.last_about.mcu_temp, "--") == 0);
    assert(strcmp(test_env.last_about.touch_font, "OK / CJK 12px") == 0);

    /* Flash 挂载就绪：前台发布结果格，GUI 同步为 Ready 且取消强调色。 */
    test_env.volumes[VOLUME_ID_FLASH].Mounted = true;
    test_env.volumes[VOLUME_ID_FLASH].Sequence = 1U;
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    run_gui_step();
    assert(strcmp(test_env.last_about.internal_flash, "Ready") == 0);
    assert(test_env.last_about.internal_flash_accent == false);
    assert(strcmp(test_env.last_about.sd_card, "No Card") == 0);

    /* SD 插入（32 GB 卡）：SD Card 刷新为 Ready / 29.7 GB。 */
    test_env.volumes[VOLUME_ID_SD].Mounted = true;
    test_env.volumes[VOLUME_ID_SD].Sequence = 1U;
    test_env.capacities[VOLUME_ID_SD] = 31914983424ULL;
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    run_gui_step();
    assert(strcmp(test_env.last_about.sd_card, "Ready / 29.7 GB") == 0);

    /* SD 拔出：SD Card 刷新为 No Card。 */
    test_env.volumes[VOLUME_ID_SD].Mounted = false;
    test_env.volumes[VOLUME_ID_SD].Sequence = 2U;
    test_env.capacities[VOLUME_ID_SD] = 0ULL;
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    run_gui_step();
    assert(strcmp(test_env.last_about.sd_card, "No Card") == 0);

    /* 换一张 64 GiB 卡插入：SD Card 刷新为 Ready / 64.0 GB。 */
    test_env.volumes[VOLUME_ID_SD].Mounted = true;
    test_env.volumes[VOLUME_ID_SD].Sequence = 3U;
    test_env.capacities[VOLUME_ID_SD] = 64ULL * 1024ULL * 1024ULL * 1024ULL;
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    run_gui_step();
    assert(strcmp(test_env.last_about.sd_card, "Ready / 64.0 GB") == 0);

    /* 全程 Settings 未处于可见态：严格零次调用 Platform_Temp_Read()。 */
    assert(test_env.temp_read_calls == 0U);
    assert(strcmp(test_env.last_about.mcu_temp, "--") == 0);
}

/**
 * @brief 验证前台可见时按 2 s 周期采样结温，切走页面或锁屏后立即停止采样且返回 FOREGROUND_WAIT_FOREVER。
 */
static void test_temp_sampling_cadence_and_stop_on_leave_or_lock(void)
{
    reset_env();

    /* Boot / Lock / Music 页不可见 10 s：零采样、无限等待。 */
    test_env.settings_visible = false;
    freertos_stub_set_tick(0U);
    run_gui_step();
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    freertos_stub_set_tick(10000U);
    run_gui_step();
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    assert(test_env.temp_read_calls == 0U);

    /* 切入 Settings 前台可见：GUI 写需求格叫醒前台，立即首采并返回 2000 ms。 */
    test_env.settings_visible = true;
    test_env.temp_mC = 41800;
    run_gui_step();
    assert(test_env.wake_calls == 1U);
    assert(run_fg_step() == 2000U);
    assert(test_env.temp_read_calls == 1U);
    run_gui_step();
    assert(strcmp(test_env.last_about.mcu_temp, "41.8 C") == 0);

    /* 周期内（+1999 ms）被提前唤醒（例如卷事件）：不提前重采，返回剩余 1 ms。 */
    freertos_stub_set_tick(11999U);
    assert(run_fg_step() == 1U);
    assert(test_env.temp_read_calls == 1U);

    /* 满 2 s（+2000 ms）：执行第 2 次采样并刷新视图。 */
    freertos_stub_set_tick(12000U);
    test_env.temp_mC = 42300;
    assert(run_fg_step() == 2000U);
    assert(test_env.temp_read_calls == 2U);
    run_gui_step();
    assert(strcmp(test_env.last_about.mcu_temp, "42.3 C") == 0);

    /* 切走页面或进入锁屏（IsSettingsVisible -> false）：立即停止采样，后续推进 10 s 零采样。 */
    freertos_stub_set_tick(12500U);
    test_env.settings_visible = false;
    run_gui_step();
    assert(test_env.wake_calls == 2U);
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    assert(test_env.temp_read_calls == 2U);

    freertos_stub_set_tick(20000U);
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    assert(test_env.temp_read_calls == 2U);

    /* 长时间离开后再次进入 Settings（距上次已超 2 s）：立即采新结温。 */
    test_env.settings_visible = true;
    test_env.temp_mC = 43100;
    run_gui_step();
    assert(run_fg_step() == 2000U);
    assert(test_env.temp_read_calls == 3U);
    run_gui_step();
    assert(strcmp(test_env.last_about.mcu_temp, "43.1 C") == 0);

    /* 短暂离开 100 ms 后立刻回到 Settings：不超频重采，按剩余时间等到 22000 ms 再采。 */
    freertos_stub_set_tick(20500U);
    test_env.settings_visible = false;
    run_gui_step();
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);

    freertos_stub_set_tick(20600U);
    test_env.settings_visible = true;
    run_gui_step();
    assert(run_fg_step() == 1400U);
    assert(test_env.temp_read_calls == 3U);

    freertos_stub_set_tick(22000U);
    test_env.temp_mC = 43500;
    assert(run_fg_step() == 2000U);
    assert(test_env.temp_read_calls == 4U);
    run_gui_step();
    assert(strcmp(test_env.last_about.mcu_temp, "43.5 C") == 0);
}

/**
 * @brief 验证 ADC 忙（PLATFORM_BUSY）保留旧读数并短重试，硬件失败（PLATFORM_TEMP_ERROR）回退 -- 且保持 2 s 节奏。
 */
static void test_temp_busy_retry_and_error_fallback(void)
{
    uint32_t wait_ms;

    reset_env();
    test_env.settings_visible = true;
    freertos_stub_set_tick(1000U);
    run_gui_step();
    assert(run_fg_step() == 2000U);
    run_gui_step();
    assert(strcmp(test_env.last_about.mcu_temp, "41.8 C") == 0);

    /* 下一次到期撞上 Monitor Task 占着 ADC3（PLATFORM_BUSY）：不清空旧值，返回短重试间隔。 */
    freertos_stub_set_tick(3000U);
    test_env.temp_status = PLATFORM_BUSY;
    wait_ms = run_fg_step();
    assert((wait_ms > 0U) && (wait_ms <= 50U));
    run_gui_step();
    assert(strcmp(test_env.last_about.mcu_temp, "41.8 C") == 0);

    /* 短重试时 ADC 空闲：采到新值并恢复 2 s 周期。 */
    freertos_stub_set_tick(3000U + wait_ms);
    test_env.temp_status = PLATFORM_OK;
    test_env.temp_mC = 42100;
    assert(run_fg_step() == 2000U);
    run_gui_step();
    assert(strcmp(test_env.last_about.mcu_temp, "42.1 C") == 0);

    /* 传感器返回硬错误：回退 "--" 并保持 2 s 周期不紧循环刷 ADC。 */
    freertos_stub_set_tick(3000U + wait_ms + 2000U);
    test_env.temp_status = PLATFORM_TEMP_ERROR;
    assert(run_fg_step() == 2000U);
    run_gui_step();
    assert(strcmp(test_env.last_about.mcu_temp, "--") == 0);
}

/**
 * @brief 验证 Touch / Font 状态变化即时刷新与 ui_cell 锁忙时的重试机制（ARC-24 不丢需求）。
 */
static void test_touch_font_changes_and_ui_cell_lock_busy_retry(void)
{
    uint32_t apply_calls_before;

    reset_env();

    /* 稳态空转不重复刷 About 视图。 */
    apply_calls_before = test_env.about_apply_calls;
    run_gui_step();
    assert(test_env.about_apply_calls == apply_calls_before);

    /* 触摸运行期停用：GUI 立即更新 Touch / Font 行。 */
    test_env.touch_available = false;
    run_gui_step();
    assert(strcmp(test_env.last_about.touch_font, "Disabled / CJK 12px") == 0);

    /* 字库回退态：GUI 立即更新 Touch / Font 行。 */
    test_env.cjk_font_ready = false;
    run_gui_step();
    assert(strcmp(test_env.last_about.touch_font, "Disabled / Built-in") == 0);

    /* 模拟 GUI 写需求格时锁忙：本圈未写出，下一圈自动重试并成功叫醒前台。 */
    test_env.settings_visible = true;
    freertos_stub_semaphore_fail_next_takes(ui_cell_mutex_handle, 1U);
    run_gui_step();
    assert(test_env.wake_calls == 0U);
    run_gui_step();
    assert(test_env.wake_calls == 1U);

    /* 模拟前台读需求格时锁忙：序号已变但未读到，必须返回 1 ms 重试而不丢需求睡死。 */
    freertos_stub_semaphore_fail_next_takes(ui_cell_mutex_handle, 1U);
    assert(run_fg_step() == 1U);
    assert(test_env.temp_read_calls == 0U);

    /* 下一圈锁空闲：前台读到可见需求并立即采结温。 */
    assert(run_fg_step() == 2000U);
    assert(test_env.temp_read_calls == 1U);

    /* 模拟偶发容量快照并发写撕裂：SD 已挂载但读容量失败，前台返回 1 ms 重试，随后恢复真实容量。 */
    test_env.settings_visible = false;
    run_gui_step();
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);

    test_env.volumes[VOLUME_ID_SD].Mounted = true;
    test_env.volumes[VOLUME_ID_SD].Sequence = 1U;
    test_env.capacities[VOLUME_ID_SD] = 31914983424ULL;
    test_env.capacity_read_fail = true;
    assert(run_fg_step() == 1U);

    test_env.capacity_read_fail = false;
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    run_gui_step();
    assert(strcmp(test_env.last_about.sd_card, "Ready / 29.7 GB") == 0);
}

/**
 * @brief 运行 Settings About 主机测试套件。
 * @return 全部断言通过返回 0。
 */
int main(void)
{
    test_format_firmware();
    test_format_sd_card();
    test_format_internal_flash();
    test_format_mcu_temp();
    test_format_touch_font();
    test_volume_mapping_and_sd_hotplug_updates_about();
    test_temp_sampling_cadence_and_stop_on_leave_or_lock();
    test_temp_busy_retry_and_error_fallback();
    test_touch_font_changes_and_ui_cell_lock_busy_retry();
    puts("set_about_tests: all tests passed");
    return 0;
}
