/**
  ******************************************************************************
  * @file    cortex_m7_cycle_counter_adapter.h
  * @brief   Cortex-M7 DWT 周期计数器的公共 Adapter Interface。
  *
  * @details
  *          本 Module 封装 CoreDebug、DWT 与 SystemCoreClock，使 Platform 诊断无需
  *          直接了解 Cortex-M7 核心寄存器。周期计数器为全局硬件资源；调用者必须在
  *          普通上下文串行使用 Start() 与 Read()，并在 32 位计数器回绕前完成单次测量。
  ******************************************************************************
  */

#ifndef CORTEX_M7_CYCLE_COUNTER_ADAPTER_H
#define CORTEX_M7_CYCLE_COUNTER_ADAPTER_H

#include <stdbool.h>
#include <stdint.h>

/* 32 位周期计数器 480 MHz 下约 8.9 s 回绕；区间达到这个 tick 数（1 kHz tick 下 4 s，取回绕周期的一半以内并留足余量）就改用 tick 量，供 CortexM7CycleCounter_ElapsedUs() 的 wrap_limit_ticks 使用。 */
#define CORTEX_M7_CYCLE_COUNTER_WRAP_LIMIT_TICKS 4000U

bool CortexM7CycleCounter_Start(void);
uint32_t CortexM7CycleCounter_Read(void);
uint32_t CortexM7CycleCounter_GetFrequencyHz(void);

/**
 * @brief 把周期数换成微秒。
 * @param[in] cycles 周期数（32 位无符号差，回绕不影响）。
 * @return 微秒（向下取整）；计数器没启动（频率不足 1 MHz）时为 0，不会误报。
 */
static inline uint32_t CortexM7CycleCounter_CyclesToUs(uint32_t cycles)
{
    const uint32_t cycles_per_us = CortexM7CycleCounter_GetFrequencyHz() / 1000000U;

    return (cycles_per_us == 0U) ? 0U : (cycles / cycles_per_us);
}

/**
 * @brief 两个时间点之间的微秒数：区间短时按周期计数（微秒精度），区间长或计数器不可用时按 tick（毫秒精度）。
 * @param[in] from_cycles 起点的周期计数。
 * @param[in] to_cycles 终点的周期计数，不早于起点。
 * @param[in] tick_delta 起点到终点经过的 tick 数（无符号差）。
 * @param[in] tick_rate_hz 内核 tick 频率，须在 1 到 1000000 之间。
 * @param[in] wrap_limit_ticks 区间达到这个 tick 数就改用 tick：32 位周期计数 480 MHz 下约 8.9 s 回绕，
 *            取回绕周期的一半以内并留足余量。
 * @return 微秒，饱和在 32 位。
 */
static inline uint32_t CortexM7CycleCounter_ElapsedUs(uint32_t from_cycles,
                                                      uint32_t to_cycles,
                                                      uint32_t tick_delta,
                                                      uint32_t tick_rate_hz,
                                                      uint32_t wrap_limit_ticks)
{
    const uint32_t cycles_per_us = CortexM7CycleCounter_GetFrequencyHz() / 1000000U;
    uint64_t microseconds;

    if ((cycles_per_us == 0U) || (tick_delta >= wrap_limit_ticks))
    {
        microseconds = (uint64_t)tick_delta * (1000000U / tick_rate_hz);
        return (microseconds > UINT32_MAX) ? UINT32_MAX : (uint32_t)microseconds;
    }

    return (to_cycles - from_cycles) / cycles_per_us;
}

#endif /* CORTEX_M7_CYCLE_COUNTER_ADAPTER_H */
