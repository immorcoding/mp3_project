/**
  ******************************************************************************
  * @file    settings_persistence.c
  * @brief   机内盘双槽设置记录编解码、界面交接格子与后台单步持久化状态机。
  *
  * @details
  *          遵循 ADR-0027、ARC-22、ARC-24、ARC-27 与 STOR-9：
  *          - 机内盘根目录固定使用两份 32 字节小端记录文件 `SETTINGA.DAT` 与
  *            `SETTINGB.DAT`（相对路径，不带盘符或前导斜杠），含魔数、版本号、
  *            64 位递增代数、设置字段与覆盖整条记录的 IEEE 802.3 CRC32。
  *          - 后台单步每次调用至多执行一次可能耗时的 Filesystem 调用，同时至多
  *            持有 1 个文件句柄，读/写完即关；遇 `SERVICE_BUSY` 延后 10 ms 重试，
  *            不视为文件错误。
  *          - 已有槽位日常保存优先 `READ_WRITE` + `SeekFile(0)` 原位覆写与 `SyncFile`，
  *            仅在文件不存在时走一次 `CREATE_NEW`，不走新建临时文件加改名慢路径。
  *          - NOLOAD 段的格子存储与后台状态由 `settings_persistence_boot_init()` 整块清零。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_persistence.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "APP/apps/settings/settings_config.h"
#include "APP/apps/settings/settings_store.h"
#include "APP/tasks/background/background_task.h"
#include "APP/tasks/background/background_task_config.h"
#include "APP/tasks/volume/volume_event.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"
#include "Service/filesystem/filesystem_file.h"
#include "Service/filesystem/filesystem_types.h"
#include "Service/log/log_service.h"

#define SETTINGS_SLOT_COUNT         (2U)
#define SETTINGS_CRC_OFFSET         (28U)
#define SETTINGS_CRC_POLY_REVERSED  (0xEDB88320U)

_Static_assert(sizeof(Settings_SaveRequestTypeDef) <= 8192U,
               "settings_cell_save_request must stay within 8 KiB ui_cell threshold");
_Static_assert(sizeof(Settings_PersistStatusTypeDef) <= 8192U,
               "settings_cell_persist_status must stay within 8 KiB ui_cell threshold");
_Static_assert(SETTINGS_RECORD_BYTES == 32U,
               "settings fixed binary record size must remain 32 bytes");

/** @brief 单个槽位的探测结果。 */
typedef enum
{
    SETTINGS_SLOT_MISSING = 0U, /**< 文件不存在（首启空盘常态）。 */
    SETTINGS_SLOT_VALID,        /**< 记录魔数、版本、字段范围与 CRC32 均合法。 */
    SETTINGS_SLOT_CORRUPT,      /**< 文件存在但短读、魔数/版本/字段越界或 CRC32 失败。 */
    SETTINGS_SLOT_IO_ERROR      /**< 读取遇到底层存储 I/O 或超时故障。 */
} Settings_SlotProbeResultTypeDef;

/** @brief 后台单步持久化状态机阶段（每步至多一次文件调用）。 */
typedef enum
{
    SETTINGS_BG_PHASE_IDLE = 0U,        /**< 空闲或等待停稳窗口到期。 */
    SETTINGS_BG_PHASE_LOAD_OPEN,        /**< 打开当前探测槽只读。 */
    SETTINGS_BG_PHASE_LOAD_READ,        /**< 读取当前探测槽固定 32 B 记录。 */
    SETTINGS_BG_PHASE_LOAD_CLOSE,       /**< 关闭当前探测槽句柄。 */
    SETTINGS_BG_PHASE_SAVE_OPEN_RW,     /**< 优先以 READ_WRITE 打开目标槽做原位覆写。 */
    SETTINGS_BG_PHASE_SAVE_OPEN_CREATE, /**< 目标槽尚不存在时回退 CREATE_NEW 建档。 */
    SETTINGS_BG_PHASE_SAVE_SEEK,        /**< 定位到文件起始偏移 0。 */
    SETTINGS_BG_PHASE_SAVE_WRITE,       /**< 写入固定 32 B 编码记录。 */
    SETTINGS_BG_PHASE_SAVE_SYNC,        /**< 同步目标槽至机内盘持久化边界。 */
    SETTINGS_BG_PHASE_SAVE_CLOSE,       /**< 保存成功后关闭句柄并提交状态。 */
    SETTINGS_BG_PHASE_SAVE_FAIL_CLOSE,  /**< 保存出错后关闭句柄并降级 Session only。 */
    SETTINGS_BG_PHASE_ABORT_CLOSE       /**< 卷消失或句柄失效时清理关闭当前句柄。 */
} Settings_BgPhaseTypeDef;

/** @brief 后台持久化作业完整运行状态（位于 `.apps_sdram` NOLOAD，由 boot_init 清零）。 */
typedef struct
{
    Settings_BgPhaseTypeDef phase;
    bool initialized;
    bool probe_done;
    bool write_failed;
    bool session_only_published;
    bool published_session_only;
    bool has_loaded_record;
    uint32_t seen_volume_seq;
    uint32_t save_req_seen;
    Settings_SaveRequestTypeDef latest_req;
    uint32_t saved_edit_seq;
    uint32_t handled_flush_seq;
    uint32_t load_seq;
    Settings_SnapshotTypeDef loaded_snapshot;

    uint8_t probe_slot_idx;
    Settings_SlotProbeResultTypeDef probe_results[SETTINGS_SLOT_COUNT];
    Settings_SnapshotTypeDef probe_snaps[SETTINGS_SLOT_COUNT];
    Service_StatusTypeDef last_io_error;

    bool slot_valid[SETTINGS_SLOT_COUNT];
    uint64_t slot_gen[SETTINGS_SLOT_COUNT];
    uint64_t active_gen;

    uint8_t save_target_slot;
    uint32_t save_target_edit_seq;
    uint64_t save_next_gen;
    Service_StatusTypeDef save_error;
    uint8_t save_open_busy_retries;
    bool save_create_attempted;

    bool handle_open;
    Service_Filesystem_FileHandleTypeDef handle;
    uint8_t record_buf[SETTINGS_RECORD_BYTES];
} Settings_PersistBgStateTypeDef;

/** @brief Settings 日志静态 tag（DIAG-1）。 */
static const char settings_persist_log_tag[] = "SETTINGS";

/** @brief 双槽相对路径表（根目录，不带盘符与前导斜杠）。 */
static const char *const settings_slot_paths[SETTINGS_SLOT_COUNT] = {
    SETTINGS_SLOT_A_PATH,
    SETTINGS_SLOT_B_PATH
};

/** @brief 两个 ui_cell 格子存储，放 `.app_axi_ram`（NOLOAD，由 boot_init 整块清零）。 */
static Settings_SaveRequestTypeDef settings_save_req_storage
    __attribute__((section(SETTINGS_AXI_SECTION), aligned(4)));
static Settings_PersistStatusTypeDef settings_persist_status_storage
    __attribute__((section(SETTINGS_AXI_SECTION), aligned(4)));

/** @brief 后台作业状态，放 `.apps_sdram`（NOLOAD，由 boot_init 整块清零）。 */
static Settings_PersistBgStateTypeDef settings_bg
    __attribute__((section(SETTINGS_SDRAM_SECTION), aligned(4)));

UiCellTypeDef settings_cell_save_request;
UiCellTypeDef settings_cell_persist_status;

/**
 * @brief 返回指定槽位的单字符显示名（'A' 或 'B'）。
 * @param[in] slot_idx 槽位下标（0 或 1）。
 * @return 'A' 或 'B'。
 */
static char settings_slot_letter(uint8_t slot_idx)
{
    return (slot_idx == 0U) ? 'A' : 'B';
}

/**
 * @brief 按小端序写入 16 位无符号整数。
 * @param[out] dst 至少 2 字节的输出位置。
 * @param[in] value 待写入数值。
 */
static void settings_put_le16(uint8_t *dst, uint16_t value)
{
    dst[0] = (uint8_t)(value & 0xFFU);
    dst[1] = (uint8_t)((value >> 8U) & 0xFFU);
}

/**
 * @brief 按小端序写入 32 位无符号整数。
 * @param[out] dst 至少 4 字节的输出位置。
 * @param[in] value 待写入数值。
 */
static void settings_put_le32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xFFU);
    dst[1] = (uint8_t)((value >> 8U) & 0xFFU);
    dst[2] = (uint8_t)((value >> 16U) & 0xFFU);
    dst[3] = (uint8_t)((value >> 24U) & 0xFFU);
}

/**
 * @brief 按小端序写入 64 位无符号整数。
 * @param[out] dst 至少 8 字节的输出位置。
 * @param[in] value 待写入数值。
 */
static void settings_put_le64(uint8_t *dst, uint64_t value)
{
    uint32_t i;

    for (i = 0U; i < 8U; i++)
    {
        dst[i] = (uint8_t)((value >> (8U * i)) & 0xFFULL);
    }
}

/**
 * @brief 按小端序读取 16 位无符号整数。
 * @param[in] src 至少 2 字节的输入位置。
 * @return 读取出的 16 位数值。
 */
static uint16_t settings_get_le16(const uint8_t *src)
{
    return (uint16_t)((uint16_t)src[0] | ((uint16_t)src[1] << 8U));
}

/**
 * @brief 按小端序读取 32 位无符号整数。
 * @param[in] src 至少 4 字节的输入位置。
 * @return 读取出的 32 位数值。
 */
static uint32_t settings_get_le32(const uint8_t *src)
{
    return (uint32_t)src[0] |
           ((uint32_t)src[1] << 8U) |
           ((uint32_t)src[2] << 16U) |
           ((uint32_t)src[3] << 24U);
}

/**
 * @brief 按小端序读取 64 位无符号整数。
 * @param[in] src 至少 8 字节的输入位置。
 * @return 读取出的 64 位数值。
 */
static uint64_t settings_get_le64(const uint8_t *src)
{
    uint64_t value = 0ULL;
    uint32_t i;

    for (i = 0U; i < 8U; i++)
    {
        value |= ((uint64_t)src[i]) << (8U * i);
    }

    return value;
}

/**
 * @brief 计算标准 IEEE 802.3 CRC32 校验值（小端反射多项式 0xEDB88320）。
 * @param[in] data 输入字节数组。
 * @param[in] length 字节数。
 * @return 32 位 CRC 校验值。
 */
static uint32_t settings_crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = 0xFFFFFFFFU;
    size_t i;
    uint32_t bit;

    for (i = 0U; i < length; i++)
    {
        crc ^= (uint32_t)data[i];
        for (bit = 0U; bit < 8U; bit++)
        {
            if ((crc & 1U) != 0U)
            {
                crc = (crc >> 1U) ^ SETTINGS_CRC_POLY_REVERSED;
            }
            else
            {
                crc >>= 1U;
            }
        }
    }

    return crc ^ 0xFFFFFFFFU;
}

/**
 * @brief 将系统设置快照与递增代数编码为 32 字节固定长度小端持久化记录。
 * @param[in] snapshot 待编码的系统设置快照（须全部字段合法）。
 * @param[in] generation 单调递增代数（必须 >= 1）。
 * @param[out] out_bytes 输出的 32 字节记录缓冲。
 * @retval true 编码成功。
 * @retval false 参数为空、快照非法或代数为 0。
 */
bool settings_persistence_encode(
    const Settings_SnapshotTypeDef *snapshot,
    uint64_t generation,
    uint8_t out_bytes[SETTINGS_RECORD_BYTES])
{
    uint32_t crc;

    if ((out_bytes == NULL) || (generation == 0ULL) || !settings_snapshot_is_valid(snapshot))
    {
        return false;
    }

    (void)memset(out_bytes, 0, SETTINGS_RECORD_BYTES);
    settings_put_le32(&out_bytes[0], SETTINGS_RECORD_MAGIC);
    settings_put_le16(&out_bytes[4], SETTINGS_RECORD_VERSION);
    settings_put_le16(&out_bytes[6], 0U);
    settings_put_le64(&out_bytes[8], generation);
    out_bytes[16] = (uint8_t)snapshot->Appearance;
    out_bytes[17] = snapshot->VolumePercent;
    out_bytes[18] = (uint8_t)snapshot->AutoLock;
    out_bytes[19] = (uint8_t)snapshot->KeyBindings[0];
    out_bytes[20] = (uint8_t)snapshot->KeyBindings[1];
    out_bytes[21] = (uint8_t)snapshot->KeyBindings[2];

    crc = settings_crc32(out_bytes, SETTINGS_CRC_OFFSET);
    settings_put_le32(&out_bytes[SETTINGS_CRC_OFFSET], crc);
    return true;
}

/**
 * @brief 解码并完整校验 32 字节持久化记录（长度、魔数、版本、保留字节、代数、CRC32 与字段范围）。
 * @param[in] bytes 输入记录字节数组。
 * @param[in] length 实际读取到的字节数。
 * @param[out] out_snapshot 解码成功时输出合法的系统设置快照。
 * @param[out] out_generation 解码成功时输出记录代数（>= 1）。
 * @retval true 记录完整合法。
 * @retval false 长度不足、魔数/版本/保留位/CRC32 错、代数为 0 或字段枚举/音量越界。
 */
bool settings_persistence_decode(
    const uint8_t *bytes,
    size_t length,
    Settings_SnapshotTypeDef *out_snapshot,
    uint64_t *out_generation)
{
    Settings_SnapshotTypeDef candidate;
    uint64_t generation;
    uint32_t expected_crc;
    uint32_t stored_crc;
    uint32_t i;

    if ((bytes == NULL) || (out_snapshot == NULL) || (out_generation == NULL) ||
        (length != SETTINGS_RECORD_BYTES))
    {
        return false;
    }

    if ((settings_get_le32(&bytes[0]) != SETTINGS_RECORD_MAGIC) ||
        (settings_get_le16(&bytes[4]) != SETTINGS_RECORD_VERSION) ||
        (settings_get_le16(&bytes[6]) != 0U))
    {
        return false;
    }

    for (i = 22U; i < SETTINGS_CRC_OFFSET; i++)
    {
        if (bytes[i] != 0U)
        {
            return false;
        }
    }

    generation = settings_get_le64(&bytes[8]);
    if (generation == 0ULL)
    {
        return false;
    }

    expected_crc = settings_crc32(bytes, SETTINGS_CRC_OFFSET);
    stored_crc = settings_get_le32(&bytes[SETTINGS_CRC_OFFSET]);
    if (expected_crc != stored_crc)
    {
        return false;
    }

    (void)memset(&candidate, 0, sizeof(candidate));
    candidate.Appearance = (Settings_AppearanceTypeDef)bytes[16];
    candidate.VolumePercent = bytes[17];
    candidate.AutoLock = (Settings_AutoLockTypeDef)bytes[18];
    candidate.KeyBindings[0] = (Settings_KeyActionTypeDef)bytes[19];
    candidate.KeyBindings[1] = (Settings_KeyActionTypeDef)bytes[20];
    candidate.KeyBindings[2] = (Settings_KeyActionTypeDef)bytes[21];

    if (!settings_snapshot_is_valid(&candidate))
    {
        return false;
    }

    *out_snapshot = candidate;
    *out_generation = generation;
    return true;
}

/**
 * @brief 用机内盘恢复记录按项回填目标快照，仅覆盖本轮会话用户尚未手动修改过的项。
 * @param[in,out] target 当前会话快照，未改动项将被 loaded 覆盖，已改动项保持不变。
 * @param[in] loaded 从机内盘恢复出的有效记录。
 * @param[in] user_edited_mask 本轮会话用户已主动修改过的设置项位掩码（SETTINGS_FIELD_*）。
 */
void settings_persistence_merge_loaded(
    Settings_SnapshotTypeDef *target,
    const Settings_SnapshotTypeDef *loaded,
    uint8_t user_edited_mask)
{
    if ((target == NULL) || (loaded == NULL))
    {
        return;
    }

    if ((user_edited_mask & SETTINGS_FIELD_APPEARANCE) == 0U)
    {
        target->Appearance = loaded->Appearance;
    }
    if ((user_edited_mask & SETTINGS_FIELD_VOLUME) == 0U)
    {
        target->VolumePercent = loaded->VolumePercent;
    }
    if ((user_edited_mask & SETTINGS_FIELD_AUTOLOCK) == 0U)
    {
        target->AutoLock = loaded->AutoLock;
    }
    if ((user_edited_mask & SETTINGS_FIELD_KEY1) == 0U)
    {
        target->KeyBindings[0] = loaded->KeyBindings[0];
    }
    if ((user_edited_mask & SETTINGS_FIELD_KEY2) == 0U)
    {
        target->KeyBindings[1] = loaded->KeyBindings[1];
    }
    if ((user_edited_mask & SETTINGS_FIELD_KEY3) == 0U)
    {
        target->KeyBindings[2] = loaded->KeyBindings[2];
    }
}

/**
 * @brief 在创建任务前整块清零持久化 NOLOAD 存储并初始化两个单写者 ui_cell。
 * @note  由 Boot 任务的 settings_boot_init() 调用一次；不阻塞、不碰文件接口。
 */
void settings_persistence_boot_init(void)
{
    (void)memset(&settings_save_req_storage, 0, sizeof(settings_save_req_storage));
    (void)memset(&settings_persist_status_storage, 0, sizeof(settings_persist_status_storage));
    (void)memset(&settings_bg, 0, sizeof(settings_bg));
    settings_store_defaults(&settings_save_req_storage.Snapshot);
    settings_store_defaults(&settings_persist_status_storage.LoadedSnapshot);
    settings_store_defaults(&settings_bg.latest_req.Snapshot);
    settings_store_defaults(&settings_bg.loaded_snapshot);

    ui_cell_init(&settings_cell_save_request,
                 &settings_save_req_storage,
                 sizeof(settings_save_req_storage),
                 background_task_wake);
    ui_cell_init(&settings_cell_persist_status,
                 &settings_persist_status_storage,
                 sizeof(settings_persist_status_storage),
                 NULL);
    settings_bg.initialized = true;
}

/**
 * @brief 向 GUI 发布最新的后台持久化状态与恢复结果。
 * @param[in] session_only true 表示当前处于无盘或读写故障降级态。
 */
static void settings_bg_publish_status(bool session_only)
{
    Settings_PersistStatusTypeDef status;

    (void)memset(&status, 0, sizeof(status));
    status.LoadedSnapshot = settings_bg.loaded_snapshot;
    status.LoadSeq = settings_bg.load_seq;
    status.SavedEditSeq = settings_bg.saved_edit_seq;
    status.HasLoadedRecord = settings_bg.has_loaded_record;
    status.SessionOnly = session_only;

    settings_bg.session_only_published = true;
    settings_bg.published_session_only = session_only;
    ui_cell_write(&settings_cell_persist_status, &status);
}

/**
 * @brief 选择下一次保存的目标槽位：优先写无效槽，两槽皆有效时覆写代数更旧的槽。
 * @return 目标槽位下标（0 = A，1 = B）。
 */
static uint8_t settings_bg_choose_target_slot(void)
{
    if (!settings_bg.slot_valid[0] && !settings_bg.slot_valid[1])
    {
        return 0U;
    }

    if (settings_bg.slot_valid[0] && !settings_bg.slot_valid[1])
    {
        return 1U;
    }

    if (!settings_bg.slot_valid[0] && settings_bg.slot_valid[1])
    {
        return 0U;
    }

    return (settings_bg.slot_gen[0] <= settings_bg.slot_gen[1]) ? 0U : 1U;
}

/**
 * @brief 汇总双槽探测结论：选最新完好槽或回退默认、发布状态并输出单条恢复日志。
 * @param[in] lock_busy 本圈读需求格是否因锁忙未取到最新份。
 * @return 下一圈建议等待毫秒数。
 */
static uint32_t settings_bg_finalize_load(bool lock_busy)
{
    bool has_valid = false;
    uint8_t best_slot = 0U;
    bool any_io_error = false;
    bool any_corrupt = false;
    char text[SETTINGS_LOG_LINE_BYTES];

    if (settings_bg.slot_valid[0] && settings_bg.slot_valid[1])
    {
        has_valid = true;
        best_slot = (settings_bg.slot_gen[0] >= settings_bg.slot_gen[1]) ? 0U : 1U;
    }
    else if (settings_bg.slot_valid[0])
    {
        has_valid = true;
        best_slot = 0U;
    }
    else if (settings_bg.slot_valid[1])
    {
        has_valid = true;
        best_slot = 1U;
    }

    any_io_error = (settings_bg.probe_results[0] == SETTINGS_SLOT_IO_ERROR) ||
                   (settings_bg.probe_results[1] == SETTINGS_SLOT_IO_ERROR);
    any_corrupt = (settings_bg.probe_results[0] == SETTINGS_SLOT_CORRUPT) ||
                  (settings_bg.probe_results[1] == SETTINGS_SLOT_CORRUPT);

    settings_bg.probe_done = true;
    settings_bg.phase = SETTINGS_BG_PHASE_IDLE;
    settings_bg.load_seq++;

    if (has_valid)
    {
        const uint8_t other = (best_slot == 0U) ? 1U : 0U;
        const char *theme = (settings_bg.probe_snaps[best_slot].Appearance == SETTINGS_APPEARANCE_DEFAULT)
                                ? "Default"
                                : "Solid";

        settings_bg.active_gen = settings_bg.slot_gen[best_slot];
        settings_bg.has_loaded_record = true;
        settings_bg.loaded_snapshot = settings_bg.probe_snaps[best_slot];
        settings_bg.write_failed = false;
        settings_bg_publish_status(false);

        if (settings_bg.probe_results[other] == SETTINGS_SLOT_CORRUPT)
        {
            (void)snprintf(text,
                           sizeof(text),
                           "Loaded slot %c gen=%lu (%s, %u%%, slot %c corrupt)",
                           settings_slot_letter(best_slot),
                           (unsigned long)settings_bg.active_gen,
                           theme,
                           (unsigned)settings_bg.loaded_snapshot.VolumePercent,
                           settings_slot_letter(other));
        }
        else
        {
            (void)snprintf(text,
                           sizeof(text),
                           "Loaded slot %c gen=%lu (%s, %u%%)",
                           settings_slot_letter(best_slot),
                           (unsigned long)settings_bg.active_gen,
                           theme,
                           (unsigned)settings_bg.loaded_snapshot.VolumePercent);
        }
        (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, settings_persist_log_tag, text);
    }
    else if (any_io_error)
    {
        settings_bg.active_gen = 0ULL;
        settings_bg.has_loaded_record = false;
        settings_bg.write_failed = true;
        settings_bg_publish_status(true);

        (void)snprintf(text,
                       sizeof(text),
                       "Load failed status=%d (session only)",
                       (int)settings_bg.last_io_error);
        (void)Service_Log_Post(SERVICE_LOG_LEVEL_WARN, settings_persist_log_tag, text);
    }
    else if (any_corrupt)
    {
        settings_bg.active_gen = 0ULL;
        settings_bg.has_loaded_record = false;
        settings_bg.write_failed = false;
        settings_bg_publish_status(false);

        (void)Service_Log_Post(SERVICE_LOG_LEVEL_WARN,
                               settings_persist_log_tag,
                               "Settings slots corrupt; reset to defaults");
    }
    else
    {
        settings_bg.active_gen = 0ULL;
        settings_bg.has_loaded_record = false;
        settings_bg.write_failed = false;
        settings_bg_publish_status(false);

        (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO,
                               settings_persist_log_tag,
                               "No saved settings; using defaults");
    }

    if (!settings_bg.write_failed &&
        (settings_bg.latest_req.EditSeq != settings_bg.saved_edit_seq))
    {
        return 0U;
    }

    return lock_busy ? 1U : BACKGROUND_WAIT_FOREVER;
}

/**
 * @brief 计算保存失败后的统一收尾：置降级标志、发布 Session only 并输出一条 WARN 日志。
 * @param[in] status 导致保存失败的 Service 状态码。
 * @return BACKGROUND_WAIT_FOREVER（停到 Flash 卷序号变化为止，不刷屏、不死循环重试）。
 */
static uint32_t settings_bg_finish_save_failure(Service_StatusTypeDef status)
{
    char text[SETTINGS_LOG_LINE_BYTES];

    settings_bg.write_failed = true;
    settings_bg.phase = SETTINGS_BG_PHASE_IDLE;
    settings_bg_publish_status(true);

    (void)snprintf(text,
                   sizeof(text),
                   "Save slot %c failed status=%d (session only)",
                   settings_slot_letter(settings_bg.save_target_slot),
                   (int)status);
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_WARN, settings_persist_log_tag, text);
    return BACKGROUND_WAIT_FOREVER;
}

/**
 * @brief 处理文件调用返回卷不可用时的状态复位与重试间隔决定。
 * @return 若卷状态瞬态仍显示已挂载则返回 10 ms 重试，否则返回 BACKGROUND_WAIT_FOREVER。
 */
static uint32_t settings_bg_handle_volume_unavailable(void)
{
    const Volume_StatusTypeDef flash = volume_status(VOLUME_ID_FLASH);

    settings_bg.probe_done = false;
    settings_bg.phase = SETTINGS_BG_PHASE_IDLE;
    settings_bg_publish_status(true);
    return flash.Mounted ? SETTINGS_BUSY_RETRY_MS : BACKGROUND_WAIT_FOREVER;
}

/**
 * @brief 准备下一笔待存修改的归并快照、目标槽位与编码缓冲，准备进入 SAVE_OPEN_RW。
 * @retval true 已编码就绪，可发起写盘。
 * @retval false 快照编码校验失败（防御分支）。
 */
static bool settings_bg_prepare_save(void)
{
    Settings_SnapshotTypeDef to_save = settings_bg.latest_req.Snapshot;

    /* 若 GUI 尚未消化本轮开机恢复记录，按同一逐项掩码先归并盘上未改动项，防覆盖旧配置。 */
    if (settings_bg.has_loaded_record &&
        (settings_bg.latest_req.AckedLoadSeq < settings_bg.load_seq))
    {
        settings_persistence_merge_loaded(
            &to_save,
            &settings_bg.loaded_snapshot,
            settings_bg.latest_req.UserEditedMask);
    }

    settings_bg.save_target_slot = settings_bg_choose_target_slot();
    settings_bg.save_target_edit_seq = settings_bg.latest_req.EditSeq;
    settings_bg.save_next_gen = settings_bg.active_gen + 1ULL;
    settings_bg.save_open_busy_retries = 0U;
    settings_bg.save_create_attempted = false;

    return settings_persistence_encode(&to_save,
                                       settings_bg.save_next_gen,
                                       settings_bg.record_buf);
}

/**
 * @brief 执行一轮探测的下一步（每步至多一次文件调用）。
 * @param[in] lock_busy 本圈读需求格是否因锁忙错过最新份。
 * @return 下一圈建议等待毫秒数。
 */
static uint32_t settings_bg_step_load(bool lock_busy)
{
    Service_StatusTypeDef status;
    uint32_t transferred = 0U;

    switch (settings_bg.phase)
    {
        case SETTINGS_BG_PHASE_LOAD_OPEN:
            status = Service_Filesystem_OpenFile(
                SERVICE_FILESYSTEM_VOLUME_FLASH,
                settings_slot_paths[settings_bg.probe_slot_idx],
                SERVICE_FILESYSTEM_FILE_MODE_READ,
                &settings_bg.handle);
            if (status == SERVICE_OK)
            {
                settings_bg.handle_open = true;
                settings_bg.phase = SETTINGS_BG_PHASE_LOAD_READ;
                return 0U;
            }
            if (status == SERVICE_BUSY)
            {
                return SETTINGS_BUSY_RETRY_MS;
            }
            if (Service_Filesystem_StatusIsVolumeUnavailable(status))
            {
                return settings_bg_handle_volume_unavailable();
            }

            settings_bg.probe_results[settings_bg.probe_slot_idx] =
                (status == SERVICE_ERROR) ? SETTINGS_SLOT_MISSING : SETTINGS_SLOT_IO_ERROR;
            if (status != SERVICE_ERROR)
            {
                settings_bg.last_io_error = status;
            }
            settings_bg.probe_slot_idx++;
            if (settings_bg.probe_slot_idx < SETTINGS_SLOT_COUNT)
            {
                return 0U;
            }
            return settings_bg_finalize_load(lock_busy);

        case SETTINGS_BG_PHASE_LOAD_READ:
            status = Service_Filesystem_ReadFile(
                settings_bg.handle,
                settings_bg.record_buf,
                SETTINGS_RECORD_BYTES,
                &transferred);
            if (status == SERVICE_BUSY)
            {
                return SETTINGS_BUSY_RETRY_MS;
            }
            if (Service_Filesystem_StatusIsVolumeUnavailable(status))
            {
                settings_bg.phase = SETTINGS_BG_PHASE_ABORT_CLOSE;
                return 0U;
            }
            if (status == SERVICE_OK)
            {
                Settings_SnapshotTypeDef decoded;
                uint64_t decoded_gen = 0ULL;

                if (settings_persistence_decode(settings_bg.record_buf,
                                                transferred,
                                                &decoded,
                                                &decoded_gen))
                {
                    settings_bg.probe_results[settings_bg.probe_slot_idx] = SETTINGS_SLOT_VALID;
                    settings_bg.slot_valid[settings_bg.probe_slot_idx] = true;
                    settings_bg.slot_gen[settings_bg.probe_slot_idx] = decoded_gen;
                    settings_bg.probe_snaps[settings_bg.probe_slot_idx] = decoded;
                }
                else
                {
                    settings_bg.probe_results[settings_bg.probe_slot_idx] = SETTINGS_SLOT_CORRUPT;
                }
            }
            else
            {
                settings_bg.probe_results[settings_bg.probe_slot_idx] = SETTINGS_SLOT_IO_ERROR;
                settings_bg.last_io_error = status;
            }
            settings_bg.phase = SETTINGS_BG_PHASE_LOAD_CLOSE;
            return 0U;

        case SETTINGS_BG_PHASE_LOAD_CLOSE:
        default:
            status = Service_Filesystem_CloseFile(settings_bg.handle);
            if (status == SERVICE_BUSY)
            {
                return SETTINGS_BUSY_RETRY_MS;
            }
            settings_bg.handle_open = false;
            settings_bg.handle.Token = 0U;

            if (Service_Filesystem_StatusIsVolumeUnavailable(status))
            {
                return settings_bg_handle_volume_unavailable();
            }
            if ((status != SERVICE_OK) &&
                (settings_bg.probe_results[settings_bg.probe_slot_idx] != SETTINGS_SLOT_VALID))
            {
                settings_bg.probe_results[settings_bg.probe_slot_idx] = SETTINGS_SLOT_IO_ERROR;
                settings_bg.last_io_error = status;
            }

            settings_bg.probe_slot_idx++;
            if (settings_bg.probe_slot_idx < SETTINGS_SLOT_COUNT)
            {
                settings_bg.phase = SETTINGS_BG_PHASE_LOAD_OPEN;
                return 0U;
            }
            return settings_bg_finalize_load(lock_busy);
    }
}

/**
 * @brief 执行一轮双槽保存的下一步（每步至多一次文件调用）。
 * @param[in] lock_busy 本圈读需求格是否因锁忙错过最新份。
 * @return 下一圈建议等待毫秒数。
 */
static uint32_t settings_bg_step_save(bool lock_busy)
{
    Service_StatusTypeDef status;
    uint32_t transferred = 0U;
    char text[SETTINGS_LOG_LINE_BYTES];

    switch (settings_bg.phase)
    {
        case SETTINGS_BG_PHASE_SAVE_OPEN_RW:
            status = Service_Filesystem_OpenFile(
                SERVICE_FILESYSTEM_VOLUME_FLASH,
                settings_slot_paths[settings_bg.save_target_slot],
                SERVICE_FILESYSTEM_FILE_MODE_READ_WRITE,
                &settings_bg.handle);
            if (status == SERVICE_OK)
            {
                settings_bg.handle_open = true;
                settings_bg.phase = SETTINGS_BG_PHASE_SAVE_SEEK;
                return 0U;
            }
            if (status == SERVICE_BUSY)
            {
                if (!settings_bg.save_create_attempted)
                {
                    return SETTINGS_BUSY_RETRY_MS;
                }
                if (settings_bg.save_open_busy_retries < SETTINGS_CREATE_BUSY_MAX_RETRIES)
                {
                    settings_bg.save_open_busy_retries++;
                    return SETTINGS_BUSY_RETRY_MS;
                }
                return settings_bg_finish_save_failure(status);
            }
            if (Service_Filesystem_StatusIsVolumeUnavailable(status))
            {
                return settings_bg_handle_volume_unavailable();
            }
            if ((status == SERVICE_ERROR) && !settings_bg.save_create_attempted)
            {
                /* 目标槽尚不存在（或偶发介质错误），仅尝试一次 CREATE_NEW 建档路径，保持单步至多一次文件调用。 */
                settings_bg.save_create_attempted = true;
                settings_bg.save_open_busy_retries = 0U;
                settings_bg.phase = SETTINGS_BG_PHASE_SAVE_OPEN_CREATE;
                return 0U;
            }
            return settings_bg_finish_save_failure(status);

        case SETTINGS_BG_PHASE_SAVE_OPEN_CREATE:
            status = Service_Filesystem_OpenFile(
                SERVICE_FILESYSTEM_VOLUME_FLASH,
                settings_slot_paths[settings_bg.save_target_slot],
                SERVICE_FILESYSTEM_FILE_MODE_CREATE_NEW,
                &settings_bg.handle);
            if (status == SERVICE_OK)
            {
                settings_bg.handle_open = true;
                settings_bg.phase = SETTINGS_BG_PHASE_SAVE_WRITE;
                return 0U;
            }
            if (status == SERVICE_BUSY)
            {
                if (settings_bg.save_open_busy_retries < SETTINGS_CREATE_BUSY_MAX_RETRIES)
                {
                    settings_bg.save_open_busy_retries++;
                    return SETTINGS_BUSY_RETRY_MS;
                }
                /* 连续返回 SERVICE_BUSY（常见于已有槽文件命中 FR_EXIST）：有界回退一次 READ_WRITE 自愈或收敛失败。 */
                settings_bg.save_open_busy_retries = 0U;
                settings_bg.phase = SETTINGS_BG_PHASE_SAVE_OPEN_RW;
                return 0U;
            }
            if (Service_Filesystem_StatusIsVolumeUnavailable(status))
            {
                return settings_bg_handle_volume_unavailable();
            }
            return settings_bg_finish_save_failure(status);

        case SETTINGS_BG_PHASE_SAVE_SEEK:
            status = Service_Filesystem_SeekFile(settings_bg.handle, 0ULL);
            if (status == SERVICE_OK)
            {
                settings_bg.phase = SETTINGS_BG_PHASE_SAVE_WRITE;
                return 0U;
            }
            if (status == SERVICE_BUSY)
            {
                return SETTINGS_BUSY_RETRY_MS;
            }
            if (Service_Filesystem_StatusIsVolumeUnavailable(status))
            {
                settings_bg.phase = SETTINGS_BG_PHASE_ABORT_CLOSE;
                return 0U;
            }
            settings_bg.save_error = status;
            settings_bg.phase = SETTINGS_BG_PHASE_SAVE_FAIL_CLOSE;
            return 0U;

        case SETTINGS_BG_PHASE_SAVE_WRITE:
            status = Service_Filesystem_WriteFile(
                settings_bg.handle,
                settings_bg.record_buf,
                SETTINGS_RECORD_BYTES,
                &transferred);
            if ((status == SERVICE_OK) && (transferred == SETTINGS_RECORD_BYTES))
            {
                settings_bg.phase = SETTINGS_BG_PHASE_SAVE_SYNC;
                return 0U;
            }
            if (status == SERVICE_BUSY)
            {
                return SETTINGS_BUSY_RETRY_MS;
            }

            /* 写入中途异常或短写可能导致目标槽撕裂，立即标该槽无效，保护另一完好槽。 */
            settings_bg.slot_valid[settings_bg.save_target_slot] = false;
            settings_bg.slot_gen[settings_bg.save_target_slot] = 0ULL;

            if (Service_Filesystem_StatusIsVolumeUnavailable(status))
            {
                settings_bg.phase = SETTINGS_BG_PHASE_ABORT_CLOSE;
                return 0U;
            }
            settings_bg.save_error = (status == SERVICE_OK) ? SERVICE_NO_SPACE : status;
            settings_bg.phase = SETTINGS_BG_PHASE_SAVE_FAIL_CLOSE;
            return 0U;

        case SETTINGS_BG_PHASE_SAVE_SYNC:
            status = Service_Filesystem_SyncFile(settings_bg.handle);
            if (status == SERVICE_OK)
            {
                settings_bg.phase = SETTINGS_BG_PHASE_SAVE_CLOSE;
                return 0U;
            }
            if (status == SERVICE_BUSY)
            {
                return SETTINGS_BUSY_RETRY_MS;
            }

            settings_bg.slot_valid[settings_bg.save_target_slot] = false;
            settings_bg.slot_gen[settings_bg.save_target_slot] = 0ULL;

            if (Service_Filesystem_StatusIsVolumeUnavailable(status))
            {
                settings_bg.phase = SETTINGS_BG_PHASE_ABORT_CLOSE;
                return 0U;
            }
            settings_bg.save_error = status;
            settings_bg.phase = SETTINGS_BG_PHASE_SAVE_FAIL_CLOSE;
            return 0U;

        case SETTINGS_BG_PHASE_SAVE_CLOSE:
            status = Service_Filesystem_CloseFile(settings_bg.handle);
            if (status == SERVICE_BUSY)
            {
                return SETTINGS_BUSY_RETRY_MS;
            }
            settings_bg.handle_open = false;
            settings_bg.handle.Token = 0U;

            if (status == SERVICE_OK)
            {
                settings_bg.slot_valid[settings_bg.save_target_slot] = true;
                settings_bg.slot_gen[settings_bg.save_target_slot] = settings_bg.save_next_gen;
                settings_bg.active_gen = settings_bg.save_next_gen;
                settings_bg.saved_edit_seq = settings_bg.save_target_edit_seq;
                settings_bg.phase = SETTINGS_BG_PHASE_IDLE;
                settings_bg_publish_status(false);

                (void)snprintf(text,
                               sizeof(text),
                               "Saved slot %c gen=%lu",
                               settings_slot_letter(settings_bg.save_target_slot),
                               (unsigned long)settings_bg.active_gen);
                (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, settings_persist_log_tag, text);

                if (settings_bg.latest_req.EditSeq != settings_bg.saved_edit_seq)
                {
                    return 0U;
                }
                return lock_busy ? 1U : BACKGROUND_WAIT_FOREVER;
            }

            if (Service_Filesystem_StatusIsVolumeUnavailable(status))
            {
                return settings_bg_handle_volume_unavailable();
            }

            settings_bg.slot_valid[settings_bg.save_target_slot] = false;
            settings_bg.slot_gen[settings_bg.save_target_slot] = 0ULL;
            return settings_bg_finish_save_failure(status);

        case SETTINGS_BG_PHASE_SAVE_FAIL_CLOSE:
        default:
            status = Service_Filesystem_CloseFile(settings_bg.handle);
            if (status == SERVICE_BUSY)
            {
                return SETTINGS_BUSY_RETRY_MS;
            }
            settings_bg.handle_open = false;
            settings_bg.handle.Token = 0U;
            return settings_bg_finish_save_failure(settings_bg.save_error);
    }
}

/**
 * @brief 执行卷变化或出错时的句柄清理关闭步骤。
 * @return 下一圈建议等待毫秒数。
 */
static uint32_t settings_bg_step_abort_close(void)
{
    const Service_StatusTypeDef status = Service_Filesystem_CloseFile(settings_bg.handle);

    if (status == SERVICE_BUSY)
    {
        return SETTINGS_BUSY_RETRY_MS;
    }

    settings_bg.handle_open = false;
    settings_bg.handle.Token = 0U;
    return settings_bg_handle_volume_unavailable();
}

/**
 * @brief 推进设置持久化后台单步作业：每步至多一次文件调用，处理卷状态、开机恢复与合并落盘。
 * @return 距离下一次调用的建议毫秒数；无待办时返回 BACKGROUND_WAIT_FOREVER。
 * @note  仅由后台任务经 settings_background_step() 调用（ARC-22）。
 */
uint32_t settings_persistence_background_step(void)
{
    const Volume_StatusTypeDef flash = volume_status(VOLUME_ID_FLASH);
    Settings_SaveRequestTypeDef req;
    bool lock_busy = false;

    if (!settings_bg.initialized)
    {
        return BACKGROUND_WAIT_FOREVER;
    }

    if (ui_cell_read_if_changed(&settings_cell_save_request, &req, &settings_bg.save_req_seen))
    {
        settings_bg.latest_req = req;
    }
    else if (ui_cell_changed(&settings_cell_save_request, settings_bg.save_req_seen))
    {
        /* 需求格序号已变但短锁正忙，不可无限睡眠，下一毫秒自行重读（ARC-24）。 */
        lock_busy = true;
    }

    /* 正在持有句柄期间若卷已消失或卷序号跳变，先独立用一步关掉旧句柄再重算状态。 */
    if (settings_bg.handle_open &&
        (!flash.Mounted || (flash.Sequence != settings_bg.seen_volume_seq)))
    {
        settings_bg.phase = SETTINGS_BG_PHASE_ABORT_CLOSE;
        return settings_bg_step_abort_close();
    }

    if (settings_bg.phase == SETTINGS_BG_PHASE_ABORT_CLOSE)
    {
        return settings_bg_step_abort_close();
    }

    if (!flash.Mounted)
    {
        settings_bg.seen_volume_seq = flash.Sequence;
        settings_bg.probe_done = false;
        settings_bg.write_failed = false;
        settings_bg.phase = SETTINGS_BG_PHASE_IDLE;
        settings_bg.slot_valid[0] = false;
        settings_bg.slot_valid[1] = false;
        settings_bg.slot_gen[0] = 0ULL;
        settings_bg.slot_gen[1] = 0ULL;

        if (!settings_bg.session_only_published || !settings_bg.published_session_only)
        {
            settings_bg_publish_status(true);
        }
        return lock_busy ? 1U : BACKGROUND_WAIT_FOREVER;
    }

    /* Flash 卷首次挂载或序号跳变：从槽 A 重新探测两槽记录。 */
    if (!settings_bg.probe_done || (flash.Sequence != settings_bg.seen_volume_seq))
    {
        if ((settings_bg.phase == SETTINGS_BG_PHASE_IDLE) ||
            (flash.Sequence != settings_bg.seen_volume_seq))
        {
            settings_bg.seen_volume_seq = flash.Sequence;
            settings_bg.probe_done = false;
            settings_bg.write_failed = false;
            settings_bg.probe_slot_idx = 0U;
            settings_bg.probe_results[0] = SETTINGS_SLOT_MISSING;
            settings_bg.probe_results[1] = SETTINGS_SLOT_MISSING;
            settings_bg.slot_valid[0] = false;
            settings_bg.slot_valid[1] = false;
            settings_bg.slot_gen[0] = 0ULL;
            settings_bg.slot_gen[1] = 0ULL;
            settings_bg.phase = SETTINGS_BG_PHASE_LOAD_OPEN;
        }
        return settings_bg_step_load(lock_busy);
    }

    if (settings_bg.phase != SETTINGS_BG_PHASE_IDLE)
    {
        return settings_bg_step_save(lock_busy);
    }

    if (settings_bg.write_failed)
    {
        return lock_busy ? 1U : BACKGROUND_WAIT_FOREVER;
    }

    if (settings_bg.latest_req.EditSeq == settings_bg.saved_edit_seq)
    {
        settings_bg.handled_flush_seq = settings_bg.latest_req.FlushSeq;
        return lock_busy ? 1U : BACKGROUND_WAIT_FOREVER;
    }

    /* 检查是否离页/锁屏请求立即冲刷，或停稳合并窗口已满 500 ms。 */
    if (settings_bg.latest_req.FlushSeq != settings_bg.handled_flush_seq)
    {
        settings_bg.handled_flush_seq = settings_bg.latest_req.FlushSeq;
    }
    else
    {
        const uint32_t now_ms = (uint32_t)xTaskGetTickCount();
        const uint32_t elapsed = now_ms - settings_bg.latest_req.LastEditTickMs;

        if (elapsed < SETTINGS_SAVE_SETTLE_MS)
        {
            const uint32_t remain = SETTINGS_SAVE_SETTLE_MS - elapsed;

            return (lock_busy && (remain > 1U)) ? 1U : remain;
        }
    }

    if (!settings_bg_prepare_save())
    {
        return settings_bg_finish_save_failure(SERVICE_INVALID_PARAM);
    }

    settings_bg.phase = SETTINGS_BG_PHASE_SAVE_OPEN_RW;
    return settings_bg_step_save(lock_busy);
}
