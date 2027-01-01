/**
  ******************************************************************************
  * @file    volume_sim.c
  * @brief   GUI 模拟器的卷事件与容量快照替身：SD 联动 music_sim，Flash 支持脚本关闭。
  ******************************************************************************
  */

#include "fakes/volume_sim.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "APP/tasks/volume/volume_event.h"
#include "fakes/music_sim.h"

/** @brief 模拟一张典型 32 GB SD 卡（31,914,983,424 B -> 29.7 GB）。 */
#define VOLUME_SIM_SD_CAPACITY_BYTES  (31914983424ULL)

static bool volume_sim_flash_mounted = true;

/**
 * @brief 初始化模拟器卷状态（设置 Flash 机内卷是否就绪）。
 * @param[in] flash_mounted true 表示机内卷已挂载，false 模拟机内卷不可用。
 */
void volume_sim_init(bool flash_mounted)
{
    volume_sim_flash_mounted = flash_mounted;
}

/**
 * @brief 模拟器卷状态替身：SD 同步反映 music_sim 挂载状态与代次，Flash 反映启动参数。
 * @param[in] volume 卷编号。
 * @return 当前模拟卷状态。
 */
Volume_StatusTypeDef volume_status(Volume_IdTypeDef volume)
{
    Volume_StatusTypeDef status = {false, 0U};

    if (volume == VOLUME_ID_SD)
    {
        status.Mounted = music_sim_mounted();
        status.Sequence = music_sim_generation_get();
        return status;
    }

    if (volume == VOLUME_ID_FLASH)
    {
        status.Mounted = volume_sim_flash_mounted;
        status.Sequence = volume_sim_flash_mounted ? 1U : 0U;
        return status;
    }

    return status;
}

/**
 * @brief 模拟器卷容量快照替身：SD 挂载时返回固定容量，未挂载返回 0。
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
        *capacity_bytes = music_sim_mounted() ? VOLUME_SIM_SD_CAPACITY_BYTES : 0ULL;
        return true;
    }

    *capacity_bytes = 0ULL;
    return true;
}
