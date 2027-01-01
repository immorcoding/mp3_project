/**
  ******************************************************************************
  * @file    test_settings_keys_autolock.c
  * @brief   Settings 自动回锁屏、三键动作绑定与锁屏盲操分发主机行为测试（#254）。
  *
  * @details
  *          只经公开生命周期、只读快照与自定义按键入口（settings_boot_init /
  *          gui_settings_init / gui_settings_step / settings_background_step /
  *          Settings_SnapshotRead / Settings_KeyPress）观测行为；底层仅替换
  *          跨模拟重启保留字节的假机内盘、假 GUI Service 状态/锁屏/触摸活动计数、
  *          假播放控制合同与共用 FreeRTOS/日志桩。
  ******************************************************************************
  */

#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "APP/apps/settings/gui/gui_settings.h"
#include "APP/apps/settings/settings_app.h"
#include "APP/apps/settings/settings_background.h"
#include "APP/apps/settings/settings_keys.h"
#include "APP/apps/settings/settings_snapshot.h"
#include "APP/tasks/background/background_task.h"
#include "APP/tasks/background/background_task_config.h"
#include "APP/tasks/foreground/foreground_task.h"
#include "APP/tasks/playback/playback_contract.h"
#include "APP/tasks/volume/volume_event.h"
#include "Platform/temp/platform_temp.h"
#include "Service/filesystem/filesystem_file.h"
#include "Service/filesystem/filesystem_types.h"
#include "Service/gui/gui_service.h"
#include "Service/log/log_service.h"
#include "freertos_stub.h"
#include "lock_env_stub.h"

#define FAKE_FLASH_MAX_FILES     (4U)
#define FAKE_FLASH_MAX_BYTES     (128U)
#define FAKE_FLASH_MAX_HANDLES   (2U)
#define FAKE_MAX_BG_STEPS        (64U)
#define FAKE_PLAYBACK_LOG_MAX    (32U)

/** @brief 假机内盘文件条目（跨模拟重启保留字节）。 */
typedef struct
{
    bool exists;
    char path[32];
    uint8_t data[FAKE_FLASH_MAX_BYTES];
    uint32_t size;
} FakeFlashFileTypeDef;

/** @brief 假机内盘句柄槽。 */
typedef struct
{
    bool in_use;
    uint32_t token;
    uint32_t file_index;
    uint32_t pos;
    bool writable;
} FakeFlashHandleTypeDef;

/** @brief 跨模拟重启保留的假机内盘介质状态。 */
typedef struct
{
    FakeFlashFileTypeDef files[FAKE_FLASH_MAX_FILES];
    FakeFlashHandleTypeDef handles[FAKE_FLASH_MAX_HANDLES];
    uint32_t next_token;
    bool mounted;
    uint32_t volume_seq;
    uint32_t write_syncs;
} FakeFlashTypeDef;

/** @brief 假 GUI、假播放合同与双任务句柄运行环境。 */
typedef struct
{
    Service_GUI_ScreenStateTypeDef screen_state;
    bool settings_visible;
    uint32_t touch_activity_count;
    uint32_t lock_calls;
    Service_StatusTypeDef next_lock_status;
    uint32_t theme_apply_calls;
    uint8_t last_theme_id;
    uint32_t settings_apply_calls;
    Service_GUI_SettingsStateTypeDef last_settings_state;
    uint32_t bg_wake_calls;

    Playback_CommandTypeDef playback_cmds[FAKE_PLAYBACK_LOG_MAX];
    uint32_t playback_cmd_count;
    Playback_StatusTypeDef next_playback_status;

    TaskHandle_t task_gui;
    TaskHandle_t task_bg;
} FakeEnvTypeDef;

static FakeFlashTypeDef fake_flash;
static FakeEnvTypeDef fake_env;

/**
 * @brief 清空假机内盘与全套测试替身。
 */
static void reset_media_and_env(void)
{
    (void)memset(&fake_flash, 0, sizeof(fake_flash));
    fake_flash.next_token = 1U;
    fake_flash.mounted = true;
    fake_flash.volume_seq = 1U;

    freertos_stub_reset();
    lock_env_log_reset();
    (void)memset(&fake_env, 0, sizeof(fake_env));
    fake_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    fake_env.settings_visible = true;
    fake_env.next_lock_status = SERVICE_OK;
    fake_env.last_theme_id = 0xFFU;
    fake_env.next_playback_status = PLAYBACK_OK;
    fake_env.task_gui = freertos_stub_task_create();
    fake_env.task_bg = freertos_stub_task_create();
    assert((fake_env.task_gui != NULL) && (fake_env.task_bg != NULL));

    settings_boot_init();
    freertos_stub_set_current_task(fake_env.task_gui);
    gui_settings_init();
}

/**
 * @brief 保留假机内盘字节模拟断电重启，重新执行 boot_init 与 gui_init。
 */
static void reboot_keeping_media(void)
{
    uint32_t i;

    for (i = 0U; i < FAKE_FLASH_MAX_HANDLES; i++)
    {
        fake_flash.handles[i].in_use = false;
    }
    fake_flash.volume_seq++;
    fake_flash.write_syncs = 0U;

    freertos_stub_reset();
    lock_env_log_reset();
    (void)memset(&fake_env, 0, sizeof(fake_env));
    fake_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    fake_env.settings_visible = true;
    fake_env.next_lock_status = SERVICE_OK;
    fake_env.last_theme_id = 0xFFU;
    fake_env.next_playback_status = PLAYBACK_OK;
    fake_env.task_gui = freertos_stub_task_create();
    fake_env.task_bg = freertos_stub_task_create();
    assert((fake_env.task_gui != NULL) && (fake_env.task_bg != NULL));

    settings_boot_init();
    freertos_stub_set_current_task(fake_env.task_gui);
    gui_settings_init();
}

/**
 * @brief 按文件名查找假 Flash 文件槽。
 * @param[in] path 相对文件名。
 * @param[out] out_index 命中下标。
 * @retval true 找到。
 * @retval false 不存在。
 */
static bool fake_flash_find(const char *path, uint32_t *out_index)
{
    uint32_t i;

    for (i = 0U; i < FAKE_FLASH_MAX_FILES; i++)
    {
        if (fake_flash.files[i].exists && (strcmp(fake_flash.files[i].path, path) == 0))
        {
            *out_index = i;
            return true;
        }
    }

    return false;
}

/**
 * @brief 按句柄令牌查找已打开的假 Flash 句柄。
 * @param[in] file 文件句柄。
 * @return 有效句柄槽指针，否则返回 NULL。
 */
static FakeFlashHandleTypeDef *fake_flash_lookup(Service_Filesystem_FileHandleTypeDef file)
{
    uint32_t i;

    if ((file.Token == 0U) || !fake_flash.mounted)
    {
        return NULL;
    }

    for (i = 0U; i < FAKE_FLASH_MAX_HANDLES; i++)
    {
        if (fake_flash.handles[i].in_use && (fake_flash.handles[i].token == file.Token))
        {
            return &fake_flash.handles[i];
        }
    }

    return NULL;
}

/**
 * @brief volume_status 替身：返回假机内盘卷状态。
 * @param[in] volume 卷编号。
 * @return Flash 卷挂载状态与序号。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    Volume_StatusTypeDef status = {false, 0U};

    if (volume == VOLUME_ID_FLASH)
    {
        status.Mounted = fake_flash.mounted;
        status.Sequence = fake_flash.volume_seq;
    }

    return status;
}

/**
 * @brief background_task_wake 替身：记录后台唤醒次数。
 */
void background_task_wake(void)
{
    fake_env.bg_wake_calls++;
}

/**
 * @brief Service_Filesystem_OpenFile 替身：支持假机内盘读写与建档。
 * @param[in] volume 逻辑卷（仅接受 FLASH）。
 * @param[in] path 相对路径。
 * @param[in] mode 打开方式。
 * @param[out] file 输出句柄。
 * @return Service 状态码。
 */
Service_StatusTypeDef Service_Filesystem_OpenFile(
    Service_Filesystem_VolumeTypeDef volume,
    const char *path,
    Service_Filesystem_FileModeTypeDef mode,
    Service_Filesystem_FileHandleTypeDef *file)
{
    uint32_t file_idx = 0U;
    uint32_t slot = FAKE_FLASH_MAX_HANDLES;
    uint32_t i;
    bool found;

    assert(volume == SERVICE_FILESYSTEM_VOLUME_FLASH);
    assert((path != NULL) && (file != NULL));

    if (!fake_flash.mounted)
    {
        return SERVICE_NOT_READY;
    }

    for (i = 0U; i < FAKE_FLASH_MAX_HANDLES; i++)
    {
        if (!fake_flash.handles[i].in_use)
        {
            slot = i;
            break;
        }
    }
    if (slot == FAKE_FLASH_MAX_HANDLES)
    {
        return SERVICE_BUSY;
    }

    found = fake_flash_find(path, &file_idx);
    if ((mode == SERVICE_FILESYSTEM_FILE_MODE_READ) ||
        (mode == SERVICE_FILESYSTEM_FILE_MODE_READ_WRITE))
    {
        if (!found)
        {
            return SERVICE_ERROR;
        }
    }
    else if (mode == SERVICE_FILESYSTEM_FILE_MODE_CREATE_NEW)
    {
        if (found)
        {
            return SERVICE_BUSY;
        }
        for (i = 0U; i < FAKE_FLASH_MAX_FILES; i++)
        {
            if (!fake_flash.files[i].exists)
            {
                file_idx = i;
                fake_flash.files[i].exists = true;
                (void)snprintf(fake_flash.files[i].path, sizeof(fake_flash.files[i].path), "%s", path);
                fake_flash.files[i].size = 0U;
                (void)memset(fake_flash.files[i].data, 0, sizeof(fake_flash.files[i].data));
                break;
            }
        }
        if (i == FAKE_FLASH_MAX_FILES)
        {
            return SERVICE_NO_SPACE;
        }
    }
    else
    {
        return SERVICE_INVALID_PARAM;
    }

    fake_flash.handles[slot].in_use = true;
    fake_flash.handles[slot].token = fake_flash.next_token++;
    fake_flash.handles[slot].file_index = file_idx;
    fake_flash.handles[slot].pos = 0U;
    fake_flash.handles[slot].writable = (mode != SERVICE_FILESYSTEM_FILE_MODE_READ);
    file->Token = fake_flash.handles[slot].token;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_ReadFile 替身。
 * @param[in] file 文件句柄。
 * @param[out] buffer 接收缓冲。
 * @param[in] requested 请求字节数。
 * @param[out] transferred 实读字节数。
 * @return Service 状态码。
 */
Service_StatusTypeDef Service_Filesystem_ReadFile(
    Service_Filesystem_FileHandleTypeDef file,
    void *buffer,
    uint32_t requested,
    uint32_t *transferred)
{
    FakeFlashHandleTypeDef *h = fake_flash_lookup(file);
    FakeFlashFileTypeDef *f;
    uint32_t avail;
    uint32_t count;

    *transferred = 0U;
    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }

    f = &fake_flash.files[h->file_index];
    avail = (h->pos < f->size) ? (f->size - h->pos) : 0U;
    count = (requested < avail) ? requested : avail;
    if (count > 0U)
    {
        (void)memcpy(buffer, &f->data[h->pos], count);
        h->pos += count;
    }
    *transferred = count;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_WriteFile 替身。
 * @param[in] file 文件句柄。
 * @param[in] buffer 写入缓冲。
 * @param[in] requested 请求字节数。
 * @param[out] transferred 实写字节数。
 * @return Service 状态码。
 */
Service_StatusTypeDef Service_Filesystem_WriteFile(
    Service_Filesystem_FileHandleTypeDef file,
    const void *buffer,
    uint32_t requested,
    uint32_t *transferred)
{
    FakeFlashHandleTypeDef *h = fake_flash_lookup(file);
    FakeFlashFileTypeDef *f;

    *transferred = 0U;
    if ((h == NULL) || !h->writable)
    {
        return SERVICE_INVALID_HANDLE;
    }

    f = &fake_flash.files[h->file_index];
    if ((h->pos + requested) > FAKE_FLASH_MAX_BYTES)
    {
        return SERVICE_NO_SPACE;
    }

    (void)memcpy(&f->data[h->pos], buffer, requested);
    h->pos += requested;
    if (h->pos > f->size)
    {
        f->size = h->pos;
    }
    *transferred = requested;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_SeekFile 替身。
 * @param[in] file 文件句柄。
 * @param[in] offset 目标偏移。
 * @return Service 状态码。
 */
Service_StatusTypeDef Service_Filesystem_SeekFile(
    Service_Filesystem_FileHandleTypeDef file,
    uint64_t offset)
{
    FakeFlashHandleTypeDef *h = fake_flash_lookup(file);

    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (offset > FAKE_FLASH_MAX_BYTES)
    {
        return SERVICE_INVALID_PARAM;
    }

    h->pos = (uint32_t)offset;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_SyncFile 替身：记录同步次数。
 * @param[in] file 文件句柄。
 * @return Service 状态码。
 */
Service_StatusTypeDef Service_Filesystem_SyncFile(Service_Filesystem_FileHandleTypeDef file)
{
    if (fake_flash_lookup(file) == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }

    fake_flash.write_syncs++;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_CloseFile 替身。
 * @param[in] file 文件句柄。
 * @return Service 状态码。
 */
Service_StatusTypeDef Service_Filesystem_CloseFile(Service_Filesystem_FileHandleTypeDef file)
{
    FakeFlashHandleTypeDef *h = fake_flash_lookup(file);

    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }

    h->in_use = false;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_ThemeApply 替身。
 * @param[in] id Service GUI 主题编号。
 * @return SERVICE_OK。
 */
Service_StatusTypeDef Service_GUI_ThemeApply(uint8_t id)
{
    fake_env.theme_apply_calls++;
    fake_env.last_theme_id = id;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_SettingsApply 替身。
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

    fake_env.settings_apply_calls++;
    fake_env.last_settings_state = *state;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_IsSettingsVisible 替身：只有处于 Main 且停在 Settings 页才返回 true。
 * @return 当前是否可见 Settings 页。
 */
bool Service_GUI_IsSettingsVisible(void)
{
    return (fake_env.screen_state == SERVICE_GUI_SCREEN_MAIN) && fake_env.settings_visible;
}

/**
 * @brief Service_GUI_SettingsAboutApply 最小替身（About 刷新行为由 set_about_tests 覆盖）。
 * @param[in] about About 5 行显示参数。
 * @return SERVICE_OK。
 */
Service_StatusTypeDef Service_GUI_SettingsAboutApply(const Service_GUI_SettingsAboutTypeDef *about)
{
    (void)about;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_IsTouchAvailable 最小替身。
 * @return true。
 */
bool Service_GUI_IsTouchAvailable(void)
{
    return true;
}

/**
 * @brief Service_GUI_IsTrackFontCjkReady 最小替身。
 * @return true。
 */
bool Service_GUI_IsTrackFontCjkReady(void)
{
    return true;
}

/**
 * @brief foreground_task_wake 最小替身。
 */
void foreground_task_wake(void)
{
}

/**
 * @brief volume_event_capacity 最小替身。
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
 * @brief Platform_Temp_Read 最小替身。
 * @param[out] temperature_mC 未使用。
 * @return PLATFORM_TEMP_ERROR。
 */
Platform_StatusTypeDef Platform_Temp_Read(int32_t *temperature_mC)
{
    (void)temperature_mC;
    return PLATFORM_TEMP_ERROR;
}

/**
 * @brief Service_GUI_GetScreenState 替身。
 * @return 当前脚本化屏幕阶段。
 */
Service_GUI_ScreenStateTypeDef Service_GUI_GetScreenState(void)
{
    return fake_env.screen_state;
}

/**
 * @brief Service_GUI_TouchActivityCount 替身。
 * @return 当前单调触摸活动计数。
 */
uint32_t Service_GUI_TouchActivityCount(void)
{
    return fake_env.touch_activity_count;
}

/**
 * @brief Service_GUI_LockScreen 替身：从 Main 切回 Lock 并记录调用次数。
 * @return 当前脚本化返回状态。
 */
Service_StatusTypeDef Service_GUI_LockScreen(void)
{
    fake_env.lock_calls++;
    if (fake_env.next_lock_status != SERVICE_OK)
    {
        return fake_env.next_lock_status;
    }

    if (fake_env.screen_state == SERVICE_GUI_SCREEN_BOOT)
    {
        return SERVICE_BUSY;
    }

    fake_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    return SERVICE_OK;
}

/**
 * @brief playback_command_send 替身：记录每条下发给播放任务的命令。
 * @param[in] command 播放控制命令。
 * @return 当前脚本化返回状态。
 */
Playback_StatusTypeDef playback_command_send(const Playback_CommandTypeDef *command)
{
    assert(command != NULL);
    if (fake_env.next_playback_status != PLAYBACK_OK)
    {
        return fake_env.next_playback_status;
    }

    assert(fake_env.playback_cmd_count < FAKE_PLAYBACK_LOG_MAX);
    fake_env.playback_cmds[fake_env.playback_cmd_count++] = *command;
    return PLAYBACK_OK;
}

/**
 * @brief 驱动 GUI 任务执行一步。
 * @param[in] command 输入命令。
 * @param[in] param 输入参数。
 */
static void run_gui_step(Service_GUI_InputCommandTypeDef command, uint16_t param)
{
    Service_GUI_InputTypeDef input;

    input.command = command;
    input.param = param;
    freertos_stub_set_current_task(fake_env.task_gui);
    gui_settings_step(&input);
}

/**
 * @brief 连续驱动后台单步直到它不再要求立刻继续（返回非 0 等待）。
 * @return 最后一步返回的等待毫秒数。
 */
static uint32_t run_bg_until_wait(void)
{
    uint32_t wait_ms = 0U;
    uint32_t steps = 0U;

    freertos_stub_set_current_task(fake_env.task_bg);
    do
    {
        wait_ms = settings_background_step();
        steps++;
        assert(steps < FAKE_MAX_BG_STEPS);
    } while (wait_ms == 0U);

    return wait_ms;
}

/**
 * @brief 校验当前日志缓冲里所有 SETTINGS 日志单条均短于 128 字节。
 */
static void assert_all_logs_within_limit(void)
{
    uint32_t i;

    for (i = 0U; i < lock_env_log_count(); i++)
    {
        assert(strlen(lock_env_log_text(i)) < 128U);
    }
}

/**
 * @brief 验证 Auto-Lock 四联胶囊点按切换、快照/视图同步、500 ms 停稳防刷屏日志与双槽跨重启持久化。
 */
static void test_autolock_selection_coalesced_log_and_persistence(void)
{
    Settings_SnapshotTypeDef snap;

    reset_media_and_env();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    lock_env_log_reset();

    /* 重复点按当前档位 Off：不刷新视图、不记日志、不触发保存。 */
    {
        const uint32_t apply_before = fake_env.settings_apply_calls;

        freertos_stub_set_tick(1000U);
        run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_OFF);
        assert(fake_env.settings_apply_calls == apply_before);
        assert(lock_env_log_count() == 0U);
    }

    /* 越界档位忽略。 */
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, 99U);
    Settings_SnapshotRead(&snap);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_OFF);

    /* 在 300 ms 内连续切换 1m -> 3m -> 5m：快照与视图当圈同步，停稳前不刷屏。 */
    freertos_stub_set_tick(1100U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_1_MIN);
    Settings_SnapshotRead(&snap);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_1_MIN);
    assert(fake_env.last_settings_state.autolock_index == (uint8_t)SETTINGS_AUTOLOCK_1_MIN);

    freertos_stub_set_tick(1250U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_3_MIN);
    Settings_SnapshotRead(&snap);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_3_MIN);
    assert(fake_env.last_settings_state.autolock_index == (uint8_t)SETTINGS_AUTOLOCK_3_MIN);

    freertos_stub_set_tick(1400U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_5_MIN);
    Settings_SnapshotRead(&snap);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_5_MIN);
    assert(fake_env.last_settings_state.autolock_index == (uint8_t)SETTINGS_AUTOLOCK_5_MIN);
    assert(lock_env_log_count() == 0U);

    /* 满 500 ms 后合并为单条 SETTINGS 日志，同时后台停稳保存落盘。 */
    freertos_stub_set_tick(1900U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(lock_env_log_count() == 1U);
    assert(strcmp(lock_env_log_tag(0U), "SETTINGS") == 0);
    assert(lock_env_log_level(0U) == SERVICE_LOG_LEVEL_INFO);
    assert(strstr(lock_env_log_text(0U), "Auto-Lock") != NULL);
    assert(strstr(lock_env_log_text(0U), "5 min") != NULL);
    assert_all_logs_within_limit();

    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.write_syncs == 1U);

    /* 模拟断电重启后，Auto-Lock 5 min 应自动恢复到快照与视图。 */
    reboot_keeping_media();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_5_MIN);
    assert(fake_env.last_settings_state.autolock_index == (uint8_t)SETTINGS_AUTOLOCK_5_MIN);
}

/**
 * @brief 验证 Off 档位以及 Boot / Lock 期间永不推进自动锁屏；解锁进入 Main 后才从零开始计时。
 */
static void test_autolock_off_and_screen_gating(void)
{
    reset_media_and_env();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);

    /* 默认 Off：在 Main 静置 10 分钟绝不锁屏。 */
    freertos_stub_set_tick(1000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    freertos_stub_set_tick(601000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_MAIN);

    /* 设为 1m 后切到 Boot 与 Lock 静置 10 分钟，均不触发锁屏。 */
    freertos_stub_set_tick(602000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_1_MIN);

    fake_env.screen_state = SERVICE_GUI_SCREEN_BOOT;
    freertos_stub_set_tick(900000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);

    fake_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    freertos_stub_set_tick(1200000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);

    /* 解锁进入 Main：从 1201000 ms 起重新计 60 s，绝不刚解锁就立即回锁。 */
    fake_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    freertos_stub_set_tick(1201000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);

    freertos_stub_set_tick(1260999U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_MAIN);

    freertos_stub_set_tick(1261000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 1U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(fake_env.playback_cmd_count == 0U);
}

/**
 * @brief 验证 1m/3m/5m 三档精确超时、任意有效触摸重置倒计时、到期冲刷未存修改且绝不停止播放。
 */
static void test_autolock_tiers_touch_reset_and_flush(void)
{
    reset_media_and_env();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    /* 1m（60000 ms）：第 50 s 发生触摸按下/滑动 -> 清零重置 -> 第 109.999 s 仍不锁，第 110 s 锁屏。 */
    freertos_stub_set_tick(1000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_1_MIN);

    freertos_stub_set_tick(51000U);
    fake_env.touch_activity_count++;
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);

    freertos_stub_set_tick(65000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);

    freertos_stub_set_tick(110999U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);

    /* 制造一笔尚未落盘的修改状态（后台尚未步进），核对到期时唤醒后台并平滑锁屏。 */
    lock_env_log_reset();
    fake_env.bg_wake_calls = 0U;
    freertos_stub_set_tick(111000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 1U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(fake_env.bg_wake_calls >= 1U);
    assert(fake_env.playback_cmd_count == 0U);
    assert(lock_env_log_count() == 1U);
    assert(strcmp(lock_env_log_tag(0U), "SETTINGS") == 0);
    assert(strstr(lock_env_log_text(0U), "Auto-lock") != NULL);
    assert_all_logs_within_limit();

    /* 后台随即完成落盘。 */
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.write_syncs == 1U);

    /* 3m（180000 ms）：解锁切到 3m，核对 179999 ms 不锁、180000 ms 锁屏。 */
    fake_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    freertos_stub_set_tick(200000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_3_MIN);

    freertos_stub_set_tick(379999U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 1U);

    freertos_stub_set_tick(380000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 2U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(fake_env.playback_cmd_count == 0U);

    /* 5m（300000 ms）：解锁切到 5m，核对 299999 ms 不锁、300000 ms 锁屏。 */
    fake_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    freertos_stub_set_tick(500000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_5_MIN);

    freertos_stub_set_tick(799999U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 2U);

    freertos_stub_set_tick(800000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 3U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(fake_env.playback_cmd_count == 0U);
}

/**
 * @brief 验证 Custom Keys 三行前后循环遍历全部 7 种动作、停稳合并日志与跨重启持久化。
 */
static void test_custom_keys_cycling_coalesced_log_and_persistence(void)
{
    static const Settings_KeyActionTypeDef expected_forward[SETTINGS_KEY_ACTION_COUNT] = {
        SETTINGS_KEY_ACTION_LOCK_SCREEN,
        SETTINGS_KEY_ACTION_PLAY_PAUSE,
        SETTINGS_KEY_ACTION_NEXT_TRACK,
        SETTINGS_KEY_ACTION_PREV_TRACK,
        SETTINGS_KEY_ACTION_VOLUME_UP,
        SETTINGS_KEY_ACTION_VOLUME_DOWN,
        SETTINGS_KEY_ACTION_NONE
    };
    Settings_SnapshotTypeDef snap;
    uint32_t i;

    reset_media_and_env();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    lock_env_log_reset();

    /* Key 1 默认 Lock Screen，点左箭头向后环绕到 None。 */
    freertos_stub_set_tick(1000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_PREV, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.KeyBindings[0] == SETTINGS_KEY_ACTION_NONE);
    assert(fake_env.last_settings_state.key_actions[0] == (uint8_t)SETTINGS_KEY_ACTION_NONE);

    /* Key 1 连点右箭头遍历全部 7 种动作并最终停在 None。 */
    for (i = 0U; i < SETTINGS_KEY_ACTION_COUNT; i++)
    {
        freertos_stub_set_tick(1020U + (i * 20U));
        run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 0U);
        Settings_SnapshotRead(&snap);
        assert(snap.KeyBindings[0] == expected_forward[i]);
        assert(fake_env.last_settings_state.key_actions[0] == (uint8_t)expected_forward[i]);
    }

    /* Key 2 连续快点 3 次（Play/Pause -> Next -> Prev -> Volume +）。 */
    freertos_stub_set_tick(1200U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 1U);
    freertos_stub_set_tick(1250U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 1U);
    freertos_stub_set_tick(1300U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 1U);

    /* Key 3 先向后切再向前切回原值 Next Track（净变化为 0）。 */
    freertos_stub_set_tick(1320U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 2U);
    freertos_stub_set_tick(1340U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_PREV, 2U);

    /* 越界键槽下标忽略。 */
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 3U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_PREV, 99U);

    /* 停稳前不刷屏。 */
    assert(lock_env_log_count() == 0U);

    /* 满 500 ms：只输出 Key 1（None）与 Key 2（Volume +）两条汇总日志，Key 3 净变化 0 不记。 */
    freertos_stub_set_tick(1900U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(lock_env_log_count() == 2U);
    assert(strcmp(lock_env_log_tag(0U), "SETTINGS") == 0);
    assert(strstr(lock_env_log_text(0U), "Key 1") != NULL);
    assert(strstr(lock_env_log_text(0U), "None") != NULL);
    assert(strstr(lock_env_log_text(1U), "Key 2") != NULL);
    assert(strstr(lock_env_log_text(1U), "Volume +") != NULL);
    assert_all_logs_within_limit();

    /* 后台落盘并模拟断电重启，验证三键绑定完整恢复。 */
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.write_syncs == 1U);

    reboot_keeping_media();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.KeyBindings[0] == SETTINGS_KEY_ACTION_NONE);
    assert(snap.KeyBindings[1] == SETTINGS_KEY_ACTION_VOLUME_UP);
    assert(snap.KeyBindings[2] == SETTINGS_KEY_ACTION_NEXT_TRACK);
    assert(fake_env.last_settings_state.key_actions[0] == (uint8_t)SETTINGS_KEY_ACTION_NONE);
    assert(fake_env.last_settings_state.key_actions[1] == (uint8_t)SETTINGS_KEY_ACTION_VOLUME_UP);
    assert(fake_env.last_settings_state.key_actions[2] == (uint8_t)SETTINGS_KEY_ACTION_NEXT_TRACK);
}

/**
 * @brief 验证 Settings_KeyPress 参数校验、队列满保护，以及 Boot 期忽略并清空按键不延迟回放。
 */
static void test_key_press_validation_queue_and_boot_ignore(void)
{
    Settings_SnapshotTypeDef snap;
    uint32_t i;

    reset_media_and_env();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);

    /* 非法键号拒绝。 */
    assert(Settings_KeyPress((Settings_KeyIdTypeDef)SETTINGS_CUSTOM_KEY_COUNT) == SERVICE_INVALID_PARAM);
    assert(Settings_KeyPress((Settings_KeyIdTypeDef)99U) == SERVICE_INVALID_PARAM);

    /* 处于 Boot 期时连续投递直至队满，随后 gui_step 应全部吞掉忽略且不记日志。 */
    fake_env.screen_state = SERVICE_GUI_SCREEN_BOOT;
    lock_env_log_reset();
    for (i = 0U; i < 8U; i++)
    {
        assert(Settings_KeyPress((Settings_KeyIdTypeDef)(i % SETTINGS_CUSTOM_KEY_COUNT)) == SERVICE_OK);
    }
    assert(Settings_KeyPress(SETTINGS_KEY_1) == SERVICE_BUSY);

    freertos_stub_set_tick(2000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);
    assert(fake_env.playback_cmd_count == 0U);
    assert(lock_env_log_count() == 0U);

    /* 启动结束切到 Lock / Main 后，Boot 期按键绝不延迟补发。 */
    fake_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    freertos_stub_set_tick(5500U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    fake_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    freertos_stub_set_tick(6500U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == SETTINGS_VOLUME_DEFAULT);
    assert(fake_env.lock_calls == 0U);
    assert(fake_env.playback_cmd_count == 0U);
}

/**
 * @brief 将指定键槽通过公开 UI 步进输入循环切到目标动作枚举。
 * @param[in] key_index 键槽下标（0..2）。
 * @param[in] target 目标动作枚举。
 */
static void rebind_key_to(uint8_t key_index, Settings_KeyActionTypeDef target)
{
    Settings_SnapshotTypeDef snap;
    uint32_t guard = 0U;

    Settings_SnapshotRead(&snap);
    while (snap.KeyBindings[key_index] != target)
    {
        run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, key_index);
        Settings_SnapshotRead(&snap);
        guard++;
        assert(guard <= SETTINGS_KEY_ACTION_COUNT);
    }
}

/**
 * @brief 验证 Main 下全部 7 种按键动作、按键重置自动锁屏计时、以及按锁屏键立即冲刷待存修改。
 */
static void test_key_dispatch_in_main_all_actions_and_flush(void)
{
    Settings_SnapshotTypeDef snap;

    reset_media_and_env();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    /* 1m 自动锁屏开启：第 50 s 按绑定为 None 的 Key 3 重置倒计时。 */
    freertos_stub_set_tick(1000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_1_MIN);
    rebind_key_to(2U, SETTINGS_KEY_ACTION_NONE);
    freertos_stub_set_tick(2000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    lock_env_log_reset();

    freertos_stub_set_tick(51000U);
    assert(Settings_KeyPress(SETTINGS_KEY_3) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);
    assert(fake_env.playback_cmd_count == 0U);
    assert(lock_env_log_count() == 1U);
    assert(strstr(lock_env_log_text(0U), "Key 3") != NULL);
    assert(strstr(lock_env_log_text(0U), "None") != NULL);
    assert(strstr(lock_env_log_text(0U), "locked=0") != NULL);

    /* 原 61 s 已过但不应锁屏；新 51 s + 60 s = 111 s 前保持在 Main。 */
    freertos_stub_set_tick(70000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 0U);

    /* 测试 Play/Pause、Next、Prev 经 playback_command_send 下发且 Seq == 0U。 */
    freertos_stub_set_tick(71000U);
    rebind_key_to(1U, SETTINGS_KEY_ACTION_PLAY_PAUSE);
    rebind_key_to(2U, SETTINGS_KEY_ACTION_NEXT_TRACK);
    assert(Settings_KeyPress(SETTINGS_KEY_2) == SERVICE_OK);
    assert(Settings_KeyPress(SETTINGS_KEY_3) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.playback_cmd_count == 2U);
    assert(fake_env.playback_cmds[0].Kind == PLAYBACK_COMMAND_TOGGLE);
    assert(fake_env.playback_cmds[0].Seq == 0U);
    assert(fake_env.playback_cmds[1].Kind == PLAYBACK_COMMAND_NEXT);
    assert(fake_env.playback_cmds[1].Seq == 0U);

    rebind_key_to(2U, SETTINGS_KEY_ACTION_PREV_TRACK);
    assert(Settings_KeyPress(SETTINGS_KEY_3) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.playback_cmd_count == 3U);
    assert(fake_env.playback_cmds[2].Kind == PLAYBACK_COMMAND_PREV);
    assert(fake_env.playback_cmds[2].Seq == 0U);

    /* 测试 Volume + / - 步长 5、0..100 夹紧。 */
    rebind_key_to(1U, SETTINGS_KEY_ACTION_VOLUME_UP);
    rebind_key_to(2U, SETTINGS_KEY_ACTION_VOLUME_DOWN);
    freertos_stub_set_tick(72000U);
    assert(Settings_KeyPress(SETTINGS_KEY_2) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 65U);

    assert(Settings_KeyPress(SETTINGS_KEY_3) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 60U);

    /* 切到 Music 页（settings_visible = false），改一次音量后仅过 100 ms（未满 500 ms 停稳窗口）即按 Key 1 锁屏：
     * 必须立即冲刷保存，不等待停稳窗口，且不发任何停止播放命令。 */
    freertos_stub_set_tick(73000U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    fake_env.settings_visible = false;
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    fake_flash.write_syncs = 0U;

    freertos_stub_set_tick(74000U);
    assert(Settings_KeyPress(SETTINGS_KEY_2) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 65U);
    assert(run_bg_until_wait() == 500U); /* 停稳窗口内尚未落盘。 */
    assert(fake_flash.write_syncs == 0U);

    lock_env_log_reset();
    freertos_stub_set_tick(74100U);
    assert(Settings_KeyPress(SETTINGS_KEY_1) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(fake_env.lock_calls == 1U);
    assert(fake_env.playback_cmd_count == 3U); /* 锁屏绝不停止或暂停播放。 */
    assert(lock_env_log_count() == 1U);
    assert(strstr(lock_env_log_text(0U), "Key 1") != NULL);
    assert(strstr(lock_env_log_text(0U), "Lock Screen") != NULL);
    assert(strstr(lock_env_log_text(0U), "locked=0") != NULL);

    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.write_syncs == 1U); /* 未满 500 ms 已因锁屏立即落盘！ */
    assert(lock_env_log_count() == 2U);
    assert(strstr(lock_env_log_text(1U), "Saved slot") != NULL);
    assert_all_logs_within_limit();
}

/**
 * @brief 验证 Lock 锁屏态下盲操：再按锁屏键绝不误解锁；播放控制与音量调节直接生效并复用停稳保存与日志。
 */
static void test_key_dispatch_in_lock_blind_control_and_stay_locked(void)
{
    Settings_SnapshotTypeDef snap;
    uint32_t i;

    reset_media_and_env();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    /* 默认绑定：Key 1 = Lock Screen, Key 2 = Play/Pause, Key 3 = Next Track。进入 Lock 屏。 */
    fake_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    fake_env.settings_visible = false;
    lock_env_log_reset();

    /* 已在 Lock 屏再次按 Key 1（Lock Screen）：保持锁屏、绝不误解锁。 */
    freertos_stub_set_tick(10000U);
    assert(Settings_KeyPress(SETTINGS_KEY_1) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(fake_env.lock_calls == 0U);
    assert(fake_env.playback_cmd_count == 0U);
    assert(lock_env_log_count() == 1U);
    assert(strstr(lock_env_log_text(0U), "Key 1") != NULL);
    assert(strstr(lock_env_log_text(0U), "Lock Screen") != NULL);
    assert(strstr(lock_env_log_text(0U), "locked=1") != NULL);

    /* 锁屏下盲操 Key 2（Play/Pause）与 Key 3（Next Track）直接下发播放命令且带 locked=1 日志。 */
    lock_env_log_reset();
    freertos_stub_set_tick(10100U);
    assert(Settings_KeyPress(SETTINGS_KEY_2) == SERVICE_OK);
    assert(Settings_KeyPress(SETTINGS_KEY_3) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(fake_env.playback_cmd_count == 2U);
    assert(fake_env.playback_cmds[0].Kind == PLAYBACK_COMMAND_TOGGLE);
    assert(fake_env.playback_cmds[0].Seq == 0U);
    assert(fake_env.playback_cmds[1].Kind == PLAYBACK_COMMAND_NEXT);
    assert(fake_env.playback_cmds[1].Seq == 0U);
    assert(lock_env_log_count() == 2U);
    assert(strstr(lock_env_log_text(0U), "locked=1") != NULL);
    assert(strstr(lock_env_log_text(1U), "locked=1") != NULL);

    /* 播放命令 FIFO 满时记录 WARN 日志且不崩溃。 */
    lock_env_log_reset();
    fake_env.next_playback_status = PLAYBACK_QUEUE_FULL;
    assert(Settings_KeyPress(SETTINGS_KEY_2) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(lock_env_log_count() == 1U);
    assert(lock_env_log_level(0U) == SERVICE_LOG_LEVEL_WARN);
    assert(strstr(lock_env_log_text(0U), "dropped") != NULL);
    assert(strstr(lock_env_log_text(0U), "locked=1") != NULL);
    fake_env.next_playback_status = PLAYBACK_OK;

    /* 解锁改绑 Key 1 = Prev, Key 2 = Vol+, Key 3 = Vol- 并回到 Lock 测试盲操调音量（含 0/100 夹紧与 500 ms 停稳落盘）。 */
    fake_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    fake_env.settings_visible = true;
    freertos_stub_set_tick(11000U);
    rebind_key_to(0U, SETTINGS_KEY_ACTION_PREV_TRACK);
    rebind_key_to(1U, SETTINGS_KEY_ACTION_VOLUME_UP);
    rebind_key_to(2U, SETTINGS_KEY_ACTION_VOLUME_DOWN);
    freertos_stub_set_tick(12000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    fake_flash.write_syncs = 0U;

    fake_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    fake_env.settings_visible = false;
    lock_env_log_reset();

    /* 锁屏按 Key 1（Previous Track）。 */
    freertos_stub_set_tick(13000U);
    assert(Settings_KeyPress(SETTINGS_KEY_1) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.playback_cmd_count == 3U);
    assert(fake_env.playback_cmds[2].Kind == PLAYBACK_COMMAND_PREV);
    assert(fake_env.playback_cmds[2].Seq == 0U);

    /* 锁屏连按 9 次 Key 2（Volume +）：60 -> 100 夹紧，快照与视图立即同步，停稳 500 ms 后合并保存与单条音量日志。 */
    lock_env_log_reset();
    for (i = 0U; i < 9U; i++)
    {
        freertos_stub_set_tick(14000U + (i * 20U));
        assert(Settings_KeyPress(SETTINGS_KEY_2) == SERVICE_OK);
        run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    }
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 100U);
    assert(fake_env.last_settings_state.volume_percent == 100U);
    assert(fake_flash.write_syncs == 0U);

    /* 满 500 ms 停稳窗口：输出合并后的 Volume -> 100% 日志并后台落盘。 */
    freertos_stub_set_tick(14700U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.write_syncs == 1U);
    {
        bool found_vol_100 = false;

        for (i = 0U; i < lock_env_log_count(); i++)
        {
            if (strstr(lock_env_log_text(i), "Volume -> 100%") != NULL)
            {
                found_vol_100 = true;
            }
        }
        assert(found_vol_100);
    }

    /* 锁屏连按 22 次 Key 3（Volume -）：100 -> 0 夹紧。 */
    for (i = 0U; i < 22U; i++)
    {
        freertos_stub_set_tick(15000U + (i * 10U));
        assert(Settings_KeyPress(SETTINGS_KEY_3) == SERVICE_OK);
        run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    }
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 0U);
    assert(fake_env.last_settings_state.volume_percent == 0U);
    assert_all_logs_within_limit();
}

/**
 * @brief 验证机内盘延迟就绪前修改的 Auto-Lock 与 Key 绑定不会被盘上旧记录覆盖，以及同帧多键顺序更新锁屏态。
 */
static void test_early_edit_merge_and_same_tick_multi_key(void)
{
    Settings_SnapshotTypeDef snap;

    /* 先在盘上保存一套基准配置（AutoLock=5m, Key1=None, Key2=Volume+, Key3=Volume-）。 */
    reset_media_and_env();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    freertos_stub_set_tick(1000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_5_MIN);
    rebind_key_to(0U, SETTINGS_KEY_ACTION_NONE);
    rebind_key_to(1U, SETTINGS_KEY_ACTION_VOLUME_UP);
    rebind_key_to(2U, SETTINGS_KEY_ACTION_VOLUME_DOWN);
    freertos_stub_set_tick(2000U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);

    /* 模拟重启且机内盘延迟挂载：用户提前改 AutoLock=1m 与 Key 1=Lock Screen（循环一步 None -> Lock Screen）。 */
    reboot_keeping_media();
    fake_flash.mounted = false;
    freertos_stub_set_tick(1000U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    freertos_stub_set_tick(1200U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_1_MIN);
    rebind_key_to(0U, SETTINGS_KEY_ACTION_PREV_TRACK);

    /* 机内盘稍后挂载并探测：保留用户早改的 AutoLock=1m 与 Key 1=Prev，补齐未改动的 Key 2=Vol+ 与 Key 3=Vol-。 */
    fake_flash.mounted = true;
    fake_flash.volume_seq++;
    freertos_stub_set_tick(2000U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    Settings_SnapshotRead(&snap);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_1_MIN);
    assert(snap.KeyBindings[0] == SETTINGS_KEY_ACTION_PREV_TRACK);
    assert(snap.KeyBindings[1] == SETTINGS_KEY_ACTION_VOLUME_UP);
    assert(snap.KeyBindings[2] == SETTINGS_KEY_ACTION_VOLUME_DOWN);

    /* 同帧连续按下 Key 1（先改回 Lock Screen 并停稳日志）与 Key 2（Volume +）：第 1 键锁屏（locked=0），第 2 键随即在 locked=1 下生效。 */
    rebind_key_to(0U, SETTINGS_KEY_ACTION_LOCK_SCREEN);
    freertos_stub_set_tick(2600U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    lock_env_log_reset();
    freertos_stub_set_tick(3000U);
    assert(Settings_KeyPress(SETTINGS_KEY_1) == SERVICE_OK);
    assert(Settings_KeyPress(SETTINGS_KEY_2) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 65U);
    assert(lock_env_log_count() == 2U);
    assert(strstr(lock_env_log_text(0U), "locked=0") != NULL);
    assert(strstr(lock_env_log_text(1U), "locked=1") != NULL);
}

/**
 * @brief 回归：切屏动画在途导致 Service_GUI_LockScreen() 返回 SERVICE_BUSY 时挂起待锁标记并在动画结束后自动平滑回锁屏。
 * @note  覆盖按键锁屏挂起重试、自动锁屏挂起重试、自动锁屏挂起期间用户活动取消，以及非 BUSY 失败及时清挂起。
 */
static void test_lock_screen_busy_pending_retries_after_transition(void)
{
    /* 情形 1：解锁淡出期间（SERVICE_BUSY）按 Key 1 锁屏，先冲刷待存修改，随后持续重试直至切屏结束自动回锁。 */
    reset_media_and_env();
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    freertos_stub_set_tick(1000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 制造一笔待存修改。 */
    assert(run_bg_until_wait() == 500U);
    fake_flash.write_syncs = 0U;

    lock_env_log_reset();
    fake_env.next_lock_status = SERVICE_BUSY;
    freertos_stub_set_tick(1100U);
    assert(Settings_KeyPress(SETTINGS_KEY_1) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 1U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_MAIN);
    assert(lock_env_log_count() == 0U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.write_syncs == 1U);

    /* 过渡动画仍在进行的两圈：自动重试但无日志刷屏。 */
    lock_env_log_reset();
    freertos_stub_set_tick(1120U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    freertos_stub_set_tick(1140U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 3U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_MAIN);
    assert(lock_env_log_count() == 0U);

    /* 过渡动画结束：下一圈自动重试成功切回 Lock，仅输出一条按键锁屏日志，之后不再重复调用。 */
    fake_env.next_lock_status = SERVICE_OK;
    freertos_stub_set_tick(1160U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 4U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(lock_env_log_count() == 1U);
    assert(strstr(lock_env_log_text(0U), "Key 1 -> Lock Screen (locked=0)") != NULL);

    freertos_stub_set_tick(1180U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 4U);

    /* 情形 2：自动锁屏到期遇 SERVICE_BUSY 时同样挂起并在切屏结束后完成锁屏。 */
    fake_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    freertos_stub_set_tick(2000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_1_MIN);
    freertos_stub_set_tick(3000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);

    lock_env_log_reset();
    fake_env.lock_calls = 0U;
    fake_env.next_lock_status = SERVICE_BUSY;
    freertos_stub_set_tick(62000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 1U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_MAIN);
    assert(lock_env_log_count() == 0U);

    fake_env.next_lock_status = SERVICE_OK;
    freertos_stub_set_tick(62020U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 2U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(lock_env_log_count() == 1U);
    assert(strstr(lock_env_log_text(0U), "Auto-lock -> Lock (1 min)") != NULL);

    /* 情形 3：自动锁屏挂起期间若用户触摸唤醒，取消自动锁屏挂起；非 BUSY 失败则清除挂起不无限重试。 */
    fake_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    freertos_stub_set_tick(70000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    fake_env.lock_calls = 0U;
    fake_env.next_lock_status = SERVICE_BUSY;
    freertos_stub_set_tick(130000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 1U);

    fake_env.touch_activity_count++;
    fake_env.next_lock_status = SERVICE_OK;
    freertos_stub_set_tick(130020U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 1U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_MAIN);

    fake_env.lock_calls = 0U;
    fake_env.next_lock_status = SERVICE_NOT_READY;
    assert(Settings_KeyPress(SETTINGS_KEY_1) == SERVICE_OK);
    freertos_stub_set_tick(131000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 1U);

    fake_env.next_lock_status = SERVICE_OK;
    freertos_stub_set_tick(131020U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(fake_env.lock_calls == 1U);
    assert(fake_env.screen_state == SERVICE_GUI_SCREEN_MAIN);
    assert_all_logs_within_limit();
}

/**
 * @brief 运行自动锁屏与自定义按键分发测试套件。
 * @return 全部断言通过返回 0。
 */
int main(void)
{
    test_autolock_selection_coalesced_log_and_persistence();
    test_autolock_off_and_screen_gating();
    test_autolock_tiers_touch_reset_and_flush();
    test_custom_keys_cycling_coalesced_log_and_persistence();
    test_key_press_validation_queue_and_boot_ignore();
    test_key_dispatch_in_main_all_actions_and_flush();
    test_key_dispatch_in_lock_blind_control_and_stay_locked();
    test_early_edit_merge_and_same_tick_multi_key();
    test_lock_screen_busy_pending_retries_after_transition();
    puts("set_keys_tests: all tests passed");
    return 0;
}
