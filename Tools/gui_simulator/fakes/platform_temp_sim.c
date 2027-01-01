/**
  ******************************************************************************
  * @file    platform_temp_sim.c
  * @brief   GUI 模拟器的 Platform Temp 替身：每次采样输出确定性递增的毫摄氏度读数。
  ******************************************************************************
  */

#include "fakes/platform_temp_sim.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "Platform/temp/platform_temp.h"

#define PLATFORM_TEMP_SIM_BASE_MC  (41800)  /* 首次采样返回 41.8 C。 */
#define PLATFORM_TEMP_SIM_STEP_MC  (500)    /* 后续每次采样递增 0.5 C，便于截图核对刷新与停采。 */

static uint32_t platform_temp_sim_samples;

/**
 * @brief 复位模拟器结温采样计数。
 */
void platform_temp_sim_init(void)
{
    platform_temp_sim_samples = 0U;
}

/**
 * @brief 模拟器结温校准替身。
 * @retval PLATFORM_OK 恒成功。
 */
Platform_StatusTypeDef Platform_Temp_Init(void)
{
    return PLATFORM_OK;
}

/**
 * @brief 模拟器结温采样替身：返回确定性毫摄氏度并打印采样日志供核对。
 * @param[out] temperature_mC 输出毫摄氏度。
 * @retval PLATFORM_OK 已写入温度。
 * @retval PLATFORM_TEMP_ERROR 指针为空。
 */
Platform_StatusTypeDef Platform_Temp_Read(int32_t *temperature_mC)
{
    int32_t value;

    if (temperature_mC == NULL)
    {
        return PLATFORM_TEMP_ERROR;
    }

    value = PLATFORM_TEMP_SIM_BASE_MC + (int32_t)(platform_temp_sim_samples * (uint32_t)PLATFORM_TEMP_SIM_STEP_MC);
    platform_temp_sim_samples++;
    *temperature_mC = value;
    printf("[temp] sample #%u -> %ld.%ld C\n",
           (unsigned)platform_temp_sim_samples,
           (long)(value / 1000),
           (long)((value % 1000) / 100));
    return PLATFORM_OK;
}
