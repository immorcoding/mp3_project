/**
  ******************************************************************************
  * @file    platform_temp.c
  * @brief   当前 PCB 的 MCU 结温 Platform 装配。
  ******************************************************************************
  */

#include "Platform/temp/platform_temp.h"

#include "Adapters/stm32_hal/temp/temp_stm32_hal_adapter.h"

#include <stdbool.h>
#include <stddef.h>

#include "adc.h"

/* 校准有效标志与采样忙标志由本 Module 维护，防止首次校准前读取未校正数据以及跨任务并发操作 hadc3。 */
static volatile bool platform_temp_is_calibrated;
static volatile bool platform_temp_busy;

/**
  * @brief  校准当前 PCB 的 ADC3 温度采样通道。
  * @retval PLATFORM_OK 校准成功。
  * @retval PLATFORM_BUSY ADC3 正在被另一调用方使用。
  * @retval PLATFORM_TEMP_ERROR 表示 ADC 校准失败。
  * @note   成功后校准结果由 ADC 保持。HAL_ADC_Stop() 不会使其失效；只有 ADC
  *         被 DeInit、进入 deep-power-down 或复位后才必须重新初始化。
  */
Platform_StatusTypeDef Platform_Temp_Init(void)
{
    bool calibrated;

    if (__atomic_test_and_set(&platform_temp_busy, __ATOMIC_ACQUIRE))
    {
        return PLATFORM_BUSY;
    }

    calibrated = Temp_STM32HAL_Calibrate(&hadc3);
    platform_temp_is_calibrated = calibrated;
    __atomic_clear(&platform_temp_busy, __ATOMIC_RELEASE);

    return calibrated ? PLATFORM_OK : PLATFORM_TEMP_ERROR;
}

/**
  * @brief  读取当前 MCU 的片内温度传感器结温。
  * @param[out] temperature_mC 接收结温的有效地址，单位为毫摄氏度。
  * @retval PLATFORM_OK 成功。
  * @retval PLATFORM_BUSY 另一任务正在采样或校准 ADC3，调用方可延后重试。
  * @retval PLATFORM_TEMP_ERROR 表示参数无效、尚未校准或 ADC 采样/换算失败。
  * @note   调用前必须成功执行 Platform_Temp_Init()。本 Module 只选择当前 PCB
  *         的 ADC3 实例、以无锁原子忙标志保护 hadc3 不被并发踩踏并翻译状态；
  *         ADC 的采样顺序和工厂标定换算由 Adapter 负责。不依赖 FreeRTOS。
  */
Platform_StatusTypeDef Platform_Temp_Read(int32_t *temperature_mC)
{
    bool read_ok;

    if (temperature_mC == NULL)
    {
        return PLATFORM_TEMP_ERROR;
    }

    if (__atomic_test_and_set(&platform_temp_busy, __ATOMIC_ACQUIRE))
    {
        return PLATFORM_BUSY;
    }

    if (!platform_temp_is_calibrated)
    {
        __atomic_clear(&platform_temp_busy, __ATOMIC_RELEASE);
        return PLATFORM_TEMP_ERROR;
    }

    read_ok = Temp_STM32HAL_Read(&hadc3, temperature_mC);
    __atomic_clear(&platform_temp_busy, __ATOMIC_RELEASE);

    return read_ok ? PLATFORM_OK : PLATFORM_TEMP_ERROR;
}
