/**
  ******************************************************************************
  * @file    settings_flash_sim.c
  * @brief   GUI 模拟器的假机内盘卷与内存文件系统实现。
  *
  * @details
  *          为模拟器内运行的真实 `settings_persistence.c` 提供 `volume_status()`、
  *          `background_task_wake()` 与 `Service_Filesystem_*`（仅限 Flash 卷的
  *          内存文件存储，遵守路径规则与 2 槽句柄上限）。
  *          默认启动为已挂载空盘（与既有全部场景的冷启动视觉一致）；传入
  *          `--flash-unavailable` 时报告未挂载以呈现 `Session only` 降级；传入
  *          `--settings-saved` 时预置一份 `SETTINGA.DAT` 合法记录以演示 Boot 期
  *          忙碌重试后的异步追平与保存。
  ******************************************************************************
  */

#include "settings_flash_sim.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "APP/apps/settings/settings_config.h"
#include "APP/apps/settings/settings_persistence.h"
#include "APP/apps/settings/settings_snapshot.h"
#include "APP/tasks/background/background_task.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_file.h"
#include "Service/filesystem/filesystem_types.h"
#include "fakes/music_sim.h"

#define SETTINGS_SIM_MAX_FILES         (2U)
#define SETTINGS_SIM_MAX_HANDLES       (2U)
#define SETTINGS_SIM_FILE_BYTES        (64U)
#define SETTINGS_SIM_SD_CAPACITY_BYTES (31914983424ULL) /* 典型 32 GB SD 卡（29.7 GB）。 */

/** @brief 模拟机内盘上的单个内存文件槽。 */
typedef struct
{
    bool exists;
    char path[32];
    uint8_t data[SETTINGS_SIM_FILE_BYTES];
    uint32_t size;
} SettingsSim_FileTypeDef;

/** @brief 模拟机内盘的单个文件句柄槽。 */
typedef struct
{
    bool in_use;
    uint32_t token;
    uint32_t file_idx;
    uint32_t pos;
    bool writable;
} SettingsSim_HandleTypeDef;

static SettingsSim_FileTypeDef sim_files[SETTINGS_SIM_MAX_FILES];
static SettingsSim_HandleTypeDef sim_handles[SETTINGS_SIM_MAX_HANDLES];
static bool sim_flash_mounted;
static uint32_t sim_flash_seq;
static uint32_t sim_next_token = 1U;

/**
 * @brief 校验相对路径是否符合 Filesystem Service 契约（禁带盘符与前导斜杠）。
 * @param[in] path 相对路径。
 * @return 合法返回 true。
 */
static bool settings_sim_path_valid(const char *path)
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

    return (strchr(path, ':') == NULL) && (strchr(path, '\\') == NULL);
}

/**
 * @brief 按文件名查找内存文件槽。
 * @param[in] path 文件名。
 * @param[out] out_idx 命中下标。
 * @retval true 找到。
 * @retval false 不存在。
 */
static bool settings_sim_find_file(const char *path, uint32_t *out_idx)
{
    uint32_t i;

    for (i = 0U; i < SETTINGS_SIM_MAX_FILES; i++)
    {
        if (sim_files[i].exists && (strcmp(sim_files[i].path, path) == 0))
        {
            *out_idx = i;
            return true;
        }
    }

    return false;
}

/**
 * @brief 按句柄令牌查找已打开的假句柄槽。
 * @param[in] file 文件句柄。
 * @return 有效槽指针，失效返回 NULL。
 */
static SettingsSim_HandleTypeDef *settings_sim_lookup_handle(Service_Filesystem_FileHandleTypeDef file)
{
    uint32_t i;

    if ((file.Token == 0U) || !sim_flash_mounted)
    {
        return NULL;
    }

    for (i = 0U; i < SETTINGS_SIM_MAX_HANDLES; i++)
    {
        if (sim_handles[i].in_use && (sim_handles[i].token == file.Token))
        {
            return &sim_handles[i];
        }
    }

    return NULL;
}

/**
 * @brief 初始化模拟器假机内盘卷状态与可选的预置已保存设置记录。
 * @param[in] flash_available true 表示 Flash 卷已挂载，false 模拟未挂载（Session only）。
 * @param[in] seed_saved_settings 为真且卷可用时预置 SETTINGA.DAT（gen=3, Default, 75%, 3m）。
 */
void settings_flash_sim_init(bool flash_available, bool seed_saved_settings)
{
    (void)memset(sim_files, 0, sizeof(sim_files));
    (void)memset(sim_handles, 0, sizeof(sim_handles));
    sim_next_token = 1U;
    sim_flash_mounted = flash_available;
    sim_flash_seq = flash_available ? 1U : 0U;

    if (flash_available && seed_saved_settings)
    {
        Settings_SnapshotTypeDef saved;
        uint8_t encoded[SETTINGS_RECORD_BYTES];

        saved.Appearance = SETTINGS_APPEARANCE_DEFAULT;
        saved.VolumePercent = 75U;
        saved.AutoLock = SETTINGS_AUTOLOCK_3_MIN;
        saved.KeyBindings[0] = SETTINGS_KEY_ACTION_PREV_TRACK;
        saved.KeyBindings[1] = SETTINGS_KEY_ACTION_VOLUME_UP;
        saved.KeyBindings[2] = SETTINGS_KEY_ACTION_VOLUME_DOWN;

        if (settings_persistence_encode(&saved, 3ULL, encoded))
        {
            sim_files[0].exists = true;
            (void)snprintf(sim_files[0].path, sizeof(sim_files[0].path), "%s", SETTINGS_SLOT_A_PATH);
            (void)memcpy(sim_files[0].data, encoded, sizeof(encoded));
            sim_files[0].size = (uint32_t)sizeof(encoded);
        }
    }
}

/**
 * @brief 模拟器卷状态查询：Flash 取假机内盘状态，SD 转发给 music_sim。
 * @param[in] volume 卷编号。
 * @return 当前卷挂载状态与序号。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    Volume_StatusTypeDef status = {false, 0U};

    if (volume == VOLUME_ID_FLASH)
    {
        status.Mounted = sim_flash_mounted;
        status.Sequence = sim_flash_seq;
    }
    else if (volume == VOLUME_ID_SD)
    {
        status.Mounted = music_sim_mounted();
        status.Sequence = music_sim_generation_get();
    }

    return status;
}

/**
 * @brief 模拟器卷容量快照查询：SD 挂载时返回固定容量（29.7 GB），未挂载或 Flash 返回 0。
 * @param[in] volume 卷编号。
 * @param[out] capacity_bytes 输出字节数。
 * @retval true 读到模拟容量。
 * @retval false 卷号越界或指针为空。
 */
bool volume_event_capacity(Volume_IdTypeDef volume, uint64_t *capacity_bytes)
{
    if (((unsigned)volume >= (unsigned)VOLUME_ID_COUNT) || (capacity_bytes == NULL))
    {
        return false;
    }

    if (volume == VOLUME_ID_SD)
    {
        *capacity_bytes = music_sim_mounted() ? SETTINGS_SIM_SD_CAPACITY_BYTES : 0ULL;
        return true;
    }

    *capacity_bytes = 0ULL;
    return true;
}

/**
 * @brief 替身：唤醒后台任务。模拟器每圈都步进后台作业，无需显式通知。
 */
void background_task_wake(void)
{
}

/**
 * @brief 模拟器假机内盘 OpenFile 实现。
 * @param[in] volume 逻辑卷（仅支持 FLASH）。
 * @param[in] path 相对路径。
 * @param[in] mode 打开方式。
 * @param[out] file 输出句柄。
 * @return 与生产一致的状态码。
 */
Service_StatusTypeDef Service_Filesystem_OpenFile(
    Service_Filesystem_VolumeTypeDef volume,
    const char *path,
    Service_Filesystem_FileModeTypeDef mode,
    Service_Filesystem_FileHandleTypeDef *file)
{
    uint32_t file_idx = 0U;
    uint32_t slot = SETTINGS_SIM_MAX_HANDLES;
    uint32_t i;
    bool found;

    if ((file == NULL) || !settings_sim_path_valid(path))
    {
        return SERVICE_INVALID_PARAM;
    }

    if ((volume != SERVICE_FILESYSTEM_VOLUME_FLASH) || !sim_flash_mounted)
    {
        return SERVICE_NOT_READY;
    }

    for (i = 0U; i < SETTINGS_SIM_MAX_HANDLES; i++)
    {
        if (!sim_handles[i].in_use)
        {
            slot = i;
            break;
        }
    }
    if (slot == SETTINGS_SIM_MAX_HANDLES)
    {
        return SERVICE_BUSY;
    }

    found = settings_sim_find_file(path, &file_idx);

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
        for (i = 0U; i < SETTINGS_SIM_MAX_FILES; i++)
        {
            if (!sim_files[i].exists)
            {
                file_idx = i;
                sim_files[i].exists = true;
                (void)snprintf(sim_files[i].path, sizeof(sim_files[i].path), "%s", path);
                sim_files[i].size = 0U;
                (void)memset(sim_files[i].data, 0, sizeof(sim_files[i].data));
                break;
            }
        }
        if (i == SETTINGS_SIM_MAX_FILES)
        {
            return SERVICE_NO_SPACE;
        }
    }
    else
    {
        return SERVICE_INVALID_PARAM;
    }

    sim_handles[slot].in_use = true;
    sim_handles[slot].token = sim_next_token++;
    sim_handles[slot].file_idx = file_idx;
    sim_handles[slot].pos = 0U;
    sim_handles[slot].writable = (mode != SERVICE_FILESYSTEM_FILE_MODE_READ);
    file->Token = sim_handles[slot].token;
    return SERVICE_OK;
}

/**
 * @brief 模拟器假机内盘 ReadFile 实现。
 * @param[in] file 文件句柄。
 * @param[out] buffer 接收缓冲。
 * @param[in] requested 请求字节数。
 * @param[out] transferred 实读字节数。
 * @return 操作结果。
 */
Service_StatusTypeDef Service_Filesystem_ReadFile(
    Service_Filesystem_FileHandleTypeDef file,
    void *buffer,
    uint32_t requested,
    uint32_t *transferred)
{
    SettingsSim_HandleTypeDef *h;
    SettingsSim_FileTypeDef *f;
    uint32_t avail;
    uint32_t count;

    if ((buffer == NULL) || (transferred == NULL) || (requested == 0U))
    {
        return SERVICE_INVALID_PARAM;
    }
    *transferred = 0U;

    h = settings_sim_lookup_handle(file);
    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }

    f = &sim_files[h->file_idx];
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
 * @brief 模拟器假机内盘 WriteFile 实现。
 * @param[in] file 文件句柄。
 * @param[in] buffer 输入缓冲。
 * @param[in] requested 请求写入字节数。
 * @param[out] transferred 实写字节数。
 * @return 操作结果。
 */
Service_StatusTypeDef Service_Filesystem_WriteFile(
    Service_Filesystem_FileHandleTypeDef file,
    const void *buffer,
    uint32_t requested,
    uint32_t *transferred)
{
    SettingsSim_HandleTypeDef *h;
    SettingsSim_FileTypeDef *f;

    if ((buffer == NULL) || (transferred == NULL) || (requested == 0U))
    {
        return SERVICE_INVALID_PARAM;
    }
    *transferred = 0U;

    h = settings_sim_lookup_handle(file);
    if ((h == NULL) || !h->writable)
    {
        return SERVICE_INVALID_HANDLE;
    }

    f = &sim_files[h->file_idx];
    if ((h->pos + requested) > SETTINGS_SIM_FILE_BYTES)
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
 * @brief 模拟器假机内盘 SeekFile 实现。
 * @param[in] file 文件句柄。
 * @param[in] offset 目标偏移。
 * @return 操作结果。
 */
Service_StatusTypeDef Service_Filesystem_SeekFile(
    Service_Filesystem_FileHandleTypeDef file,
    uint64_t offset)
{
    SettingsSim_HandleTypeDef *h = settings_sim_lookup_handle(file);

    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }
    if (offset > SETTINGS_SIM_FILE_BYTES)
    {
        return SERVICE_INVALID_PARAM;
    }

    h->pos = (uint32_t)offset;
    return SERVICE_OK;
}

/**
 * @brief 模拟器假机内盘 SyncFile 实现。
 * @param[in] file 文件句柄。
 * @return 有效句柄返回 SERVICE_OK，否则返回 SERVICE_INVALID_HANDLE。
 */
Service_StatusTypeDef Service_Filesystem_SyncFile(Service_Filesystem_FileHandleTypeDef file)
{
    return (settings_sim_lookup_handle(file) != NULL) ? SERVICE_OK : SERVICE_INVALID_HANDLE;
}

/**
 * @brief 模拟器假机内盘 CloseFile 实现。
 * @param[in] file 文件句柄。
 * @return 有效句柄释放槽并返回 SERVICE_OK，否则返回 SERVICE_INVALID_HANDLE。
 */
Service_StatusTypeDef Service_Filesystem_CloseFile(Service_Filesystem_FileHandleTypeDef file)
{
    SettingsSim_HandleTypeDef *h = settings_sim_lookup_handle(file);

    if (h == NULL)
    {
        return SERVICE_INVALID_HANDLE;
    }

    h->in_use = false;
    return SERVICE_OK;
}
