/**
 ******************************************************************************
 * @file    test_touch_fault.c
 * @brief   触摸读点失败计数与停用判定的主机行为测试。
 *
 * @details
 *          期望值来自 HWD-7、spec #230 与用户 2026-12-14 的决定：读失败只丢这一帧并
 *          重试；从连续失败的第一次起计时，连续失败满 1000 ms 才停用、之后不再重试；
 *          任何一次读成功清零；每轮故障最多报告首次失败、恢复、停用三类事件。
 *          时间由调用方传入（毫秒，32 位回绕）。
 ******************************************************************************
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "Platform/touch/platform_touch_fault.h"

#define TEST_DISABLE_MS 1000u

/**
 * @brief 单次失败后读成功：失败时判重试，恢复报告带首次错误种类与连续失败次数 1。
 */
static void test_single_failure_retries_and_reports_recovery(void)
{
    platform_touch_fault_t fault;
    Platform_Touch_FaultReportTypeDef report;

    platform_touch_fault_init(&fault, TEST_DISABLE_MS);
    assert(!platform_touch_fault_take_report(&fault, &report));

    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK, 5000u) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    platform_touch_fault_on_success(&fault);

    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.Events == (PLATFORM_TOUCH_FAULT_EVENT_FAILED | PLATFORM_TOUCH_FAULT_EVENT_RECOVERED));
    assert(report.FirstBusError == PLATFORM_TOUCH_BUS_ERROR_NACK);
    assert(report.RecoveredAfter == 1u);

    /* 取走即清空；正常读点不产生报告。 */
    platform_touch_fault_on_success(&fault);
    assert(!platform_touch_fault_take_report(&fault, &report));
}

/**
 * @brief 每 16 ms 一次的快速失败：不满 1000 ms 一直重试，第一次满 1000 ms 的失败判停用。
 * @details 失败时刻 0、16、…；976 ms（第 62 次）仍重试，1008 ms（第 64 次）停用。
 */
static void test_fast_failures_disable_once_one_second_elapsed(void)
{
    platform_touch_fault_t fault;
    Platform_Touch_FaultReportTypeDef report;
    uint32_t now;

    platform_touch_fault_init(&fault, TEST_DISABLE_MS);
    for (now = 0u; now < 1000u; now += 16u)
    {
        assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_BERR, now) ==
               PLATFORM_TOUCH_FAULT_RETRY);
    }
    assert(now == 1008u);
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK, now) ==
           PLATFORM_TOUCH_FAULT_DISABLE);

    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.Events == (PLATFORM_TOUCH_FAULT_EVENT_FAILED | PLATFORM_TOUCH_FAULT_EVENT_DISABLED));
    assert(report.FirstBusError == PLATFORM_TOUCH_BUS_ERROR_BERR);
    assert(report.DisabledAfter == 64u);
    assert(report.DisabledAfterMs == 1008u);

    /* 停用后不再重试；迟到的成功也不撤销停用、不报告恢复。 */
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK, 1024u) ==
           PLATFORM_TOUCH_FAULT_DISABLE);
    platform_touch_fault_on_success(&fault);
    assert(!platform_touch_fault_take_report(&fault, &report));
    assert(platform_touch_fault_on_failure(&fault, 0u, 2000u) == PLATFORM_TOUCH_FAULT_DISABLE);
}

/**
 * @brief 超时类失败（每次约 116 ms：100 ms 超时加 16 ms 读点周期）次数少，但满 1000 ms 即停用。
 * @details 失败时刻 0、116、…、928（第 9 次）重试，1044 ms（第 10 次）停用。
 */
static void test_slow_timeout_failures_disable_by_time_not_count(void)
{
    platform_touch_fault_t fault;
    Platform_Touch_FaultReportTypeDef report;
    uint32_t i;

    platform_touch_fault_init(&fault, TEST_DISABLE_MS);
    for (i = 0u; i < 9u; i++)
    {
        assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_TIMEOUT, i * 116u) ==
               PLATFORM_TOUCH_FAULT_RETRY);
    }
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_TIMEOUT, 1044u) ==
           PLATFORM_TOUCH_FAULT_DISABLE);

    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.FirstBusError == PLATFORM_TOUCH_BUS_ERROR_TIMEOUT);
    assert(report.DisabledAfter == 10u);
    assert(report.DisabledAfterMs == 1044u);
}

/**
 * @brief 任何一次读成功都清零：失败 900 ms、成功、再失败 900 ms，计时从第二段起点重算，不停用。
 */
static void test_success_restarts_the_failure_window(void)
{
    platform_touch_fault_t fault;
    Platform_Touch_FaultReportTypeDef report;
    uint32_t now;

    platform_touch_fault_init(&fault, TEST_DISABLE_MS);
    for (now = 0u; now <= 900u; now += 100u)
    {
        assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_ARLO, now) ==
               PLATFORM_TOUCH_FAULT_RETRY);
    }
    platform_touch_fault_on_success(&fault);
    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.RecoveredAfter == 10u);
    assert((report.Events & PLATFORM_TOUCH_FAULT_EVENT_DISABLED) == 0u);

    for (now = 1000u; now <= 1900u; now += 100u)
    {
        assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_ARLO, now) ==
               PLATFORM_TOUCH_FAULT_RETRY);
    }
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_ARLO, 2000u) ==
           PLATFORM_TOUCH_FAULT_DISABLE);
}

/**
 * @brief 毫秒计数 32 位回绕时仍按经过时长判定。
 */
static void test_window_survives_tick_wraparound(void)
{
    platform_touch_fault_t fault;
    const uint32_t start = 0xFFFFFF00u;

    platform_touch_fault_init(&fault, TEST_DISABLE_MS);
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK, start) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK, start + 999u) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK, start + 1000u) ==
           PLATFORM_TOUCH_FAULT_DISABLE);
}

/**
 * @brief 一轮故障里多次失败只报告一次首次失败，错误种类取首次的，不刷屏。
 */
static void test_one_failure_report_per_episode(void)
{
    platform_touch_fault_t fault;
    Platform_Touch_FaultReportTypeDef report;

    platform_touch_fault_init(&fault, TEST_DISABLE_MS);
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK, 0u) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.Events == PLATFORM_TOUCH_FAULT_EVENT_FAILED);
    assert(report.FirstBusError == PLATFORM_TOUCH_BUS_ERROR_NACK);

    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_BERR, 16u) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_BERR, 32u) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    assert(!platform_touch_fault_take_report(&fault, &report));

    platform_touch_fault_on_success(&fault);
    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.Events == PLATFORM_TOUCH_FAULT_EVENT_RECOVERED);
    assert(report.RecoveredAfter == 3u);

    /* 下一轮故障重新报告首次失败。 */
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_TIMEOUT, 64u) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.Events == PLATFORM_TOUCH_FAULT_EVENT_FAILED);
    assert(report.FirstBusError == PLATFORM_TOUCH_BUS_ERROR_TIMEOUT);
}

/**
 * @brief 依次运行全部用例。
 * @return 0 表示全部通过；失败时 assert 终止进程。
 */
int main(void)
{
    test_single_failure_retries_and_reports_recovery();
    test_fast_failures_disable_once_one_second_elapsed();
    test_slow_timeout_failures_disable_by_time_not_count();
    test_success_restarts_the_failure_window();
    test_window_survives_tick_wraparound();
    test_one_failure_report_per_episode();
    printf("touch fault tests passed\n");
    return 0;
}
