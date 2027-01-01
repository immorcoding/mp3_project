/**
  ******************************************************************************
  * @file    settings_foreground.c
  * @brief   设置应用的前台任务单步实现：同步 SD/Flash 卷快照与按需 2 s 低频结温采样。
  *
  * @details
  *          所有状态放 `.apps_sdram`（NOLOAD，由 settings_foreground_boot_init() 整块清零，HWD-2）。
  *          本文件不调用任何文件接口（尤其不碰 Flash 卷，符合 ARC-26）；卷状态与容量全部无锁读取，
  *          仅当 GUI 经需求格报告 Settings 处于主界面前台可见且未锁屏时，才按 2 s 周期调用
  *          Platform_Temp_Read() 采样结温；离开页面或锁屏后立即停止采样并返回 FOREGROUND_WAIT_FOREVER。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_foreground.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "APP/apps/settings/settings_about.h"
#include "APP/apps/settings/settings_config.h"
#include "APP/tasks/foreground/foreground_task_config.h"
#include "APP/tasks/volume/volume_event.h"
#include "APP/ui_cell/ui_cell.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"
#include "Platform/temp/platform_temp.h"

/** @brief 设置应用前台状态；放 `.apps_sdram`（NOLOAD，boot_init 整块清零）。 */
typedef struct
{
    bool initialized;          /**< 是否已向结果格发布过初始卷快照。 */
    uint32_t request_seen;     /**< 需求格已见序号（初值 0）。 */
    bool settings_visible;     /**< 最近读到的 Settings 前台可见标志。 */
    uint32_t sd_seq_seen;      /**< 上次处理的 SD 卷序号。 */
    bool sd_mounted_seen;      /**< 上次处理的 SD 挂载位。 */
    uint64_t sd_capacity_seen; /**< 上次处理的 SD 容量字节数。 */
    uint32_t flash_seq_seen;   /**< 上次处理的 Flash 卷序号。 */
    bool flash_mounted_seen;   /**< 上次处理的 Flash 挂载位。 */
    bool temp_sampled;         /**< 是否已完成过至少一次结温采样尝试。 */
    bool temp_valid;           /**< 当前缓存结温是否有效。 */
    int32_t temp_mC;           /**< 当前缓存结温（毫摄氏度）。 */
    uint32_t last_temp_ms;     /**< 最近一次结温采样尝试的时间戳（毫秒）。 */
} Settings_ForegroundStateTypeDef;

static Settings_ForegroundStateTypeDef settings_fg_state
    __attribute__((section(SETTINGS_SDRAM_SECTION), aligned(4)));

/**
 * @brief 在创建任务前整块清零前台运行状态（NOLOAD 段初始化，HWD-2）。
 * @note  由 Boot 任务的 settings_boot_init() 调用一次；不阻塞、不碰文件。
 */
void settings_foreground_boot_init(void)
{
    (void)memset(&settings_fg_state, 0, sizeof(settings_fg_state));
}

/**
 * @brief 同步一次卷状态快照（SD 与 Flash）以及可见期内的低频结温采样，并把变化写入结果格。
 * @return 下一次前台等待毫秒数：不可见且无锁忙时为 FOREGROUND_WAIT_FOREVER；
 *         可见时返回距下一次 2 s 结温采样的剩余毫秒数；锁忙或 ADC 忙时返回短重试延迟。
 * @note  仅由 Foreground Task 调用；不碰任何文件接口（ARC-26），单步耗时远低于 50 ms 预算。
 */
uint32_t settings_foreground_step(void)
{
    Settings_AboutRequestTypeDef request;
    Volume_StatusTypeDef sd_status;
    Volume_StatusTypeDef flash_status;
    uint64_t sd_capacity = 0ULL;
    bool lock_busy = false;
    bool dirty = false;
    uint32_t next_wait_ms = FOREGROUND_WAIT_FOREVER;

    /* 1. 读 GUI 需求格：序号变化但锁被占时必须返回 1 ms 重试，不能睡死丢需求（ARC-24）。 */
    if (ui_cell_read_if_changed(&settings_cell_about_request, &request, &settings_fg_state.request_seen))
    {
        settings_fg_state.settings_visible = request.settings_visible;
    }
    else if (ui_cell_changed(&settings_cell_about_request, settings_fg_state.request_seen))
    {
        lock_busy = true;
    }

    /* 2. 无锁读取 SD / Flash 卷状态与 SD 容量快照（卷事件会自动唤醒前台任务）。 */
    sd_status = volume_status(VOLUME_ID_SD);
    flash_status = volume_status(VOLUME_ID_FLASH);

    if (sd_status.Mounted)
    {
        if (!volume_event_capacity(VOLUME_ID_SD, &sd_capacity))
        {
            sd_capacity = settings_fg_state.sd_capacity_seen;
            lock_busy = true;
        }
    }

    if (!settings_fg_state.initialized ||
        (sd_status.Sequence != settings_fg_state.sd_seq_seen) ||
        (sd_status.Mounted != settings_fg_state.sd_mounted_seen) ||
        (sd_capacity != settings_fg_state.sd_capacity_seen) ||
        (flash_status.Sequence != settings_fg_state.flash_seq_seen) ||
        (flash_status.Mounted != settings_fg_state.flash_mounted_seen))
    {
        settings_fg_state.sd_seq_seen = sd_status.Sequence;
        settings_fg_state.sd_mounted_seen = sd_status.Mounted;
        settings_fg_state.sd_capacity_seen = sd_capacity;
        settings_fg_state.flash_seq_seen = flash_status.Sequence;
        settings_fg_state.flash_mounted_seen = flash_status.Mounted;
        dirty = true;
    }

    /* 3. 仅当 Settings 在主界面前台可见且未锁屏时按 2 s 周期采样 MCU 结温；离屏或锁屏立即停采。 */
    if (settings_fg_state.settings_visible)
    {
        const uint32_t now_ms = (uint32_t)xTaskGetTickCount();
        const uint32_t elapsed_ms = (uint32_t)(now_ms - settings_fg_state.last_temp_ms);
        const bool due = !settings_fg_state.temp_sampled || (elapsed_ms >= SETTINGS_TEMP_SAMPLE_PERIOD_MS);

        if (due)
        {
            int32_t sample_mC = 0;
            const Platform_StatusTypeDef temp_status = Platform_Temp_Read(&sample_mC);

            if (temp_status == PLATFORM_OK)
            {
                settings_fg_state.temp_sampled = true;
                settings_fg_state.last_temp_ms = now_ms;
                if (!settings_fg_state.temp_valid || (settings_fg_state.temp_mC != sample_mC))
                {
                    settings_fg_state.temp_valid = true;
                    settings_fg_state.temp_mC = sample_mC;
                    dirty = true;
                }
                next_wait_ms = SETTINGS_TEMP_SAMPLE_PERIOD_MS;
            }
            else if (temp_status == PLATFORM_BUSY)
            {
                /* ADC3 正被 Monitor Task 使用：保留既有温度读数，短退避后重试。 */
                next_wait_ms = SETTINGS_TEMP_BUSY_RETRY_MS;
            }
            else
            {
                settings_fg_state.temp_sampled = true;
                settings_fg_state.last_temp_ms = now_ms;
                if (settings_fg_state.temp_valid)
                {
                    settings_fg_state.temp_valid = false;
                    dirty = true;
                }
                next_wait_ms = SETTINGS_TEMP_SAMPLE_PERIOD_MS;
            }
        }
        else
        {
            next_wait_ms = SETTINGS_TEMP_SAMPLE_PERIOD_MS - elapsed_ms;
        }
    }

    if (dirty)
    {
        Settings_AboutResultTypeDef result;

        result.valid = true;
        result.sd_mounted = settings_fg_state.sd_mounted_seen;
        result.sd_capacity_bytes = settings_fg_state.sd_capacity_seen;
        result.flash_mounted = settings_fg_state.flash_mounted_seen;
        result.temp_valid = settings_fg_state.temp_valid;
        result.temp_mC = settings_fg_state.temp_mC;
        ui_cell_write(&settings_cell_about_result, &result);
        settings_fg_state.initialized = true;
    }

    if (lock_busy && (next_wait_ms > SETTINGS_CELL_LOCK_RETRY_MS))
    {
        next_wait_ms = SETTINGS_CELL_LOCK_RETRY_MS;
    }

    return next_wait_ms;
}
