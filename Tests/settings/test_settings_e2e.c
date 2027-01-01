/**
  ******************************************************************************
  * @file    test_settings_e2e.c
  * @brief   Settings 01~04 全分区端到端交叉回归主机测试（#256）。
  *
  * @details
  *          仅通过公开生命周期、只读快照与按键入口（settings_boot_init /
  *          gui_settings_init / gui_settings_step / gui_settings_toggle_appearance /
  *          settings_foreground_step / settings_background_step /
  *          Settings_SnapshotRead / Settings_KeyPress）观测行为，在三个独立假
  *          FreeRTOS 任务句柄（GUI / Foreground / Background）下同时触发真实
  *          ui_cell 单写者调试断言；底层仅替换跨重启保留字节的假机内盘、假 SD/Flash
  *          卷与容量快照、假结温传感器、假 GUI Service、假播放合同与日志桩。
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
#include "APP/apps/settings/settings_foreground.h"
#include "APP/apps/settings/settings_keys.h"
#include "APP/apps/settings/settings_snapshot.h"
#include "APP/tasks/background/background_task.h"
#include "APP/tasks/background/background_task_config.h"
#include "APP/tasks/foreground/foreground_task.h"
#include "APP/tasks/foreground/foreground_task_config.h"
#include "APP/tasks/playback/playback_contract.h"
#include "APP/tasks/volume/volume_event.h"
#include "Platform/temp/platform_temp.h"
#include "Service/filesystem/filesystem_file.h"
#include "Service/filesystem/filesystem_types.h"
#include "Service/gui/gui_service.h"
#include "Service/log/log_service.h"
#include "freertos_stub.h"
#include "lock_env_stub.h"

#define E2E_FLASH_MAX_FILES     (4U)
#define E2E_FLASH_MAX_BYTES     (128U)
#define E2E_FLASH_MAX_HANDLES   (2U)
#define E2E_MAX_BG_STEPS        (128U)
#define E2E_PLAYBACK_LOG_MAX    (32U)
#define E2E_RECORD_BYTES        (32U)
#define E2E_RECORD_MAGIC_LE     (0x5445534DU)
#define E2E_RECORD_VERSION      (1U)
#define E2E_SD_CAPACITY_32G     (31914983424ULL)

/** @brief 假机内盘文件条目（跨模拟重启保留字节）。 */
typedef struct
{
    bool exists;
    char path[32];
    uint8_t data[E2E_FLASH_MAX_BYTES];
    uint32_t size;
} E2eFlashFileTypeDef;

/** @brief 假机内盘文件句柄槽。 */
typedef struct
{
    bool in_use;
    uint32_t token;
    uint32_t file_index;
    uint32_t pos;
    bool writable;
    uint32_t volume_seq;
} E2eFlashHandleTypeDef;

/** @brief 跨模拟重启保留的假机内盘状态与故障脚本。 */
typedef struct
{
    E2eFlashFileTypeDef files[E2E_FLASH_MAX_FILES];
    E2eFlashHandleTypeDef handles[E2E_FLASH_MAX_HANDLES];
    uint32_t next_token;
    bool mounted;
    uint32_t volume_seq;
    Service_StatusTypeDef fail_next_write_status;
    uint32_t write_syncs;
} E2eFlashMediaTypeDef;

/** @brief 全分区端到端测试运行环境（GUI / Foreground / Background 三任务句柄）。 */
typedef struct
{
    Volume_StatusTypeDef sd_volume;
    uint64_t sd_capacity_bytes;

    Platform_StatusTypeDef temp_status;
    int32_t temp_mC;
    uint32_t temp_read_calls;

    Service_GUI_ScreenStateTypeDef screen_state;
    bool settings_visible;
    bool touch_available;
    bool cjk_font_ready;
    uint32_t touch_activity_count;
    uint32_t lock_calls;
    uint32_t theme_apply_calls;
    uint8_t last_theme_id;
    uint32_t settings_apply_calls;
    Service_GUI_SettingsStateTypeDef last_settings_state;
    uint32_t about_apply_calls;
    Service_GUI_SettingsAboutTypeDef last_about_state;

    uint32_t fg_wake_calls;
    uint32_t bg_wake_calls;

    Playback_CommandTypeDef playback_cmds[E2E_PLAYBACK_LOG_MAX];
    uint32_t playback_cmd_count;

    TaskHandle_t task_gui;
    TaskHandle_t task_fg;
    TaskHandle_t task_bg;
} E2eEnvTypeDef;

static E2eFlashMediaTypeDef e2e_flash;
static E2eEnvTypeDef e2e_env;

/**
 * @brief 独立计算 IEEE 802.3 CRC32（不复用被测模块内部函数，防同义反复）。
 * @param[in] data 输入字节数组。
 * @param[in] length 字节数。
 * @return 32 位 CRC 校验值。
 */
static uint32_t e2e_crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = 0xFFFFFFFFU;
    size_t i;
    uint32_t bit;

    for (i = 0U; i < length; i++)
    {
        crc ^= (uint32_t)data[i];
        for (bit = 0U; bit < 8U; bit++)
        {
            crc = ((crc & 1U) != 0U) ? ((crc >> 1U) ^ 0xEDB88320U) : (crc >> 1U);
        }
    }

    return crc ^ 0xFFFFFFFFU;
}

/**
 * @brief 按规格字节布局独立拼装 32 字节持久化记录（不调用被测编解码函数）。
 * @param[out] out 32 字节输出缓冲。
 * @param[in] generation 64 位单调代数（>= 1）。
 * @param[in] snap 系统设置快照。
 */
static void e2e_build_record(
    uint8_t out[E2E_RECORD_BYTES],
    uint64_t generation,
    const Settings_SnapshotTypeDef *snap)
{
    uint32_t i;
    uint32_t crc;

    (void)memset(out, 0, E2E_RECORD_BYTES);
    out[0] = (uint8_t)(E2E_RECORD_MAGIC_LE & 0xFFU);
    out[1] = (uint8_t)((E2E_RECORD_MAGIC_LE >> 8U) & 0xFFU);
    out[2] = (uint8_t)((E2E_RECORD_MAGIC_LE >> 16U) & 0xFFU);
    out[3] = (uint8_t)((E2E_RECORD_MAGIC_LE >> 24U) & 0xFFU);
    out[4] = (uint8_t)(E2E_RECORD_VERSION & 0xFFU);
    out[5] = (uint8_t)((E2E_RECORD_VERSION >> 8U) & 0xFFU);

    for (i = 0U; i < 8U; i++)
    {
        out[8U + i] = (uint8_t)((generation >> (8U * i)) & 0xFFULL);
    }

    out[16] = (uint8_t)snap->Appearance;
    out[17] = snap->VolumePercent;
    out[18] = (uint8_t)snap->AutoLock;
    out[19] = (uint8_t)snap->KeyBindings[0];
    out[20] = (uint8_t)snap->KeyBindings[1];
    out[21] = (uint8_t)snap->KeyBindings[2];

    crc = e2e_crc32(out, 28U);
    out[28] = (uint8_t)(crc & 0xFFU);
    out[29] = (uint8_t)((crc >> 8U) & 0xFFU);
    out[30] = (uint8_t)((crc >> 16U) & 0xFFU);
    out[31] = (uint8_t)((crc >> 24U) & 0xFFU);
}

/**
 * @brief 按文件名查找假 Flash 文件槽。
 * @param[in] path 相对文件名。
 * @param[out] out_index 命中下标。
 * @retval true 找到。
 * @retval false 不存在。
 */
static bool e2e_flash_find(const char *path, uint32_t *out_index)
{
    uint32_t i;

    for (i = 0U; i < E2E_FLASH_MAX_FILES; i++)
    {
        if (e2e_flash.files[i].exists && (strcmp(e2e_flash.files[i].path, path) == 0))
        {
            *out_index = i;
            return true;
        }
    }

    return false;
}

/**
 * @brief 向假机内盘直接预置指定文件的原始字节。
 * @param[in] path 相对路径。
 * @param[in] bytes 原始字节数组。
 * @param[in] size 字节数。
 */
static void e2e_flash_seed(const char *path, const uint8_t *bytes, uint32_t size)
{
    uint32_t idx = 0U;
    uint32_t i;

    assert(size <= E2E_FLASH_MAX_BYTES);
    if (!e2e_flash_find(path, &idx))
    {
        for (i = 0U; i < E2E_FLASH_MAX_FILES; i++)
        {
            if (!e2e_flash.files[i].exists)
            {
                idx = i;
                e2e_flash.files[i].exists = true;
                (void)snprintf(e2e_flash.files[i].path, sizeof(e2e_flash.files[i].path), "%s", path);
                break;
            }
        }
        assert(i < E2E_FLASH_MAX_FILES);
    }

    (void)memset(e2e_flash.files[idx].data, 0, sizeof(e2e_flash.files[idx].data));
    (void)memcpy(e2e_flash.files[idx].data, bytes, size);
    e2e_flash.files[idx].size = size;
}

/**
 * @brief 按句柄令牌查找已打开的假 Flash 句柄。
 * @param[in] file 文件句柄。
 * @return 有效句柄槽指针，失效返回 NULL。
 */
static E2eFlashHandleTypeDef *e2e_flash_lookup(Service_Filesystem_FileHandleTypeDef file)
{
    uint32_t i;

    if ((file.Token == 0U) || !e2e_flash.mounted)
    {
        return NULL;
    }

    for (i = 0U; i < E2E_FLASH_MAX_HANDLES; i++)
    {
        if (e2e_flash.handles[i].in_use &&
            (e2e_flash.handles[i].token == file.Token) &&
            (e2e_flash.handles[i].volume_seq == e2e_flash.volume_seq))
        {
            return &e2e_flash.handles[i];
        }
    }

    return NULL;
}

/**
 * @brief 清空假机内盘介质并复位全套三任务运行环境。
 * @param[in] flash_mounted 初始 Flash 卷是否挂载。
 * @param[in] sd_mounted 初始 SD 卷是否挂载。
 */
static void e2e_reset_all(bool flash_mounted, bool sd_mounted)
{
    (void)memset(&e2e_flash, 0, sizeof(e2e_flash));
    e2e_flash.next_token = 1U;
    e2e_flash.mounted = flash_mounted;
    e2e_flash.volume_seq = flash_mounted ? 1U : 0U;

    freertos_stub_reset();
    lock_env_log_reset();
    (void)memset(&e2e_env, 0, sizeof(e2e_env));
    e2e_env.sd_volume.Mounted = sd_mounted;
    e2e_env.sd_volume.Sequence = sd_mounted ? 1U : 0U;
    e2e_env.sd_capacity_bytes = sd_mounted ? E2E_SD_CAPACITY_32G : 0ULL;
    e2e_env.temp_status = PLATFORM_OK;
    e2e_env.temp_mC = 41800;
    e2e_env.screen_state = SERVICE_GUI_SCREEN_BOOT;
    e2e_env.settings_visible = false;
    e2e_env.touch_available = true;
    e2e_env.cjk_font_ready = true;
    e2e_env.last_theme_id = 0xFFU;

    e2e_env.task_gui = freertos_stub_task_create();
    e2e_env.task_fg = freertos_stub_task_create();
    e2e_env.task_bg = freertos_stub_task_create();
    assert((e2e_env.task_gui != NULL) && (e2e_env.task_fg != NULL) && (e2e_env.task_bg != NULL));

    settings_boot_init();
    freertos_stub_set_current_task(e2e_env.task_gui);
    gui_settings_init();
}

/**
 * @brief volume_status 替身：同时提供假 SD 与假 Flash 卷状态。
 * @param[in] volume 逻辑卷编号。
 * @return 对应卷的挂载状态与序号。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    Volume_StatusTypeDef status = {false, 0U};

    if (volume == VOLUME_ID_FLASH)
    {
        status.Mounted = e2e_flash.mounted;
        status.Sequence = e2e_flash.volume_seq;
    }
    else if (volume == VOLUME_ID_SD)
    {
        status = e2e_env.sd_volume;
    }

    return status;
}

/**
 * @brief volume_event_capacity 替身：返回假 SD 容量快照。
 * @param[in] volume 逻辑卷编号。
 * @param[out] capacity_bytes 输出字节数。
 * @retval true 查询成功。
 * @retval false 参数非法。
 */
bool volume_event_capacity(Volume_IdTypeDef volume, uint64_t *capacity_bytes)
{
    if (((unsigned)volume >= (unsigned)VOLUME_ID_COUNT) || (capacity_bytes == NULL))
    {
        return false;
    }

    *capacity_bytes = (volume == VOLUME_ID_SD) ? e2e_env.sd_capacity_bytes : 0ULL;
    return true;
}

/**
 * @brief foreground_task_wake 替身：记录前台唤醒次数。
 */
void foreground_task_wake(void)
{
    e2e_env.fg_wake_calls++;
}

/**
 * @brief background_task_wake 替身：记录后台唤醒次数。
 */
void background_task_wake(void)
{
    e2e_env.bg_wake_calls++;
}

/**
 * @brief Platform_Temp_Read 替身：记录采样次数并返回脚本温度。
 * @param[out] temperature_mC 输出毫摄氏度。
 * @return 脚本设定的 Platform 状态码。
 */
Platform_StatusTypeDef Platform_Temp_Read(int32_t *temperature_mC)
{
    e2e_env.temp_read_calls++;
    if (e2e_env.temp_status == PLATFORM_OK)
    {
        *temperature_mC = e2e_env.temp_mC;
    }
    return e2e_env.temp_status;
}

/**
 * @brief Service_GUI_ThemeApply 替身：Boot 期返回 SERVICE_BUSY，其余返回 SERVICE_OK。
 * @param[in] id Service GUI 主题号。
 * @retval SERVICE_BUSY 当前仍处于 Boot 阶段。
 * @retval SERVICE_OK 应用成功。
 */
Service_StatusTypeDef Service_GUI_ThemeApply(uint8_t id)
{
    e2e_env.theme_apply_calls++;
    if (e2e_env.screen_state == SERVICE_GUI_SCREEN_BOOT)
    {
        return SERVICE_BUSY;
    }

    e2e_env.last_theme_id = id;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_SettingsApply 替身：记录最新 Settings 控件状态。
 * @param[in] state 纯显示参数。
 * @retval SERVICE_OK 已记录。
 * @retval SERVICE_INVALID_PARAM state 为空。
 */
Service_StatusTypeDef Service_GUI_SettingsApply(const Service_GUI_SettingsStateTypeDef *state)
{
    if (state == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }

    e2e_env.settings_apply_calls++;
    e2e_env.last_settings_state = *state;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_SettingsAboutApply 替身：记录最新 About 5 行文本。
 * @param[in] about 纯显示参数。
 * @retval SERVICE_OK 已记录。
 * @retval SERVICE_INVALID_PARAM about 为空。
 */
Service_StatusTypeDef Service_GUI_SettingsAboutApply(const Service_GUI_SettingsAboutTypeDef *about)
{
    if (about == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }

    e2e_env.about_apply_calls++;
    e2e_env.last_about_state = *about;
    return SERVICE_OK;
}

/**
 * @brief Service_GUI_IsSettingsVisible 替身：仅在 Main 且停在 Settings 时为真。
 * @return Settings 前台可见返回 true。
 */
bool Service_GUI_IsSettingsVisible(void)
{
    return (e2e_env.screen_state == SERVICE_GUI_SCREEN_MAIN) && e2e_env.settings_visible;
}

/**
 * @brief Service_GUI_IsTouchAvailable 替身。
 * @return 当前脚本化触摸可用状态。
 */
bool Service_GUI_IsTouchAvailable(void)
{
    return e2e_env.touch_available;
}

/**
 * @brief Service_GUI_IsTrackFontCjkReady 替身。
 * @return 当前脚本化中文字库状态。
 */
bool Service_GUI_IsTrackFontCjkReady(void)
{
    return e2e_env.cjk_font_ready;
}

/**
 * @brief Service_GUI_GetScreenState 替身。
 * @return 当前脚本化屏幕阶段。
 */
Service_GUI_ScreenStateTypeDef Service_GUI_GetScreenState(void)
{
    return e2e_env.screen_state;
}

/**
 * @brief Service_GUI_TouchActivityCount 替身。
 * @return 当前有效触摸活动计数。
 */
uint32_t Service_GUI_TouchActivityCount(void)
{
    return e2e_env.touch_activity_count;
}

/**
 * @brief Service_GUI_LockScreen 替身：与生产一致，Boot 拒绝、Lock 幂等、Main 切至 Lock。
 * @retval SERVICE_BUSY Boot 期不可锁屏。
 * @retval SERVICE_OK 已处于或切换至 Lock。
 */
Service_StatusTypeDef Service_GUI_LockScreen(void)
{
    e2e_env.lock_calls++;
    if (e2e_env.screen_state == SERVICE_GUI_SCREEN_BOOT)
    {
        return SERVICE_BUSY;
    }

    e2e_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    return SERVICE_OK;
}

/**
 * @brief playback_command_send 替身：记录每条下发的播放命令。
 * @param[in] command 播放控制命令。
 * @return PLAYBACK_OK。
 */
Playback_StatusTypeDef playback_command_send(const Playback_CommandTypeDef *command)
{
    assert(command != NULL);
    assert(e2e_env.playback_cmd_count < E2E_PLAYBACK_LOG_MAX);
    e2e_env.playback_cmds[e2e_env.playback_cmd_count++] = *command;
    return PLAYBACK_OK;
}

/**
 * @brief Service_Filesystem_OpenFile 替身：支持假机内盘只读、原位读写与建档。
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
    uint32_t slot = E2E_FLASH_MAX_HANDLES;
    uint32_t i;
    bool found;

    assert(volume == SERVICE_FILESYSTEM_VOLUME_FLASH);
    assert((path != NULL) && (file != NULL));

    if (!e2e_flash.mounted)
    {
        return SERVICE_NOT_READY;
    }

    for (i = 0U; i < E2E_FLASH_MAX_HANDLES; i++)
    {
        if (!e2e_flash.handles[i].in_use)
        {
            slot = i;
            break;
        }
    }
    if (slot == E2E_FLASH_MAX_HANDLES)
    {
        return SERVICE_BUSY;
    }

    found = e2e_flash_find(path, &file_idx);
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
        for (i = 0U; i < E2E_FLASH_MAX_FILES; i++)
        {
            if (!e2e_flash.files[i].exists)
            {
                file_idx = i;
                e2e_flash.files[i].exists = true;
                (void)snprintf(e2e_flash.files[i].path, sizeof(e2e_flash.files[i].path), "%s", path);
                e2e_flash.files[i].size = 0U;
                (void)memset(e2e_flash.files[i].data, 0, sizeof(e2e_flash.files[i].data));
                break;
            }
        }
        if (i == E2E_FLASH_MAX_FILES)
        {
            return SERVICE_NO_SPACE;
        }
    }
    else
    {
        return SERVICE_INVALID_PARAM;
    }

    e2e_flash.handles[slot].in_use = true;
    e2e_flash.handles[slot].token = e2e_flash.next_token++;
    e2e_flash.handles[slot].file_index = file_idx;
    e2e_flash.handles[slot].pos = 0U;
    e2e_flash.handles[slot].writable = (mode != SERVICE_FILESYSTEM_FILE_MODE_READ);
    e2e_flash.handles[slot].volume_seq = e2e_flash.volume_seq;
    file->Token = e2e_flash.handles[slot].token;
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
    E2eFlashHandleTypeDef *h = e2e_flash_lookup(file);
    E2eFlashFileTypeDef *f;
    uint32_t avail;
    uint32_t count;

    *transferred = 0U;
    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }

    f = &e2e_flash.files[h->file_index];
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
 * @param[in] buffer 输入缓冲。
 * @param[in] requested 请求写入字节数。
 * @param[out] transferred 实写字节数。
 * @return Service 状态码。
 */
Service_StatusTypeDef Service_Filesystem_WriteFile(
    Service_Filesystem_FileHandleTypeDef file,
    const void *buffer,
    uint32_t requested,
    uint32_t *transferred)
{
    E2eFlashHandleTypeDef *h = e2e_flash_lookup(file);
    E2eFlashFileTypeDef *f;

    *transferred = 0U;
    if ((h == NULL) || !h->writable)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (e2e_flash.fail_next_write_status != SERVICE_OK)
    {
        const Service_StatusTypeDef err = e2e_flash.fail_next_write_status;

        e2e_flash.fail_next_write_status = SERVICE_OK;
        return err;
    }

    f = &e2e_flash.files[h->file_index];
    if ((h->pos + requested) > E2E_FLASH_MAX_BYTES)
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
    E2eFlashHandleTypeDef *h = e2e_flash_lookup(file);

    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (offset > E2E_FLASH_MAX_BYTES)
    {
        return SERVICE_INVALID_PARAM;
    }

    h->pos = (uint32_t)offset;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_SyncFile 替身：记录同步落盘次数。
 * @param[in] file 文件句柄。
 * @return Service 状态码。
 */
Service_StatusTypeDef Service_Filesystem_SyncFile(Service_Filesystem_FileHandleTypeDef file)
{
    if (e2e_flash_lookup(file) == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }

    e2e_flash.write_syncs++;
    return SERVICE_OK;
}

/**
 * @brief Service_Filesystem_CloseFile 替身。
 * @param[in] file 文件句柄。
 * @return Service 状态码。
 */
Service_StatusTypeDef Service_Filesystem_CloseFile(Service_Filesystem_FileHandleTypeDef file)
{
    E2eFlashHandleTypeDef *h = e2e_flash_lookup(file);

    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }

    h->in_use = false;
    return SERVICE_OK;
}

/**
 * @brief 在 GUI 任务上下文推进 gui_settings_step 一步。
 * @param[in] command GUI 输入命令。
 * @param[in] param 输入参数。
 */
static void run_gui_step(Service_GUI_InputCommandTypeDef command, uint16_t param)
{
    Service_GUI_InputTypeDef input;

    input.command = command;
    input.param = param;
    freertos_stub_set_current_task(e2e_env.task_gui);
    gui_settings_step(&input);
}

/**
 * @brief 在后台任务上下文连续步进直到返回非 0 等待毫秒数。
 * @return 下一次后台等待毫秒数。
 */
static uint32_t run_bg_until_wait(void)
{
    uint32_t wait_ms = 0U;
    uint32_t steps = 0U;

    freertos_stub_set_current_task(e2e_env.task_bg);
    do
    {
        wait_ms = settings_background_step();
        steps++;
        assert(steps < E2E_MAX_BG_STEPS);
    } while (wait_ms == 0U);

    return wait_ms;
}

/**
 * @brief 保留假机内盘字节模拟断电重启，复位运行时 RAM 与三任务句柄并重跑 boot_init / gui_init。
 * @param[in] flash_mounted 重启后 Flash 卷是否已挂载。
 * @param[in] sd_mounted 重启后 SD 卷是否已挂载。
 */
static void e2e_reboot_keep_flash(bool flash_mounted, bool sd_mounted)
{
    uint32_t i;

    for (i = 0U; i < E2E_FLASH_MAX_HANDLES; i++)
    {
        e2e_flash.handles[i].in_use = false;
    }
    e2e_flash.mounted = flash_mounted;
    e2e_flash.volume_seq = flash_mounted ? (e2e_flash.volume_seq + 1U) : 0U;
    e2e_flash.fail_next_write_status = SERVICE_OK;
    e2e_flash.write_syncs = 0U;

    freertos_stub_reset();
    lock_env_log_reset();
    (void)memset(&e2e_env, 0, sizeof(e2e_env));
    e2e_env.sd_volume.Mounted = sd_mounted;
    e2e_env.sd_volume.Sequence = sd_mounted ? 1U : 0U;
    e2e_env.sd_capacity_bytes = sd_mounted ? E2E_SD_CAPACITY_32G : 0ULL;
    e2e_env.temp_status = PLATFORM_OK;
    e2e_env.temp_mC = 41800;
    e2e_env.screen_state = SERVICE_GUI_SCREEN_BOOT;
    e2e_env.settings_visible = false;
    e2e_env.touch_available = true;
    e2e_env.cjk_font_ready = true;
    e2e_env.last_theme_id = 0xFFU;

    e2e_env.task_gui = freertos_stub_task_create();
    e2e_env.task_fg = freertos_stub_task_create();
    e2e_env.task_bg = freertos_stub_task_create();
    assert((e2e_env.task_gui != NULL) && (e2e_env.task_fg != NULL) && (e2e_env.task_bg != NULL));

    settings_boot_init();
    freertos_stub_set_current_task(e2e_env.task_gui);
    gui_settings_init();
}

/**
 * @brief 在前台任务上下文推进 settings_foreground_step 一步。
 * @return 下一次前台等待毫秒数。
 */
static uint32_t run_fg_step(void)
{
    freertos_stub_set_current_task(e2e_env.task_fg);
    return settings_foreground_step();
}

/**
 * @brief 校验当前日志记录里所有日志均带静态 tag "SETTINGS" 且单条短于 128 字节。
 */
static void assert_all_logs_valid(void)
{
    uint32_t i;

    for (i = 0U; i < lock_env_log_count(); i++)
    {
        assert(strcmp(lock_env_log_tag(i), "SETTINGS") == 0);
        assert(strlen(lock_env_log_text(i)) < 128U);
    }
}

/**
 * @brief 统计日志记录中包含指定子串的条数。
 * @param[in] needle 待查子串。
 * @return 命中条数。
 */
static uint32_t count_logs_containing(const char *needle)
{
    uint32_t count = 0U;
    uint32_t i;

    for (i = 0U; i < lock_env_log_count(); i++)
    {
        if (strstr(lock_env_log_text(i), needle) != NULL)
        {
            count++;
        }
    }

    return count;
}

/**
 * @brief 验证 Boot 期已挂起的开机恢复外观，遇到非延迟外观切换返回 SERVICE_BUSY 时不被误清空。
 */
static void test_boot_deferred_catchup_survives_toggle_busy(void)
{
    Settings_SnapshotTypeDef saved;
    Settings_SnapshotTypeDef snap;
    uint8_t raw[E2E_RECORD_BYTES];

    e2e_reset_all(true, true);
    saved.Appearance = SETTINGS_APPEARANCE_DEFAULT;
    saved.VolumePercent = 75U;
    saved.AutoLock = SETTINGS_AUTOLOCK_3_MIN;
    saved.KeyBindings[0] = SETTINGS_KEY_ACTION_LOCK_SCREEN;
    saved.KeyBindings[1] = SETTINGS_KEY_ACTION_PLAY_PAUSE;
    saved.KeyBindings[2] = SETTINGS_KEY_ACTION_VOLUME_UP;
    e2e_build_record(raw, 3ULL, &saved);
    e2e_flash_seed("SETTINGA.DAT", raw, sizeof(raw));

    /* Boot 期后台完成加载，GUI 尝试应用 Default 遇到 SERVICE_BUSY 挂起待重试。 */
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    freertos_stub_set_tick(1000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 75U);

    /* Boot 期若收到模拟器 T 键切换，同样返回 SERVICE_BUSY，但不得冲掉已挂起的开机恢复外观。 */
    freertos_stub_set_current_task(e2e_env.task_gui);
    assert(gui_settings_toggle_appearance() == SERVICE_BUSY);

    /* 启动序列结束后进入 Lock，下一圈 GUI 必须自动把挂起的 Default 追平到位。 */
    e2e_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    freertos_stub_set_tick(5200U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(e2e_env.last_theme_id == SERVICE_GUI_THEME_DEFAULT);
    assert(e2e_env.last_settings_state.appearance_default == true);
    assert_all_logs_valid();
}

/**
 * @brief 验证完整用户链路：Music -> Settings -> 外观/音量/自动锁屏/三键 -> SD 拔插与结温 ->
 *        自动锁屏与停采 -> Lock 盲操（锁屏键不误解锁、播放控制与调音量停稳落盘）-> 解锁回页 -> 断电重启恢复。
 */
static void test_full_user_journey_across_all_partitions(void)
{
    Settings_SnapshotTypeDef snap;

    /* 1. 冷启动：空 Flash 已挂载、SD 32 GB 已挂载；Boot 期按键被静默忽略，停在 Music 不采结温。 */
    e2e_reset_all(true, true);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(count_logs_containing("No saved settings; using defaults") == 1U);

    assert(Settings_KeyPress(SETTINGS_KEY_1) == SERVICE_OK);
    freertos_stub_set_tick(1000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(e2e_env.lock_calls == 0U);
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    assert(e2e_env.temp_read_calls == 0U);

    /* 2. 解锁进入默认 Music 页，横滑进入 Settings：前台采首帧结温并更新 About 5 行。 */
    e2e_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    e2e_env.settings_visible = false;
    freertos_stub_set_tick(6000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    assert(e2e_env.temp_read_calls == 0U);

    e2e_env.settings_visible = true;
    freertos_stub_set_tick(7500U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_fg_step() == 2000U);
    assert(e2e_env.temp_read_calls == 1U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    assert(strcmp(e2e_env.last_about_state.firmware, "testfw Host") == 0);
    assert(strcmp(e2e_env.last_about_state.sd_card, "Ready / 29.7 GB") == 0);
    assert(strcmp(e2e_env.last_about_state.internal_flash, "Ready") == 0);
    assert(e2e_env.last_about_state.internal_flash_accent == false);
    assert(strcmp(e2e_env.last_about_state.mcu_temp, "41.8 C") == 0);
    assert(strcmp(e2e_env.last_about_state.touch_font, "OK / CJK 12px") == 0);
    assert(e2e_env.last_settings_state.session_only == false);

    /* 3. 在 Settings 内修改外观、音量、Auto-Lock 与按键绑定，验证停稳合并保存槽 A（gen=1）。 */
    lock_env_log_reset();
    freertos_stub_set_tick(8000U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_DEFAULT);
    freertos_stub_set_tick(8100U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 7U); /* 80% */
    freertos_stub_set_tick(8200U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_1_MIN);
    /* Key 1 来回切换净变化为 0（保持 Lock Screen）；Key 3 从 Next Track 切两步到 Volume +。 */
    freertos_stub_set_tick(8250U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 0U);
    freertos_stub_set_tick(8300U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_PREV, 0U);
    freertos_stub_set_tick(8350U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 2U);
    freertos_stub_set_tick(8400U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 2U);

    /* 停稳前后台返回剩余等待，不提前落盘。 */
    freertos_stub_set_tick(8600U);
    assert(run_bg_until_wait() == 300U);
    assert(e2e_flash.write_syncs == 0U);

    /* 满 500 ms 停稳：输出合并日志并写盘到槽 A（gen=1）。 */
    freertos_stub_set_tick(8900U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(e2e_flash.write_syncs == 1U);
    assert(count_logs_containing("Appearance -> Default") == 1U);
    assert(count_logs_containing("Volume -> 80%") == 1U);
    assert(count_logs_containing("Auto-Lock -> 1 min") == 1U);
    assert(count_logs_containing("Key 1 bind ->") == 0U);
    assert(count_logs_containing("Key 3 bind -> Volume +") == 1U);
    assert(count_logs_containing("Saved slot A gen=1") == 1U);

    /* 4. 在 About 卡片拔插 SD 卡并验证 2 s 结温刷新。 */
    e2e_env.sd_volume.Mounted = false;
    e2e_env.sd_volume.Sequence++;
    e2e_env.sd_capacity_bytes = 0ULL;
    freertos_stub_set_tick(9100U);
    assert(run_fg_step() == 400U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(strcmp(e2e_env.last_about_state.sd_card, "No Card") == 0);

    e2e_env.sd_volume.Mounted = true;
    e2e_env.sd_volume.Sequence++;
    e2e_env.sd_capacity_bytes = E2E_SD_CAPACITY_32G;
    e2e_env.temp_mC = 42300;
    freertos_stub_set_tick(9500U);
    assert(run_fg_step() == 2000U);
    assert(e2e_env.temp_read_calls == 2U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(strcmp(e2e_env.last_about_state.sd_card, "Ready / 29.7 GB") == 0);
    assert(strcmp(e2e_env.last_about_state.mcu_temp, "42.3 C") == 0);

    /* 5. 触摸重置自动锁屏倒计时，再静置 60 s 自动回 Lock 屏且不发停止播放命令、前台立即停采结温。 */
    freertos_stub_set_tick(45000U);
    e2e_env.touch_activity_count++;
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(e2e_env.screen_state == SERVICE_GUI_SCREEN_MAIN);

    freertos_stub_set_tick(104999U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(e2e_env.screen_state == SERVICE_GUI_SCREEN_MAIN);

    freertos_stub_set_tick(105000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(e2e_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(e2e_env.lock_calls == 1U);
    assert(e2e_env.playback_cmd_count == 0U);
    assert(count_logs_containing("Auto-lock -> Lock (1 min)") == 1U);

    freertos_stub_set_tick(115000U);
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    assert(e2e_env.temp_read_calls == 2U);

    /* 6. Lock 屏盲操：Key 1 不误解锁；Key 2 投递 TOGGLE (Seq=0)；Key 3 连按两次调音量至 90% 并停稳落盘槽 B。 */
    lock_env_log_reset();
    freertos_stub_set_tick(116000U);
    assert(Settings_KeyPress(SETTINGS_KEY_1) == SERVICE_OK);
    assert(Settings_KeyPress(SETTINGS_KEY_2) == SERVICE_OK);
    assert(Settings_KeyPress(SETTINGS_KEY_3) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(e2e_env.screen_state == SERVICE_GUI_SCREEN_LOCK);
    assert(e2e_env.lock_calls == 1U);
    assert(e2e_env.playback_cmd_count == 1U);
    assert(e2e_env.playback_cmds[0].Kind == PLAYBACK_COMMAND_TOGGLE);
    assert(e2e_env.playback_cmds[0].Seq == 0U);

    freertos_stub_set_tick(116200U);
    assert(Settings_KeyPress(SETTINGS_KEY_3) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.VolumePercent == 90U);
    assert(e2e_env.last_settings_state.volume_percent == 90U);

    freertos_stub_set_tick(116700U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(e2e_flash.write_syncs == 2U);
    assert(count_logs_containing("Key 1 -> Lock Screen (locked=1)") == 1U);
    assert(count_logs_containing("Key 2 -> Play / Pause (locked=1)") == 1U);
    assert(count_logs_containing("Volume -> 90%") == 1U);
    assert(count_logs_containing("Saved slot B gen=2") == 1U);
    assert_all_logs_valid();

    /* 7. 上滑解锁回到 Settings，确认音量已同步且结温采样恢复；再横滑回 Music 立即停采结温。 */
    e2e_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    e2e_env.settings_visible = true;
    e2e_env.temp_mC = 42800;
    freertos_stub_set_tick(117000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_fg_step() == 2000U);
    assert(e2e_env.temp_read_calls == 3U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(strcmp(e2e_env.last_about_state.mcu_temp, "42.8 C") == 0);
    assert(e2e_env.last_settings_state.volume_percent == 90U);

    e2e_env.settings_visible = false;
    freertos_stub_set_tick(119500U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_fg_step() == FOREGROUND_WAIT_FOREVER);
    assert(e2e_env.temp_read_calls == 3U);

    /* 8. 断电重启：后台加载槽 B（gen=2），Boot 结束后完整恢复所有修改。 */
    e2e_reboot_keep_flash(true, true);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(count_logs_containing("Loaded slot B gen=2 (Default, 90%)") == 1U);

    e2e_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    freertos_stub_set_tick(5200U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 90U);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_1_MIN);
    assert(snap.KeyBindings[0] == SETTINGS_KEY_ACTION_LOCK_SCREEN);
    assert(snap.KeyBindings[1] == SETTINGS_KEY_ACTION_PLAY_PAUSE);
    assert(snap.KeyBindings[2] == SETTINGS_KEY_ACTION_VOLUME_UP);
    assert_all_logs_valid();
}

/**
 * @brief 验证 Session only 降级与恢复、多字段早改掩码跨晚挂载归并及写故障后的平滑自愈。
 */
static void test_session_only_degradation_recovery_and_multi_field_early_edit_merge(void)
{
    Settings_SnapshotTypeDef disk;
    Settings_SnapshotTypeDef snap;
    uint8_t raw[E2E_RECORD_BYTES];

    /* 预置盘上已有 gen=3 记录，但冷启动阶段 Flash 尚未挂载。 */
    e2e_reset_all(false, true);
    disk.Appearance = SETTINGS_APPEARANCE_DEFAULT;
    disk.VolumePercent = 50U;
    disk.AutoLock = SETTINGS_AUTOLOCK_5_MIN;
    disk.KeyBindings[0] = SETTINGS_KEY_ACTION_PREV_TRACK;
    disk.KeyBindings[1] = SETTINGS_KEY_ACTION_VOLUME_UP;
    disk.KeyBindings[2] = SETTINGS_KEY_ACTION_VOLUME_DOWN;
    e2e_build_record(raw, 3ULL, &disk);
    e2e_flash_seed("SETTINGA.DAT", raw, sizeof(raw));

    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    e2e_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    e2e_env.settings_visible = true;
    freertos_stub_set_tick(6000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_fg_step() == 2000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    /* 页头显示 Session only 且 About Internal Flash 显示强调色 Unavailable。 */
    assert(e2e_env.last_settings_state.session_only == true);
    assert(strcmp(e2e_env.last_about_state.internal_flash, "Unavailable") == 0);
    assert(e2e_env.last_about_state.internal_flash_accent == true);

    /* Flash 未就绪期间用户提前改 3 项（音量 70%、Auto-Lock 1m、Key 2 -> Next Track），留其余 3 项未改。 */
    freertos_stub_set_tick(6200U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, 6U); /* 70% */
    freertos_stub_set_tick(6300U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)SETTINGS_AUTOLOCK_1_MIN);
    freertos_stub_set_tick(6400U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, 1U); /* Play/Pause -> Next Track */

    /* Flash 晚挂载：后台加载槽 A 后归并早改项并立刻落盘槽 B（gen=4），GUI 退出 Session only 并追平未改项。 */
    e2e_flash.mounted = true;
    e2e_flash.volume_seq++;
    freertos_stub_set_tick(7000U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(e2e_flash.write_syncs == 1U);
    assert(run_fg_step() == 1000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);

    assert(e2e_env.last_settings_state.session_only == false);
    assert(strcmp(e2e_env.last_about_state.internal_flash, "Ready") == 0);
    assert(e2e_env.last_about_state.internal_flash_accent == false);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_DEFAULT);
    assert(snap.VolumePercent == 70U);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_1_MIN);
    assert(snap.KeyBindings[0] == SETTINGS_KEY_ACTION_PREV_TRACK);
    assert(snap.KeyBindings[1] == SETTINGS_KEY_ACTION_NEXT_TRACK);
    assert(snap.KeyBindings[2] == SETTINGS_KEY_ACTION_VOLUME_DOWN);

    /* 模拟写盘失败降级 Session only：内存仍可盲操调音量且不刷屏，Flash 卷序号变化后自动恢复落盘。 */
    lock_env_log_reset();
    e2e_flash.fail_next_write_status = SERVICE_ERROR;
    freertos_stub_set_tick(7200U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, (uint16_t)SETTINGS_APPEARANCE_SOLID);
    freertos_stub_set_tick(7800U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(e2e_env.last_settings_state.session_only == true);
    assert(count_logs_containing("(session only)") == 1U);

    e2e_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    freertos_stub_set_tick(8000U);
    assert(Settings_KeyPress(SETTINGS_KEY_3) == SERVICE_OK); /* Key 3 = Volume - -> 65% */
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 65U);
    freertos_stub_set_tick(8600U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    assert(count_logs_containing("(session only)") == 1U); /* 不重复刷屏 */

    /* Flash 重挂恢复：卷序号递增后自动清 Session only 并把 Solid + 65% 落盘保存。 */
    e2e_flash.volume_seq++;
    freertos_stub_set_tick(9000U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(e2e_env.last_settings_state.session_only == false);
    assert_all_logs_valid();

    /* 重启核对最终归并的 6 项均完整保留。 */
    e2e_reboot_keep_flash(true, true);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);
    e2e_env.screen_state = SERVICE_GUI_SCREEN_LOCK;
    freertos_stub_set_tick(5200U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    Settings_SnapshotRead(&snap);
    assert(snap.Appearance == SETTINGS_APPEARANCE_SOLID);
    assert(snap.VolumePercent == 65U);
    assert(snap.AutoLock == SETTINGS_AUTOLOCK_1_MIN);
    assert(snap.KeyBindings[0] == SETTINGS_KEY_ACTION_PREV_TRACK);
    assert(snap.KeyBindings[1] == SETTINGS_KEY_ACTION_NEXT_TRACK);
    assert(snap.KeyBindings[2] == SETTINGS_KEY_ACTION_VOLUME_DOWN);
    assert_all_logs_valid();
}

/**
 * @brief 验证 Touch/Font 降级回退、ADC 并发忙 20 ms 短重试以及同拍 SETTINGS 日志突发条数上限。
 */
static void test_touch_font_fallback_adc_busy_and_log_burst_bounds(void)
{
    uint32_t burst_logs;

    e2e_reset_all(true, true);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);

    e2e_env.screen_state = SERVICE_GUI_SCREEN_MAIN;
    e2e_env.settings_visible = true;
    e2e_env.touch_available = false;
    e2e_env.cjk_font_ready = false;
    freertos_stub_set_tick(6000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_fg_step() == 2000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(strcmp(e2e_env.last_about_state.touch_font, "Disabled / Built-in") == 0);
    assert(strcmp(e2e_env.last_about_state.mcu_temp, "41.8 C") == 0);

    /* 下一次 2 s 结温采样遇到 Monitor 占 ADC3（PLATFORM_BUSY）：20 ms 短重试且保留旧读数不闪 "--"。 */
    e2e_env.temp_status = PLATFORM_BUSY;
    freertos_stub_set_tick(8000U);
    assert(run_fg_step() == 20U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(strcmp(e2e_env.last_about_state.mcu_temp, "41.8 C") == 0);

    e2e_env.temp_status = PLATFORM_OK;
    e2e_env.temp_mC = 43100;
    freertos_stub_set_tick(8020U);
    assert(run_fg_step() == 2000U);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(strcmp(e2e_env.last_about_state.mcu_temp, "43.1 C") == 0);

    /* 恢复触摸状态并检查同一时刻最坏并发日志：后台落盘 1 行 + 按键触发 1 行 + 停稳汇总 1 行 = 3 行，均 < 128 B。 */
    e2e_env.touch_available = true;
    freertos_stub_set_tick(8100U);
    run_gui_step(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
    assert(strcmp(e2e_env.last_about_state.touch_font, "OK / Built-in") == 0);

    lock_env_log_reset();
    freertos_stub_set_tick(8600U);
    assert(Settings_KeyPress(SETTINGS_KEY_2) == SERVICE_OK);
    run_gui_step(SERVICE_GUI_INPUT_NONE, 0U);
    assert(run_bg_until_wait() == BACKGROUND_WAIT_FOREVER);

    burst_logs = lock_env_log_count();
    assert(burst_logs == 3U);
    assert(count_logs_containing("Key 2 -> Play / Pause (locked=0)") == 1U);
    assert(count_logs_containing("Volume -> 65%") == 1U);
    assert(count_logs_containing("Saved slot A gen=1") == 1U);
    assert_all_logs_valid();
}

/**
 * @brief 运行 Settings 端到端集成主机回归测试。
 * @return 全部断言通过返回 0。
 */
int main(void)
{
    test_boot_deferred_catchup_survives_toggle_busy();
    test_full_user_journey_across_all_partitions();
    test_session_only_degradation_recovery_and_multi_field_early_edit_merge();
    test_touch_font_fallback_adc_busy_and_log_burst_bounds();
    puts("set_e2e_tests: all tests passed");
    return 0;
}
