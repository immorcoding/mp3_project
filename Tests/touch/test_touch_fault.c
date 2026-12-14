/**
 ******************************************************************************
 * @file    test_touch_fault.c
 * @brief   触摸读点失败计数与停用判定的主机行为测试。
 *
 * @details
 *          期望值来自 HWD-7 与 spec #230：读失败只丢这一帧并重试，连续失败达上限
 *          才停用、之后不再重试；任何一次读成功清零连续失败计数；每轮故障最多报告
 *          首次失败、恢复、停用三类事件。
 ******************************************************************************
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "Platform/touch/platform_touch_fault.h"

#define TEST_LIMIT 5u

/**
 * @brief 单次失败后读成功：失败时判重试，恢复报告带首次错误种类与连续失败次数 1。
 */
static void test_single_failure_retries_and_reports_recovery(void)
{
    platform_touch_fault_t fault;
    Platform_Touch_FaultReportTypeDef report;

    platform_touch_fault_init(&fault, TEST_LIMIT);
    assert(!platform_touch_fault_take_report(&fault, &report));

    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK) ==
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
 * @brief 连续失败到上限才停用：前 limit-1 次判重试，第 limit 次判停用；之后的失败仍判停用、不再报告。
 */
static void test_consecutive_failures_disable_at_limit(void)
{
    platform_touch_fault_t fault;
    Platform_Touch_FaultReportTypeDef report;
    uint32_t i;

    platform_touch_fault_init(&fault, TEST_LIMIT);
    for (i = 1u; i < TEST_LIMIT; i++)
    {
        assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_BERR) ==
               PLATFORM_TOUCH_FAULT_RETRY);
    }
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_TIMEOUT) ==
           PLATFORM_TOUCH_FAULT_DISABLE);

    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.Events == (PLATFORM_TOUCH_FAULT_EVENT_FAILED | PLATFORM_TOUCH_FAULT_EVENT_DISABLED));
    assert(report.FirstBusError == PLATFORM_TOUCH_BUS_ERROR_BERR);
    assert(report.DisabledAfter == TEST_LIMIT);

    /* 停用后不再重试；迟到的成功也不撤销停用、不报告恢复。 */
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK) ==
           PLATFORM_TOUCH_FAULT_DISABLE);
    platform_touch_fault_on_success(&fault);
    assert(!platform_touch_fault_take_report(&fault, &report));
    assert(platform_touch_fault_on_failure(&fault, 0u) == PLATFORM_TOUCH_FAULT_DISABLE);
}

/**
 * @brief 任何一次读成功都清零连续失败计数：两段各 limit-1 次失败、中间一次成功，不停用。
 */
static void test_success_resets_consecutive_count(void)
{
    platform_touch_fault_t fault;
    Platform_Touch_FaultReportTypeDef report;
    uint32_t round;
    uint32_t i;

    platform_touch_fault_init(&fault, TEST_LIMIT);
    for (round = 0u; round < 3u; round++)
    {
        for (i = 1u; i < TEST_LIMIT; i++)
        {
            assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_ARLO) ==
                   PLATFORM_TOUCH_FAULT_RETRY);
        }
        platform_touch_fault_on_success(&fault);

        assert(platform_touch_fault_take_report(&fault, &report));
        assert((report.Events & PLATFORM_TOUCH_FAULT_EVENT_DISABLED) == 0u);
        assert(report.RecoveredAfter == TEST_LIMIT - 1u);
    }
}

/**
 * @brief 一轮故障里多次失败只报告一次首次失败，错误种类取首次的，不刷屏。
 */
static void test_one_failure_report_per_episode(void)
{
    platform_touch_fault_t fault;
    Platform_Touch_FaultReportTypeDef report;

    platform_touch_fault_init(&fault, TEST_LIMIT);
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_NACK) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.Events == PLATFORM_TOUCH_FAULT_EVENT_FAILED);
    assert(report.FirstBusError == PLATFORM_TOUCH_BUS_ERROR_NACK);

    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_BERR) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_BERR) ==
           PLATFORM_TOUCH_FAULT_RETRY);
    assert(!platform_touch_fault_take_report(&fault, &report));

    platform_touch_fault_on_success(&fault);
    assert(platform_touch_fault_take_report(&fault, &report));
    assert(report.Events == PLATFORM_TOUCH_FAULT_EVENT_RECOVERED);
    assert(report.RecoveredAfter == 3u);

    /* 下一轮故障重新报告首次失败。 */
    assert(platform_touch_fault_on_failure(&fault, PLATFORM_TOUCH_BUS_ERROR_TIMEOUT) ==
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
    test_consecutive_failures_disable_at_limit();
    test_success_resets_consecutive_count();
    test_one_failure_report_per_episode();
    printf("touch fault tests passed\n");
    return 0;
}
