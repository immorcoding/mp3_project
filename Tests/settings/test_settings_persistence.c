/**
  ******************************************************************************
  * @file    test_settings_persistence.c
  * @brief   Settings 双槽持久化、异步启动追平、停稳合并、离页冲刷与无盘降级主机测试（#253）。
  *
  * @details
  *          只经公开生命周期与快照接缝（settings_boot_init / gui_settings_init /
  *          gui_settings_step / gui_settings_toggle_appearance / settings_background_step /
  *          Settings_SnapshotRead）验证行为，并使用两个独立的假 FreeRTOS 任务句柄
  *          驱动 GUI 与后台（触发真实的 ui_cell 调试单写者断言）。底层以跨模拟重启
  *          保留字节的假机内盘、假卷状态、假 GUI Service 与独立二进制记录构造器替换
  *          外部依赖（不复用被测编解码函数，避免同义反复）。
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
#define FAKE_MAX_BG_STEPS        (128U)

/** @brief 假 Flash 卷上的单个文件条目（跨模拟重启保留字节）。 */
typedef struct
{
    bool exists;
    char path[32];
    uint8_t data[FAKE_FLASH_MAX_BYTES];
    uint32_t size;
} FakeFlashFileTypeDef;

/** @brief 假 Flash 打开句柄槽。 */
typedef struct
{
    bool in_use;
    uint32_t token;
    uint32_t file_index;
    uint32_t pos;
    bool writable;
    uint32_t volume_seq;
} FakeFlashHandleTypeDef;

/** @brief 可脚本化的文件接口故障注入配置。 */
typedef struct
{
    uint32_t busy_open_read;
    uint32_t busy_open_rw;
    uint32_t busy_open_create;
    uint32_t error_open_rw;
    uint32_t busy_read;
    uint32_t busy_seek;
    uint32_t busy_write;
    uint32_t busy_sync;
    uint32_t busy_close;
    Service_StatusTypeDef fail_write_status;
    bool fail_write_short;
    uint32_t short_write_bytes;
    Service_StatusTypeDef fail_sync_status;
    Service_StatusTypeDef fail_read_status;
} FakeFlashFaultsTypeDef;

/** @brief 跨重启保留的假机内盘介质状态。 */
typedef struct
{
    FakeFlashFileTypeDef files[FAKE_FLASH_MAX_FILES];
    FakeFlashHandleTypeDef handles[FAKE_FLASH_MAX_HANDLES];
    FakeFlashFaultsTypeDef faults;
    uint32_t next_token;
    bool flash_mounted;
    uint32_t flash_seq;
    uint32_t calls_this_step;
    uint32_t max_calls_per_step;
    uint32_t max_concurrent_handles;
    uint32_t total_fs_calls;
    uint32_t open_rw_calls;
    uint32_t open_create_calls;
    uint32_t remove_calls;
    uint32_t rename_calls;
    uint32_t total_write_syncs;
} FakeFlashMediaTypeDef;

/** @brief 假 GUI Service、后台唤醒与双任务句柄观测状态。 */
typedef struct
{
    uint32_t theme_apply_calls;
    uint8_t last_theme_id;
    Service_StatusTypeDef next_theme_status;
    uint32_t settings_apply_calls;
    Service_GUI_SettingsStateTypeDef last_settings_state;
    bool settings_visible;
    uint32_t wake_calls;
    TaskHandle_t task_gui;
    TaskHandle_t task_bg;
} FakeEnvTypeDef;

static FakeFlashMediaTypeDef fake_flash;
static FakeEnvTypeDef fake_env;
static SemaphoreHandle_t ui_cell_mutex_handle;

/**
 * @brief 统计当前未关闭的假 Flash 文件句柄数。
 * @return 正在占用的句柄槽数量。
 */
static uint32_t fake_flash_open_handle_count(void)
{
    uint32_t count = 0U;
    uint32_t i;

    for (i = 0U; i < FAKE_FLASH_MAX_HANDLES; i++)
    {
        if (fake_flash.handles[i].in_use)
        {
            count++;
        }
    }

    return count;
}

/**
 * @brief 按路径查找假 Flash 文件槽。
 * @param[in] path 相对路径。
 * @param[out] out_index 命中时返回文件槽下标。
 * @retval true 找到同名文件。
 * @retval false 不存在。
 */
static bool fake_flash_find_file(const char *path, uint32_t *out_index)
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
 * @brief 在假机内盘直接写入或覆盖指定文件的原始字节（供构造正常/损坏/短写介质）。
 * @param[in] path 相对文件名（如 "SETTINGA.DAT"）。
 * @param[in] bytes 原始字节数组。
 * @param[in] size 字节数（不超过 FAKE_FLASH_MAX_BYTES）。
 */
static void fake_flash_seed_file(const char *path, const uint8_t *bytes, uint32_t size)
{
    uint32_t idx = 0U;
    uint32_t i;

    assert(size <= FAKE_FLASH_MAX_BYTES);
    if (!fake_flash_find_file(path, &idx))
    {
        for (i = 0U; i < FAKE_FLASH_MAX_FILES; i++)
        {
            if (!fake_flash.files[i].exists)
            {
                idx = i;
                fake_flash.files[i].exists = true;
                (void)snprintf(fake_flash.files[i].path, sizeof(fake_flash.files[i].path), "%s", path);
                break;
            }
        }
        assert(i < FAKE_FLASH_MAX_FILES);
    }

    (void)memset(fake_flash.files[idx].data, 0, sizeof(fake_flash.files[idx].data));
    if ((bytes != NULL) && (size > 0U))
    {
        (void)memcpy(fake_flash.files[idx].data, bytes, size);
    }
    fake_flash.files[idx].size = size;
}

/**
 * @brief 校验相对路径遵守 Filesystem Service 契约：禁带盘符、反斜杠或前导/尾随斜杠。
 * @param[in] path 待检路径。
 * @return 合法返回 true。
 */
static bool fake_flash_path_valid(const char *path)
{
    size_t len;

    if ((path == NULL) || (path[0] == '\0'))
    {
        return false;
    }

    len = strlen(path);
    if ((path[0] == '/') || (path[len - 1U] == '/'))
    {
        return false;
    }

    if ((strchr(path, ':') != NULL) || (strchr(path, '\\') != NULL))
    {
        return false;
    }

    return true;
}

/**
 * @brief 清空假 Flash 介质全部字节与统计。
 */
static void fake_flash_wipe(void)
{
    (void)memset(&fake_flash, 0, sizeof(fake_flash));
    fake_flash.next_token = 1U;
}

/**
 * @brief 清空所有故障注入脚本。
 */
static void fake_flash_clear_faults(void)
{
    (void)memset(&fake_flash.faults, 0, sizeof(fake_flash.faults));
}

/**
 * @brief 复位运行时 RAM（保留假 Flash 文件字节，模拟掉电重启）并执行 boot_init + gui_init。
 */
static void reboot_keep_flash(void)
{
    uint32_t i;

    for (i = 0U; i < FAKE_FLASH_MAX_HANDLES; i++)
    {
        fake_flash.handles[i].in_use = false;
    }
    fake_flash_clear_faults();
    fake_flash.calls_this_step = 0U;
    fake_flash.max_calls_per_step = 0U;
    fake_flash.max_concurrent_handles = 0U;
    fake_flash.total_fs_calls = 0U;
    fake_flash.open_rw_calls = 0U;
    fake_flash.open_create_calls = 0U;
    fake_flash.remove_calls = 0U;
    fake_flash.rename_calls = 0U;
    fake_flash.total_write_syncs = 0U;

    freertos_stub_reset();
    lock_env_log_reset();
    (void)memset(&fake_env, 0, sizeof(fake_env));
    fake_env.last_theme_id = 0xFFU;
    fake_env.next_theme_status = SERVICE_OK;
    fake_env.settings_visible = false;
    fake_env.task_gui = freertos_stub_task_create();
    fake_env.task_bg = freertos_stub_task_create();
    assert((fake_env.task_gui != NULL) && (fake_env.task_bg != NULL));

    settings_boot_init();
    if (ui_cell_mutex_handle == NULL)
    {
        /* boot_init 创建的第 1 个锁是 settings_store 锁，第 2 个（若有）是 ui_cell 全局短锁。 */
        ui_cell_mutex_handle = freertos_stub_last_created_semaphore();
    }

    freertos_stub_set_current_task(fake_env.task_gui);
    gui_settings_init();
}

/**
 * @brief 设定假 Flash 卷的挂载状态并递增卷序号。
 * @param[in] mounted true 表示卷就绪，false 表示卷消失/未挂载。
 */
static void fake_flash_set_mounted(bool mounted)
{
    uint32_t i;

    fake_flash.flash_mounted = mounted;
    fake_flash.flash_seq++;
    if (!mounted)
    {
        for (i = 0U; i < FAKE_FLASH_MAX_HANDLES; i++)
        {
            fake_flash.handles[i].in_use = false;
        }
    }
}

/**
 * @brief 记一次文件调用并校验单步预算。
 */
static void fake_flash_note_call(void)
{
    fake_flash.calls_this_step++;
    fake_flash.total_fs_calls++;
    if (fake_flash.calls_this_step > fake_flash.max_calls_per_step)
    {
        fake_flash.max_calls_per_step = fake_flash.calls_this_step;
    }
}

/**
 * @brief volume_status 替身：返回假 Flash 卷状态。
 * @param[in] volume 卷编号。
 * @return 当前假卷状态。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    Volume_StatusTypeDef status = {false, 0U};

    if (volume == VOLUME_ID_FLASH)
    {
        status.Mounted = fake_flash.flash_mounted;
        status.Sequence = fake_flash.flash_seq;
    }

    return status;
}

/**
 * @brief background_task_wake 替身：记录后台唤醒次数。
 */
void background_task_wake(void)
{
    fake_env.wake_calls++;
}

/**
 * @brief Service_GUI_ThemeApply 替身：记录主题号并返回脚本状态。
 * @param[in] id Service GUI 主题号。
 * @return 当前设定的返回状态。
 */
Service_StatusTypeDef Service_GUI_ThemeApply(uint8_t id)
{
    fake_env.theme_apply_calls++;
    fake_env.last_theme_id = id;
    return fake_env.next_theme_status;
}

/**
 * @brief Service_GUI_SettingsApply 替身：记录最新视图参数。
 * @param[in] state 视图参数。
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
 * @brief Service_GUI_IsSettingsVisible 替身：返回脚本化的 Settings 页可见状态。
 * @return 当前是否停在主界面 Settings 页。
 */
bool Service_GUI_IsSettingsVisible(void)
{
    return fake_env.settings_visible;
}

/**
 * @brief Service_GUI_SettingsAboutApply 最小桩（About 行为验证位于 test_settings_about.c）。
 * @param[in] about About 显示参数。
 * @return SERVICE_OK。
 */
Service_StatusTypeDef Service_GUI_SettingsAboutApply(const Service_GUI_SettingsAboutTypeDef *about)
{
    (void)about;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_IsTouchAvailable 最小桩。
 * @return true。
 */
bool Service_GUI_IsTouchAvailable(void)
{
    return true;
}

/**
 * @brief Service_GUI_IsTrackFontCjkReady 最小桩。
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
 * @brief playback_command_send 最小替身：本套件专注持久化，不测按键播放分发。
 * @param[in] command 播放命令。
 * @return PLAYBACK_OK。
 */
Playback_StatusTypeDef playback_command_send(const Playback_CommandTypeDef *command)
{
    (void)command;
    return PLAYBACK_OK;
}

/**
 * @brief foreground_task_wake 最小桩。
 */
void foreground_task_wake(void)
{
}

/**
 * @brief volume_event_capacity 最小桩。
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
 * @brief Platform_Temp_Read 最小桩。
 * @param[out] temperature_mC 未使用。
 * @return PLATFORM_TEMP_ERROR。
 */
Platform_StatusTypeDef Platform_Temp_Read(int32_t *temperature_mC)
{
    (void)temperature_mC;
    return PLATFORM_TEMP_ERROR;
}

/**
 * @brief Service_Filesystem_OpenFile 替身：精确复现 Flash 路径规则、2 槽上限、BUSY 注入与状态映射。
 * @param[in] volume 逻辑卷（仅接受 FLASH）。
 * @param[in] path 相对文件名。
 * @param[in] mode 打开方式。
 * @param[out] file 成功时返回句柄。
 * @return 与生产一致的 Service_StatusTypeDef。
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

    fake_flash_note_call();
    assert(volume == SERVICE_FILESYSTEM_VOLUME_FLASH);
    assert(file != NULL);
    assert(fake_flash_path_valid(path));

    if (!fake_flash.flash_mounted)
    {
        return SERVICE_NOT_READY;
    }

    if ((mode == SERVICE_FILESYSTEM_FILE_MODE_READ) && (fake_flash.faults.busy_open_read > 0U))
    {
        fake_flash.faults.busy_open_read--;
        return SERVICE_BUSY;
    }
    if ((mode == SERVICE_FILESYSTEM_FILE_MODE_READ_WRITE) && (fake_flash.faults.busy_open_rw > 0U))
    {
        fake_flash.faults.busy_open_rw--;
        return SERVICE_BUSY;
    }
    if ((mode == SERVICE_FILESYSTEM_FILE_MODE_CREATE_NEW) && (fake_flash.faults.busy_open_create > 0U))
    {
        fake_flash.faults.busy_open_create--;
        return SERVICE_BUSY;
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

    found = fake_flash_find_file(path, &file_idx);

    if (mode == SERVICE_FILESYSTEM_FILE_MODE_READ)
    {
        if (!found)
        {
            return SERVICE_ERROR;
        }
    }
    else if (mode == SERVICE_FILESYSTEM_FILE_MODE_READ_WRITE)
    {
        fake_flash.open_rw_calls++;
        if (fake_flash.faults.error_open_rw > 0U)
        {
            fake_flash.faults.error_open_rw--;
            return SERVICE_ERROR;
        }
        if (!found)
        {
            return SERVICE_ERROR;
        }
    }
    else if (mode == SERVICE_FILESYSTEM_FILE_MODE_CREATE_NEW)
    {
        fake_flash.open_create_calls++;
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
    fake_flash.handles[slot].volume_seq = fake_flash.flash_seq;
    file->Token = fake_flash.handles[slot].token;

    if (fake_flash_open_handle_count() > fake_flash.max_concurrent_handles)
    {
        fake_flash.max_concurrent_handles = fake_flash_open_handle_count();
    }

    return SERVICE_OK;
}

/**
 * @brief 按句柄查找假打开槽。
 * @param[in] file 文件句柄。
 * @return 有效槽指针，失效返回 NULL。
 */
static FakeFlashHandleTypeDef *fake_flash_lookup_handle(Service_Filesystem_FileHandleTypeDef file)
{
    uint32_t i;

    if ((file.Token == 0U) || !fake_flash.flash_mounted)
    {
        return NULL;
    }

    for (i = 0U; i < FAKE_FLASH_MAX_HANDLES; i++)
    {
        if (fake_flash.handles[i].in_use &&
            (fake_flash.handles[i].token == file.Token) &&
            (fake_flash.handles[i].volume_seq == fake_flash.flash_seq))
        {
            return &fake_flash.handles[i];
        }
    }

    return NULL;
}

/**
 * @brief Service_Filesystem_ReadFile 替身。
 * @param[in] file 文件句柄。
 * @param[out] buffer 接收缓冲。
 * @param[in] requested 请求字节数。
 * @param[out] transferred 实际读取字节数。
 * @return 读取状态。
 */
Service_StatusTypeDef Service_Filesystem_ReadFile(
    Service_Filesystem_FileHandleTypeDef file,
    void *buffer,
    uint32_t requested,
    uint32_t *transferred)
{
    FakeFlashHandleTypeDef *h;
    FakeFlashFileTypeDef *f;
    uint32_t avail;
    uint32_t to_copy;

    fake_flash_note_call();
    assert(transferred != NULL);
    *transferred = 0U;
    h = fake_flash_lookup_handle(file);
    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (fake_flash.faults.busy_read > 0U)
    {
        fake_flash.faults.busy_read--;
        return SERVICE_BUSY;
    }
    if (fake_flash.faults.fail_read_status != SERVICE_OK)
    {
        const Service_StatusTypeDef err = fake_flash.faults.fail_read_status;

        fake_flash.faults.fail_read_status = SERVICE_OK;
        return err;
    }

    f = &fake_flash.files[h->file_index];
    avail = (h->pos < f->size) ? (f->size - h->pos) : 0U;
    to_copy = (requested < avail) ? requested : avail;
    if (to_copy > 0U)
    {
        (void)memcpy(buffer, &f->data[h->pos], to_copy);
        h->pos += to_copy;
    }
    *transferred = to_copy;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_WriteFile 替身。
 * @param[in] file 文件句柄。
 * @param[in] buffer 输入数据。
 * @param[in] requested 请求写入字节数。
 * @param[out] transferred 实际写入字节数。
 * @return 写入状态。
 */
Service_StatusTypeDef Service_Filesystem_WriteFile(
    Service_Filesystem_FileHandleTypeDef file,
    const void *buffer,
    uint32_t requested,
    uint32_t *transferred)
{
    FakeFlashHandleTypeDef *h;
    FakeFlashFileTypeDef *f;
    uint32_t write_len = requested;

    fake_flash_note_call();
    assert(transferred != NULL);
    *transferred = 0U;
    h = fake_flash_lookup_handle(file);
    if ((h == NULL) || !h->writable)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (fake_flash.faults.busy_write > 0U)
    {
        fake_flash.faults.busy_write--;
        return SERVICE_BUSY;
    }
    if (fake_flash.faults.fail_write_status != SERVICE_OK)
    {
        const Service_StatusTypeDef err = fake_flash.faults.fail_write_status;

        fake_flash.faults.fail_write_status = SERVICE_OK;
        return err;
    }

    f = &fake_flash.files[h->file_index];
    if (fake_flash.faults.fail_write_short)
    {
        fake_flash.faults.fail_write_short = false;
        write_len = (fake_flash.faults.short_write_bytes < requested)
                        ? fake_flash.faults.short_write_bytes
                        : requested;
    }
    if ((h->pos + write_len) > FAKE_FLASH_MAX_BYTES)
    {
        return SERVICE_NO_SPACE;
    }

    if (write_len > 0U)
    {
        (void)memcpy(&f->data[h->pos], buffer, write_len);
        h->pos += write_len;
        if (h->pos > f->size)
        {
            f->size = h->pos;
        }
    }
    *transferred = write_len;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_SeekFile 替身。
 * @param[in] file 文件句柄。
 * @param[in] offset 目标偏移。
 * @return 定位状态。
 */
Service_StatusTypeDef Service_Filesystem_SeekFile(
    Service_Filesystem_FileHandleTypeDef file,
    uint64_t offset)
{
    FakeFlashHandleTypeDef *h;

    fake_flash_note_call();
    h = fake_flash_lookup_handle(file);
    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (fake_flash.faults.busy_seek > 0U)
    {
        fake_flash.faults.busy_seek--;
        return SERVICE_BUSY;
    }
    if (offset > FAKE_FLASH_MAX_BYTES)
    {
        return SERVICE_INVALID_PARAM;
    }

    h->pos = (uint32_t)offset;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_SyncFile 替身。
 * @param[in] file 文件句柄。
 * @return 同步状态。
 */
Service_StatusTypeDef Service_Filesystem_SyncFile(Service_Filesystem_FileHandleTypeDef file)
{
    FakeFlashHandleTypeDef *h;

    fake_flash_note_call();
    h = fake_flash_lookup_handle(file);
    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (fake_flash.faults.busy_sync > 0U)
    {
        fake_flash.faults.busy_sync--;
        return SERVICE_BUSY;
    }
    if (fake_flash.faults.fail_sync_status != SERVICE_OK)
    {
        const Service_StatusTypeDef err = fake_flash.faults.fail_sync_status;

        fake_flash.faults.fail_sync_status = SERVICE_OK;
        return err;
    }

    fake_flash.total_write_syncs++;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_CloseFile 替身。
 * @param[in] file 文件句柄。
 * @return 关闭状态。
 */
Service_StatusTypeDef Service_Filesystem_CloseFile(Service_Filesystem_FileHandleTypeDef file)
{
    FakeFlashHandleTypeDef *h;

    fake_flash_note_call();
    h = fake_flash_lookup_handle(file);
    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (fake_flash.faults.busy_close > 0U)
    {
        fake_flash.faults.busy_close--;
        return SERVICE_BUSY;
    }

    h->in_use = false;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_RemoveFile 替身：断言日常覆写绝不走删文件慢路径。
 * @param[in] volume 逻辑卷。
 * @param[in] path 路径。
 * @return SERVICE_ERROR。
 */
Service_StatusTypeDef Service_Filesystem_RemoveFile(
    Service_Filesystem_VolumeTypeDef volume,
    const char *path)
{
    (void)volume;
    (void)path;
    fake_flash_note_call();
    fake_flash.remove_calls++;
    return SERVICE_ERROR;
}

/**
 * @brief Service_Filesystem_RenameFile 替身：断言日常覆写绝不走改名慢路径。
 * @param[in] volume 逻辑卷。
 * @param[in] old_path 旧路径。
 * @param[in] new_path 新路径。
 * @return SERVICE_ERROR。
 */
Service_StatusTypeDef Service_Filesystem_RenameFile(
    Service_Filesystem_VolumeTypeDef volume,
    const char *old_path,
    const char *new_path)
{
    (void)volume;
    (void)old_path;
    (void)new_path;
    fake_flash_note_call();
    fake_flash.rename_calls++;
    return SERVICE_ERROR;
}

/**
 * @brief 切换到后台任务句柄推进单步 settings_background_step，并断言每步至多 1 次文件调用、至多 1 句柄。
 * @return settings_background_step 返回的等待毫秒数。
 */
static uint32_t run_one_bg_step(void)
{
    uint32_t wait_ms;

    freertos_stub_set_current_task(fake_env.task_bg);
    fake_flash.calls_this_step = 0U;
    wait_ms = settings_background_step();
    assert(fake_flash.calls_this_step <= 1U);
    assert(fake_flash_open_handle_count() <= 1U);
    return wait_ms;
}

/**
 * @brief 切换到 GUI 任务句柄执行一次 gui_settings_step。
 * @param[in] input 输入指针，可为 NULL。
 */
static void run_gui_step(const Service_GUI_InputTypeDef *input)
{
    freertos_stub_set_current_task(fake_env.task_gui);
    gui_settings_step(input);
}

/**
 * @brief 连续推进后台单步直到不再返回 0（进入等待或空闲），并驱动一次 GUI 消费。
 * @return 最后一步返回的等待毫秒数。
 */
static uint32_t drain_bg_immediate(void)
{
    uint32_t step;
    uint32_t wait_ms = BACKGROUND_WAIT_FOREVER;

    for (step = 0U; step < FAKE_MAX_BG_STEPS; step++)
    {
        wait_ms = run_one_bg_step();
        if (wait_ms != 0U)
        {
            break;
        }
    }
    assert(step < FAKE_MAX_BG_STEPS);
    run_gui_step(NULL);
    return wait_ms;
}

/**
 * @brief 发送一次 GUI 输入并推进 gui_settings_step。
 * @param[in] command 输入命令。
 * @param[in] param 参数。
 */
static void send_gui_input(Service_GUI_InputCommandTypeDef command, uint16_t param)
{
    Service_GUI_InputTypeDef input;

    input.command = command;
    input.param = param;
    run_gui_step(&input);
}

/**
 * @brief 从日志桩查找是否包含指定等级与子串的 SETTINGS 日志。
 * @param[in] level 期望日志等级。
 * @param[in] needle 子串。
 * @return 命中返回 true。
 */
static bool has_settings_log(Service_Log_LevelTypeDef level, const char *needle)
{
    uint32_t i;

    for (i = 0U; i < lock_env_log_count(); i++)
    {
        if ((strcmp(lock_env_log_tag(i), "SETTINGS") == 0) &&
            (lock_env_log_level(i) == (uint32_t)level) &&
            (strstr(lock_env_log_text(i), needle) != NULL))
        {
            return true;
        }
    }

    return false;
}

/**
 * @brief 统计日志桩中指定等级的 SETTINGS 日志条数。
 * @param[in] level 日志等级。
 * @return 条数。
 */
static uint32_t count_settings_logs(Service_Log_LevelTypeDef level)
{
    uint32_t count = 0U;
    uint32_t i;

    for (i = 0U; i < lock_env_log_count(); i++)
    {
        if ((strcmp(lock_env_log_tag(i), "SETTINGS") == 0) &&
            (lock_env_log_level(i) == (uint32_t)level))
        {
            count++;
        }
    }

    return count;
}

/**
 * @brief 独立小端 64 位读取。
 * @param[in] p 8 字节指针。
 * @return 小端 64 位无符号整数。
 */
static uint64_t read_le64(const uint8_t *p)
{
    uint64_t v = 0ULL;
    uint32_t i;

    for (i = 0U; i < 8U; i++)
    {
        v |= ((uint64_t)p[i]) << (8U * i);
    }

    return v;
}

/**
 * @brief 独立标准 IEEE 802.3 CRC32（不调用被测模块内部函数）。
 * @param[in] data 字节数组。
 * @param[in] len 长度。
 * @return CRC32 值。
 */
static uint32_t independent_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFU;
    size_t i;
    uint32_t b;

    for (i = 0U; i < len; i++)
    {
        crc ^= (uint32_t)data[i];
        for (b = 0U; b < 8U; b++)
        {
            crc = ((crc & 1U) != 0U) ? ((crc >> 1U) ^ 0xEDB88320U) : (crc >> 1U);
        }
    }

    return crc ^ 0xFFFFFFFFU;
}

/**
 * @brief 独立构造一条 32 字节二进制设置记录（可自由写入越界字段或篡改魔数/版本并算合法 CRC）。
 * @param[out] out 32 字节输出缓冲。
 * @param[in] magic 魔数（正常为 0x5445534D）。
 * @param[in] version 版本号（正常为 1）。
 * @param[in] gen 代数。
 * @param[in] appearance 外观字节。
 * @param[in] volume 音量字节。
 * @param[in] autolock 自动锁屏字节。
 * @param[in] k0 Key 1 动作字节。
 * @param[in] k1 Key 2 动作字节。
 * @param[in] k2 Key 3 动作字节。
 */
static void build_raw_record(
    uint8_t out[32],
    uint32_t magic,
    uint16_t version,
    uint64_t gen,
    uint8_t appearance,
    uint8_t volume,
    uint8_t autolock,
    uint8_t k0,
    uint8_t k1,
    uint8_t k2)
{
    uint32_t crc;
    uint32_t i;

    (void)memset(out, 0, 32U);
    out[0] = (uint8_t)(magic & 0xFFU);
    out[1] = (uint8_t)((magic >> 8U) & 0xFFU);
    out[2] = (uint8_t)((magic >> 16U) & 0xFFU);
    out[3] = (uint8_t)((magic >> 24U) & 0xFFU);
    out[4] = (uint8_t)(version & 0xFFU);
    out[5] = (uint8_t)((version >> 8U) & 0xFFU);
    for (i = 0U; i < 8U; i++)
    {
        out[8U + i] = (uint8_t)((gen >> (8U * i)) & 0xFFULL);
    }
    out[16] = appearance;
    out[17] = volume;
    out[18] = autolock;
    out[19] = k0;
    out[20] = k1;
    out[21] = k2;

    crc = independent_crc32(out, 28U);
    out[28] = (uint8_t)(crc & 0xFFU);
    out[29] = (uint8_t)((crc >> 8U) & 0xFFU);
    out[30] = (uint8_t)((crc >> 16U) & 0xFFU);
    out[31] = (uint8_t)((crc >> 24U) & 0xFFU);
}

/**
 * @brief 切片 1：空盘静默默认、首次修改建 A 槽、后续交替写 B/A 且原位覆写（不删不改名）、重启恢复最新槽。
 */
static void test_blank_flash_create_alternating_ab_and_reboot_recovery(void)
{
    Settings_SnapshotTypeDef snap;
    uint32_t idx_a = 0U;
    uint32_t idx_b = 0U;

    fake_flash_wipe();
    fake_flash_set_mounted(true);
    reboot_keep_flash();
    freertos_stub_set_tick(1000U);

    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash_open_handle_count() == 0U);
    assert(!fake_flash_find_file("SETTINGA.DAT", &idx_a));
    assert(!fake_flash_find_file("SETTINGB.DAT", &idx_b));
    assert(fake_env.last_settings_state.session_only == false);
    assert(has_settings_log(SERVICE_LOG_LEVEL_INFO, "default"));

    /* 第 1 次修改：外观 Default + 音量 70%，等满 500 ms 落盘到 A 槽（gen=1）。 */
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_DEFAULT);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 6U);
    assert(fake_env.wake_calls >= 1U);
    assert(drain_bg_immediate() == 500U);
    assert(!fake_flash_find_file("SETTINGA.DAT", &idx_a));

    freertos_stub_set_tick(1500U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash_open_handle_count() == 0U);
    assert(fake_flash_find_file("SETTINGA.DAT", &idx_a));
    assert(!fake_flash_find_file("SETTINGB.DAT", &idx_b));
    assert(fake_flash.files[idx_a].size == 32U);
    assert(read_le64(&fake_flash.files[idx_a].data[8]) == 1ULL);
    assert(fake_flash.open_create_calls == 1U);
    assert(fake_flash.remove_calls == 0U);
    assert(fake_flash.rename_calls == 0U);
    assert(has_settings_log(SERVICE_LOG_LEVEL_INFO, "slot A"));

    /* 第 2 次修改：音量 80%，等满 500 ms 交替写 B 槽（gen=2）。 */
    freertos_stub_set_tick(2000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 7U);
    freertos_stub_set_tick(2500U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash_find_file("SETTINGB.DAT", &idx_b));
    assert(read_le64(&fake_flash.files[idx_a].data[8]) == 1ULL);
    assert(read_le64(&fake_flash.files[idx_b].data[8]) == 2ULL);
    assert(fake_flash.open_create_calls == 2U);
    assert(has_settings_log(SERVICE_LOG_LEVEL_INFO, "slot B"));

    /* 第 3 次修改：外观回 Solid，等满 500 ms 原位覆写较旧的 A 槽（gen=3），走 READ_WRITE。 */
    freertos_stub_set_tick(3000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_SOLID);
    freertos_stub_set_tick(3500U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(read_le64(&fake_flash.files[idx_a].data[8]) == 3ULL);
    assert(read_le64(&fake_flash.files[idx_b].data[8]) == 2ULL);
    assert(fake_flash.open_create_calls == 2U);
    assert(fake_flash.open_rw_calls >= 3U);
    assert(fake_flash.remove_calls == 0U);
    assert(fake_flash.rename_calls == 0U);
    assert(fake_flash.max_calls_per_step <= 1U);
    assert(fake_flash.max_concurrent_handles <= 1U);

    /* 模拟重启：先默认，后台探测后恢复 A 槽 gen=3（Solid / 80%）。 */
    reboot_keep_flash();
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 60U);

    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 80U);
    assert(fake_env.last_settings_state.volume_percent == 80U);
    assert(fake_env.last_settings_state.session_only == false);
    assert(has_settings_log(SERVICE_LOG_LEVEL_INFO, "slot A"));
    assert(has_settings_log(SERVICE_LOG_LEVEL_INFO, "gen=3"));
}

/**
 * @brief 切片 2A：单槽撕裂/短写/CRC 损坏时回退另一完好槽，且下次保存定向覆写修复坏槽。
 */
static void test_torn_short_crc_corrupt_falls_back_to_valid_slot_and_repairs(void)
{
    Settings_SnapshotTypeDef snap;
    uint8_t rec_a[32];
    uint8_t rec_b[32];
    uint32_t idx_a = 0U;
    uint32_t idx_b = 0U;

    /* 情形 1：A 槽完好（gen=2, Default, 45%, 3m），B 槽仅写了 12 字节（断电短写）。 */
    fake_flash_wipe();
    fake_flash_set_mounted(true);
    build_raw_record(rec_a, 0x5445534DU, 1U, 2ULL, 1U, 45U, 2U, 3U, 4U, 5U);
    build_raw_record(rec_b, 0x5445534DU, 1U, 3ULL, 0U, 90U, 0U, 0U, 1U, 2U);
    fake_flash_seed_file("SETTINGA.DAT", rec_a, 32U);
    fake_flash_seed_file("SETTINGB.DAT", rec_b, 12U);

    reboot_keep_flash();
    freertos_stub_set_tick(1000U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);

    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 45U);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_3_MIN);
    assert(snap.KeyBindings[0] == SETTINGS_KEY_ACTION_PREV_TRACK);
    assert(snap.KeyBindings[1] == SETTINGS_KEY_ACTION_VOLUME_UP);
    assert(snap.KeyBindings[2] == SETTINGS_KEY_ACTION_VOLUME_DOWN);
    assert(fake_env.last_settings_state.session_only == false);

    /* 下次修改应定向修复已损坏的 B 槽（gen=3），保留完好的 A 槽（gen=2）不动。 */
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 50% */
    freertos_stub_set_tick(1500U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash_find_file("SETTINGA.DAT", &idx_a));
    assert(fake_flash_find_file("SETTINGB.DAT", &idx_b));
    assert(read_le64(&fake_flash.files[idx_a].data[8]) == 2ULL);
    assert(read_le64(&fake_flash.files[idx_b].data[8]) == 3ULL);
    assert(fake_flash.files[idx_b].size == 32U);

    /* 情形 2：A 槽 CRC 比特翻转，B 槽完好（gen=3, 50%），重启自动选用 B 槽。 */
    fake_flash.files[idx_a].data[17] ^= 0x01U;
    reboot_keep_flash();
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 50U);
    assert(has_settings_log(SERVICE_LOG_LEVEL_INFO, "slot B"));
    assert(has_settings_log(SERVICE_LOG_LEVEL_INFO, "gen=3"));
}

/**
 * @brief 切片 2B：合法 CRC32 但字段越界（音量 > 100、枚举超界、保留字节非零、代数 0、魔数/版本错）一律拒绝采纳。
 */
static void test_valid_crc_with_out_of_range_fields_rejected(void)
{
    uint8_t valid_a[32];
    uint8_t bad_b[32];
    uint32_t case_idx;

    build_raw_record(valid_a, 0x5445534DU, 1U, 2ULL, 1U, 40U, 1U, 0U, 1U, 2U);

    for (case_idx = 0U; case_idx < 8U; case_idx++)
    {
        Settings_SnapshotTypeDef snap;

        fake_flash_wipe();
        fake_flash_set_mounted(true);
        fake_flash_seed_file("SETTINGA.DAT", valid_a, 32U);

        /* 每个 bad_b 都带更高代数（gen=9）和重新计算的合法 CRC32，但含单个非法字段。 */
        build_raw_record(bad_b, 0x5445534DU, 1U, 9ULL, 0U, 85U, 0U, 0U, 1U, 2U);
        switch (case_idx)
        {
            case 0U: /* 音量越界 101 */
                build_raw_record(bad_b, 0x5445534DU, 1U, 9ULL, 0U, 101U, 0U, 0U, 1U, 2U);
                break;
            case 1U: /* 外观枚举越界 2 */
                build_raw_record(bad_b, 0x5445534DU, 1U, 9ULL, 2U, 85U, 0U, 0U, 1U, 2U);
                break;
            case 2U: /* 自动锁屏枚举越界 4 */
                build_raw_record(bad_b, 0x5445534DU, 1U, 9ULL, 0U, 85U, 4U, 0U, 1U, 2U);
                break;
            case 3U: /* 按键动作枚举越界 7 */
                build_raw_record(bad_b, 0x5445534DU, 1U, 9ULL, 0U, 85U, 0U, 0U, 1U, 7U);
                break;
            case 4U: /* 代数为 0 */
                build_raw_record(bad_b, 0x5445534DU, 1U, 0ULL, 0U, 85U, 0U, 0U, 1U, 2U);
                break;
            case 5U: /* 魔数错误 */
                build_raw_record(bad_b, 0x12345678U, 1U, 9ULL, 0U, 85U, 0U, 0U, 1U, 2U);
                break;
            case 6U: /* 版本号错误 */
                build_raw_record(bad_b, 0x5445534DU, 2U, 9ULL, 0U, 85U, 0U, 0U, 1U, 2U);
                break;
            case 7U: /* 保留字节非零但 CRC32 合法 */
            default:
            {
                uint32_t crc;

                bad_b[22] = 0x5AU;
                crc = independent_crc32(bad_b, 28U);
                bad_b[28] = (uint8_t)(crc & 0xFFU);
                bad_b[29] = (uint8_t)((crc >> 8U) & 0xFFU);
                bad_b[30] = (uint8_t)((crc >> 16U) & 0xFFU);
                bad_b[31] = (uint8_t)((crc >> 24U) & 0xFFU);
                break;
            }
        }
        fake_flash_seed_file("SETTINGB.DAT", bad_b, 32U);

        reboot_keep_flash();
        assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);

        /* 必须拒绝更高代数但字段非法的 B 槽，回退采用完好 A 槽（Default, 40%）。 */
        Settings_SnapshotRead(&snap);
        assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
        assert(snap.VolumePercent == 40U);
        assert(snap.AutoLock == SETTINGS_AUTOLOCK_1_MIN);
    }
}

/**
 * @brief 切片 2C：双槽均损时回退默认值、输出一条 SETTINGS WARN 日志，并在下次用户修改时覆盖修复。
 */
static void test_double_corrupt_warns_falls_back_and_self_heals(void)
{
    Settings_SnapshotTypeDef snap;
    uint8_t bad_a[32];
    uint8_t bad_b[32];

    fake_flash_wipe();
    fake_flash_set_mounted(true);
    build_raw_record(bad_a, 0x5445534DU, 1U, 4ULL, 1U, 80U, 0U, 0U, 1U, 2U);
    bad_a[31] ^= 0xFFU; /* CRC 损坏 */
    build_raw_record(bad_b, 0x5445534DU, 1U, 5ULL, 1U, 105U, 0U, 0U, 1U, 2U); /* 合法 CRC + 音量越界 */
    fake_flash_seed_file("SETTINGA.DAT", bad_a, 32U);
    fake_flash_seed_file("SETTINGB.DAT", bad_b, 32U);

    reboot_keep_flash();
    freertos_stub_set_tick(1000U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);

    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 60U);
    assert(fake_env.last_settings_state.session_only == false);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 1U);
    assert(has_settings_log(SERVICE_LOG_LEVEL_WARN, "corrupt"));

    /* 下次用户修改应自动原位覆盖修复 A 槽（gen=1），重启后准确恢复。 */
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 8U); /* 90% */
    freertos_stub_set_tick(1500U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.open_create_calls == 0U);
    assert(fake_flash.open_rw_calls >= 1U);

    reboot_keep_flash();
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 90U);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 0U);
}

/**
 * @brief 切片 3：读写各阶段遇 SERVICE_BUSY 均延后 10 ms 重试，不当文件错误、不降级、不漏句柄。
 */
static void test_service_busy_retries_deferred_without_error_or_handle_leak(void)
{
    Settings_SnapshotTypeDef snap;
    uint8_t rec_a[32];
    uint32_t busy_steps = 0U;
    uint32_t step;

    fake_flash_wipe();
    fake_flash_set_mounted(true);
    build_raw_record(rec_a, 0x5445534DU, 1U, 1ULL, 1U, 55U, 0U, 0U, 1U, 2U);
    fake_flash_seed_file("SETTINGA.DAT", rec_a, 32U);

    reboot_keep_flash();
    freertos_stub_set_tick(1000U);
    fake_flash.faults.busy_open_read = 2U;
    fake_flash.faults.busy_read = 1U;
    fake_flash.faults.busy_close = 1U;

    for (step = 0U; step < FAKE_MAX_BG_STEPS; step++)
    {
        const uint32_t wait_ms = run_one_bg_step();

        if (wait_ms == 10U)
        {
            busy_steps++;
            freertos_stub_set_tick(xTaskGetTickCount() + 10U);
            continue;
        }
        if (wait_ms == BACKGROUND_WAIT_FOREVER)
        {
            break;
        }
    }
    assert(step < FAKE_MAX_BG_STEPS);
    assert(busy_steps == 4U);
    run_gui_step(NULL);
    assert(fake_flash_open_handle_count() == 0U);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 55U);

    /* 保存阶段在每个可能耗时的调用上都注入 SERVICE_BUSY：先写 B 槽（CREATE_NEW），再覆写 A 槽（READ_WRITE + SEEK）。 */
    freertos_stub_set_tick(2000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 60% */
    freertos_stub_set_tick(2500U);
    fake_flash.faults.busy_open_rw = 1U;
    fake_flash.faults.busy_open_create = 1U;
    fake_flash.faults.busy_write = 1U;
    fake_flash.faults.busy_sync = 1U;
    fake_flash.faults.busy_close = 1U;

    busy_steps = 0U;
    for (step = 0U; step < FAKE_MAX_BG_STEPS; step++)
    {
        const uint32_t wait_ms = run_one_bg_step();

        if (wait_ms == 10U)
        {
            busy_steps++;
            freertos_stub_set_tick(xTaskGetTickCount() + 10U);
            continue;
        }
        if (wait_ms == BACKGROUND_WAIT_FOREVER)
        {
            break;
        }
    }
    assert(step < FAKE_MAX_BG_STEPS);
    assert(busy_steps == 5U);
    run_gui_step(NULL);
    assert(fake_flash_open_handle_count() == 0U);
    assert(fake_env.last_settings_state.session_only == false);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 0U);

    /* 覆写已有 A 槽时测试 SEEK 的 SERVICE_BUSY 重试。 */
    freertos_stub_set_tick(4000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 65% */
    freertos_stub_set_tick(4500U);
    fake_flash.faults.busy_seek = 2U;

    busy_steps = 0U;
    for (step = 0U; step < FAKE_MAX_BG_STEPS; step++)
    {
        const uint32_t wait_ms = run_one_bg_step();

        if (wait_ms == 10U)
        {
            busy_steps++;
            freertos_stub_set_tick(xTaskGetTickCount() + 10U);
            continue;
        }
        if (wait_ms == BACKGROUND_WAIT_FOREVER)
        {
            break;
        }
    }
    assert(step < FAKE_MAX_BG_STEPS);
    assert(busy_steps == 2U);
    assert(fake_flash_open_handle_count() == 0U);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 0U);
}

/**
 * @brief 切片 4A：机内盘在 Boot 期就绪且 ThemeApply 返回 BUSY 时，待 Boot 结束自动重试追平外观。
 */
static void test_boot_busy_theme_catchup_retries_automatically(void)
{
    Settings_SnapshotTypeDef snap;
    uint8_t rec_a[32];

    fake_flash_wipe();
    fake_flash_set_mounted(true);
    build_raw_record(rec_a, 0x5445534DU, 1U, 3ULL, 1U, 75U, 2U, 3U, 4U, 5U);
    fake_flash_seed_file("SETTINGA.DAT", rec_a, 32U);

    reboot_keep_flash();
    fake_env.next_theme_status = SERVICE_BUSY; /* 模拟 Boot 期共享画布尚未结束 */

    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);

    /* Boot 期间：非外观项（75%、3m、按键）已就绪，外观仍保持 Solid 等待重试。 */
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 75U);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_3_MIN);
    assert(fake_env.last_settings_state.volume_percent == 75U);
    assert(fake_env.last_settings_state.appearance_default == false);
    assert(fake_env.theme_apply_calls == 1U);
    assert(fake_env.last_theme_id == SERVICE_GUI_THEME_DEFAULT);

    /* Boot 尚未结束的后续几圈持续重试，不报错不破坏状态。 */
    run_gui_step(NULL);
    run_gui_step(NULL);
    assert(fake_env.theme_apply_calls == 3U);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);

    /* Boot 结束：下一圈自动追平为 Default，且之后不再无谓重复调用 ThemeApply。 */
    fake_env.next_theme_status = SERVICE_OK;
    run_gui_step(NULL);
    assert(fake_env.theme_apply_calls == 4U);
    assert(fake_env.last_theme_id == SERVICE_GUI_THEME_DEFAULT);
    assert(fake_env.last_settings_state.appearance_default == true);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);

    run_gui_step(NULL);
    assert(fake_env.theme_apply_calls == 4U);
}

/**
 * @brief 切片 4B：晚挂载前用户已手动改过某项时，仅回填未改动项、保留用户新值并写回机内盘。
 */
static void test_late_mount_preserves_early_user_edits_and_writes_back(void)
{
    Settings_SnapshotTypeDef snap;
    uint8_t rec_a[32];

    /* 情形 1：盘上存 {Default, 35%, 5m, {Prev, Vol+, Vol-}}，晚挂载前用户先改音量为 80%。 */
    fake_flash_wipe();
    build_raw_record(rec_a, 0x5445534DU, 1U, 4ULL, 1U, 35U, 3U, 3U, 4U, 5U);
    fake_flash_seed_file("SETTINGA.DAT", rec_a, 32U);

    reboot_keep_flash();
    freertos_stub_set_tick(500U);

    /* 未挂载先走一步后台：页头进入 Session only。 */
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_env.last_settings_state.session_only == true);

    /* 盘尚未就绪，用户在 t=1000 把音量调到 80%。 */
    freertos_stub_set_tick(1000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 7U); /* 80% */
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 80U);

    /* t=3000 机内盘晚挂载：回填未改动的 Default/5m/按键，保留用户 80%，并自动写回 B 槽（gen=5）。 */
    freertos_stub_set_tick(3000U);
    fake_flash_set_mounted(true);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);

    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 80U);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_5_MIN);
    assert(snap.KeyBindings[0] == SETTINGS_KEY_ACTION_PREV_TRACK);
    assert(snap.KeyBindings[1] == SETTINGS_KEY_ACTION_VOLUME_UP);
    assert(snap.KeyBindings[2] == SETTINGS_KEY_ACTION_VOLUME_DOWN);
    assert(fake_env.last_settings_state.session_only == false);
    assert(fake_flash.total_write_syncs == 1U);

    /* 模拟重启验证合并后的新值确实已持久化到盘上。 */
    reboot_keep_flash();
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 80U);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_5_MIN);
    assert(has_settings_log(SERVICE_LOG_LEVEL_INFO, "slot B"));
    assert(has_settings_log(SERVICE_LOG_LEVEL_INFO, "gen=5"));

    /* 情形 2：盘上存 {Default, 80%}，晚挂载前用户先点 Default 再改回 Solid；挂载后必须保 Solid 并回填 80%。 */
    fake_flash.flash_mounted = false;
    reboot_keep_flash();
    freertos_stub_set_tick(1000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_DEFAULT);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_SOLID);

    freertos_stub_set_tick(3000U);
    fake_flash_set_mounted(true);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 80U);
    assert(fake_flash.total_write_syncs == 1U);

    reboot_keep_flash();
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 80U);
}

/**
 * @brief 切片 5：500 ms 停稳窗口合并连续修改、横滑离页立即唤醒落盘、无修改离页不写盘、ui_cell 锁忙自动重试。
 */
static void test_settle_coalescing_leave_page_immediate_flush_and_lock_retry(void)
{
    Settings_SnapshotTypeDef snap;
    uint32_t wake_before;

    fake_flash_wipe();
    fake_flash_set_mounted(true);
    reboot_keep_flash();
    freertos_stub_set_tick(1000U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);

    /* 1. 停留在 Settings 页，200 ms 内连按 4 次音量加（60 -> 80）：窗口内不写盘，满 500 ms 仅写 1 次。 */
    fake_env.settings_visible = true;
    run_gui_step(NULL);

    freertos_stub_set_tick(2000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    freertos_stub_set_tick(2060U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    freertos_stub_set_tick(2120U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    freertos_stub_set_tick(2200U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);

    freertos_stub_set_tick(2699U);
    assert(drain_bg_immediate() == 1U);
    assert(fake_flash.total_write_syncs == 0U);

    freertos_stub_set_tick(2700U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.total_write_syncs == 1U);

    /* 2. 在 Settings 页修改音量后仅过 80 ms 横滑离页：立刻唤醒后台落盘，不等满 500 ms！ */
    freertos_stub_set_tick(4000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 85% */
    freertos_stub_set_tick(4080U);
    assert(drain_bg_immediate() == 420U);
    assert(fake_flash.total_write_syncs == 1U);

    wake_before = fake_env.wake_calls;
    fake_env.settings_visible = false;
    run_gui_step(NULL);
    assert(fake_env.wake_calls > wake_before);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.total_write_syncs == 2U);

    /* 3. 再次进出 Settings 页但不做修改：不唤醒后台、不写盘。 */
    fake_env.settings_visible = true;
    run_gui_step(NULL);
    wake_before = fake_env.wake_calls;
    fake_env.settings_visible = false;
    run_gui_step(NULL);
    assert(fake_env.wake_calls == wake_before);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.total_write_syncs == 2U);

    /* 4. ui_cell 锁忙重试：GUI 写需求格与后台读需求格各自遭遇一次锁忙后均须自动补齐，不丢修改。 */
    assert(ui_cell_mutex_handle != NULL);
    freertos_stub_set_tick(6000U);
    freertos_stub_semaphore_fail_next_takes(ui_cell_mutex_handle, 1U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 90%，本次 try_write 锁忙 */
    /* 下一圈 GUI 补发成功；再让后台读需求格锁忙一次，验证后台返回 1 ms 而非 WAIT_FOREVER。 */
    run_gui_step(NULL);
    freertos_stub_semaphore_fail_next_takes(ui_cell_mutex_handle, 1U);
    assert(run_one_bg_step() == 1U);

    freertos_stub_set_tick(6500U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.total_write_syncs == 3U);

    reboot_keep_flash();
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 90U);
}

/**
 * @brief 切片 6：无机内盘或写失败时显示 Session only、保持内存可调不报错停机，重挂后恢复持久化。
 */
static void test_unmounted_and_write_failure_session_only_degradation(void)
{
    Settings_SnapshotTypeDef snap;

    /* 1. 机内盘全程未挂载：0 次文件调用、显示 Session only、内存可自由调节外观与音量。 */
    fake_flash_wipe();
    reboot_keep_flash();
    freertos_stub_set_tick(1000U);

    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.total_fs_calls == 0U);
    assert(fake_env.last_settings_state.session_only == true);

    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_DEFAULT);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 2U); /* 30% */
    freertos_stub_set_tick(2000U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash.total_fs_calls == 0U);
    assert(fake_env.last_settings_state.session_only == true);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 30U);

    /* 2. 挂载后成功保存一笔（gen=1），随后下一次写盘发生短写故障：关闭句柄、记 1 条 WARN、进 Session only，且原完好槽不受损。 */
    freertos_stub_set_tick(3000U);
    fake_flash_set_mounted(true);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_env.last_settings_state.session_only == false);
    assert(fake_flash.total_write_syncs == 1U);

    freertos_stub_set_tick(4000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 35% */
    freertos_stub_set_tick(4500U);
    fake_flash.faults.fail_write_short = true;
    fake_flash.faults.short_write_bytes = 10U;
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash_open_handle_count() == 0U);
    assert(fake_env.last_settings_state.session_only == true);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 1U);
    assert(has_settings_log(SERVICE_LOG_LEVEL_WARN, "failed"));

    /* 降级态下继续在内存中修改：快照与视图照常生效，不重复刷屏或猛击故障盘。 */
    {
        const uint32_t fs_calls_after_fail = fake_flash.total_fs_calls;

        freertos_stub_set_tick(5000U);
        send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 40% */
        freertos_stub_set_tick(6000U);
        assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
        assert(fake_flash.total_fs_calls == fs_calls_after_fail);
        assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 1U);
        Settings_SnapshotRead(&snap);
        assert(snap.VolumePercent == 40U);
    }

    /* 3. 模拟 SyncFile 失败也会关句柄并进 Session only；但此前写坏前完好的 A 槽（Default / 30%）重启仍可恢复！ */
    reboot_keep_flash();
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 30U);

    freertos_stub_set_tick(7000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 35% */
    freertos_stub_set_tick(7500U);
    fake_flash.faults.fail_sync_status = SERVICE_TIMEOUT;
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash_open_handle_count() == 0U);
    assert(fake_env.last_settings_state.session_only == true);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 1U);

    /* 4. 卷序号跳变（重新挂载）后自动清除降级并恢复落盘。 */
    freertos_stub_set_tick(9000U);
    fake_flash_set_mounted(true);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_env.last_settings_state.session_only == false);
    assert(fake_flash.total_write_syncs >= 1U);
}

/**
 * @brief 边界补充：读取 I/O 故障降级、写盘中途卷消失释放句柄、写盘途中再改不丢新值、早改叠 Boot 忙追平。
 */
static void test_mid_op_unmount_read_error_and_edit_during_save(void)
{
    Settings_SnapshotTypeDef snap;
    uint8_t rec_a[32];

    /* 1. ReadFile 返回底层 I/O 超时：进入 Session only 并记一条 WARN，不漏句柄。 */
    fake_flash_wipe();
    fake_flash_set_mounted(true);
    build_raw_record(rec_a, 0x5445534DU, 1U, 2ULL, 1U, 70U, 0U, 0U, 1U, 2U);
    fake_flash_seed_file("SETTINGA.DAT", rec_a, 32U);

    reboot_keep_flash();
    fake_flash.faults.fail_read_status = SERVICE_TIMEOUT;
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash_open_handle_count() == 0U);
    assert(fake_env.last_settings_state.session_only == true);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 1U);

    /* 2. 早改音量叠 Boot 期 ThemeApply 忙：恢复出 Default 但等待 Boot 结束时，落盘必须写出 Default + 新音量！ */
    fake_flash_wipe();
    build_raw_record(rec_a, 0x5445534DU, 1U, 2ULL, 1U, 40U, 2U, 3U, 4U, 5U);
    fake_flash_seed_file("SETTINGA.DAT", rec_a, 32U);

    reboot_keep_flash();
    fake_env.next_theme_status = SERVICE_BUSY;
    freertos_stub_set_tick(1000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 8U); /* 90% */
    freertos_stub_set_tick(2000U);
    fake_flash_set_mounted(true);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    /* Boot 期间：外观仍为 Solid 等待重试，但盘上已写入 Default + 90%。 */
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 90U);

    fake_env.next_theme_status = SERVICE_OK;
    run_gui_step(NULL);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 90U);

    /* 3. 保存进行到一半时用户再改音量：两笔依次落盘，不丢失最新值；且写盘中途卷消失时不漏句柄。 */
    freertos_stub_set_tick(4000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN, 0U); /* 85% */
    freertos_stub_set_tick(4500U);
    assert(run_one_bg_step() == 0U); /* OPEN_RW */
    assert(fake_flash_open_handle_count() == 1U);
    assert(run_one_bg_step() == 0U); /* SEEK */
    /* 在 WRITE 之前用户又把音量改到 80%！ */
    freertos_stub_set_tick(4520U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN, 0U); /* 80% */
    /* 放行第一笔 85% 写完：返回剩余停稳时间（非 WAIT_FOREVER），待满 500 ms 再写第二笔 80%。 */
    assert(drain_bg_immediate() != BACKGROUND_WAIT_FOREVER);
    freertos_stub_set_tick(5100U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);

    reboot_keep_flash();
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 80U);

    /* 4. 写盘持句柄中途卷消失：下一步独立关句柄并转入 Session only，不漏句柄。 */
    freertos_stub_set_tick(7000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN, 0U); /* 75% */
    freertos_stub_set_tick(7500U);
    assert(run_one_bg_step() == 0U); /* OPEN_RW，已持 1 句柄 */
    assert(fake_flash_open_handle_count() == 1U);
    fake_flash_set_mounted(false);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    assert(fake_flash_open_handle_count() == 0U);
    assert(fake_env.last_settings_state.session_only == true);
}

/**
 * @brief 回归：盘上目标槽已存在且 SAVE_OPEN_RW 遇 SERVICE_ERROR 转入 SAVE_OPEN_CREATE 持续返回 SERVICE_BUSY（FR_EXIST）时必须在有限步内收敛。
 * @note  验证两条路径：① 偶发一次 READ_WRITE 错误在有限次 BUSY 重试后回退 READ_WRITE 自愈覆写成功；
 *        ② 持续 READ_WRITE 错误在有限步内收敛到 Session only 并输出单条 WARN，绝不 10 ms 死循环。
 */
static void test_existing_slot_open_rw_error_create_busy_converges(void)
{
    Settings_SnapshotTypeDef snap;
    uint8_t rec_a[32];
    uint8_t rec_b[32];
    uint32_t step;
    uint32_t wait_ms = 0U;

    /* 预置两槽均已存在：A 槽 gen=1，B 槽 gen=2，下次保存目标为较旧的 A 槽（盘上已存在）。 */
    fake_flash_wipe();
    fake_flash_set_mounted(true);
    build_raw_record(rec_a, 0x5445534DU, 1U, 1ULL, 0U, 50U, 0U, 0U, 1U, 2U);
    build_raw_record(rec_b, 0x5445534DU, 1U, 2ULL, 1U, 65U, 1U, 0U, 1U, 2U);
    fake_flash_seed_file("SETTINGA.DAT", rec_a, 32U);
    fake_flash_seed_file("SETTINGB.DAT", rec_b, 32U);

    reboot_keep_flash();
    freertos_stub_set_tick(1000U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);

    /* 情形 1：SAVE_OPEN_RW 偶发一次 SERVICE_ERROR 转入 SAVE_OPEN_CREATE，盘上已有 A 槽令 CREATE_NEW 持续返回 SERVICE_BUSY。 */
    freertos_stub_set_tick(2000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 70% */
    freertos_stub_set_tick(2500U);
    fake_flash.faults.error_open_rw = 1U;

    for (step = 0U; step < FAKE_MAX_BG_STEPS; step++)
    {
        wait_ms = run_one_bg_step();
        if (wait_ms == BACKGROUND_WAIT_FOREVER)
        {
            break;
        }
        if (wait_ms > 0U)
        {
            freertos_stub_set_tick(xTaskGetTickCount() + wait_ms);
        }
    }
    assert(step < FAKE_MAX_BG_STEPS);
    assert(wait_ms == BACKGROUND_WAIT_FOREVER);
    run_gui_step(NULL);
    assert(fake_flash_open_handle_count() == 0U);
    assert(fake_env.last_settings_state.session_only == false);
    assert(fake_flash.total_write_syncs == 1U);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 0U);

    /* 模拟重启核对自愈覆写后的 70% 已持久化。 */
    reboot_keep_flash();
    freertos_stub_set_tick(3000U);
    assert(drain_bg_immediate() == BACKGROUND_WAIT_FOREVER);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 70U);

    /* 情形 2：目标槽（B 槽）持续 READ_WRITE 返回 SERVICE_ERROR 且 CREATE_NEW 返回 SERVICE_BUSY（FR_EXIST）：
     * 必须在有限步内收敛到 Session only 并仅输出 1 条 WARN，绝不死循环。 */
    freertos_stub_set_tick(4000U);
    send_gui_input(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U); /* 75% */
    freertos_stub_set_tick(4500U);
    fake_flash.faults.error_open_rw = 16U;

    for (step = 0U; step < FAKE_MAX_BG_STEPS; step++)
    {
        wait_ms = run_one_bg_step();
        if (wait_ms == BACKGROUND_WAIT_FOREVER)
        {
            break;
        }
        if (wait_ms > 0U)
        {
            freertos_stub_set_tick(xTaskGetTickCount() + wait_ms);
        }
    }
    assert(step < FAKE_MAX_BG_STEPS);
    assert(wait_ms == BACKGROUND_WAIT_FOREVER);
    run_gui_step(NULL);
    assert(fake_flash_open_handle_count() == 0U);
    assert(fake_env.last_settings_state.session_only == true);
    assert(count_settings_logs(SERVICE_LOG_LEVEL_WARN) == 1U);
    assert(has_settings_log(SERVICE_LOG_LEVEL_WARN, "failed"));
}

/**
 * @brief 运行 Settings 持久化主机行为测试套件。
 * @return 全部断言通过返回 0。
 */
int main(void)
{
    test_blank_flash_create_alternating_ab_and_reboot_recovery();
    test_torn_short_crc_corrupt_falls_back_to_valid_slot_and_repairs();
    test_valid_crc_with_out_of_range_fields_rejected();
    test_double_corrupt_warns_falls_back_and_self_heals();
    test_service_busy_retries_deferred_without_error_or_handle_leak();
    test_boot_busy_theme_catchup_retries_automatically();
    test_late_mount_preserves_early_user_edits_and_writes_back();
    test_settle_coalescing_leave_page_immediate_flush_and_lock_retry();
    test_unmounted_and_write_failure_session_only_degradation();
    test_mid_op_unmount_read_error_and_edit_during_save();
    test_existing_slot_open_rw_error_create_busy_converges();
    puts("set_pers_tests: all tests passed");
    return 0;
}
