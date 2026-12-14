/**
  ******************************************************************************
  * @file    platform_touch.c
  * @brief   当前 PCB FT6X36、I2C2 与 TP_RST 的 Platform 装配实现。
  *
  * @details
  *          本 Module 长期持有 FT6X36 Device 和 STM32 HAL I2C/GPIO Adapter
  *          Context，将 CubeMX 的 I2C2、TP_RST 与本板触摸地址装配为上层只需
  *          了解的初始化和 Chip ID 读取能力。TP_IRQ 暂不参与轮询式最小链路。
  *          读点失败按 HWD-7 只丢这一帧并重置 I2C2，连续失败满约 1 s 才停用；
  *          调度器启动后不直接写日志（DIAG-1），故障事件经
  *          Platform_Touch_TakeFaultReport() 交给 GUI Service 记录。
  ******************************************************************************
  */

#include "Platform/touch/platform_touch.h"
#include "Platform/touch/platform_touch_config.h"
#include "Platform/touch/platform_touch_fault.h"

#include "Adapters/stm32_hal/ft6x36_i2c/ft6x36_i2c_stm32_hal_adapter.h"
#include "Components/ft6x36/ft6x36.h"
#include "Components/log/log.h"
#include "i2c.h"
#include "main.h"

/** @brief 当前 PCB 唯一的 FT6X36 Device 实例。 */
static FT6X36_HandleTypeDef hplatform_touch = {
    .Address7Bit = PLATFORM_TOUCH_I2C_ADDRESS_7BIT
};

/**
  * @brief 本板 FT6X36 使用的 I2C2 和复位 GPIO Adapter Context。
  * @note  I2C Handle、TP_RST 引脚与低有效极性均由 Platform 装配；Adapter 不会
  *        自行选择 CubeMX 实例或 PCB 资源。
  */
static FT6X36_I2C_STM32HALAdapterTypeDef hplatform_touch_adapter = {
    .I2CHandle = &hi2c2,
    .ResetPort = TP_RST_GPIO_Port,
    .ResetPin = TP_RST_Pin,
    .ResetAssertState = GPIO_PIN_RESET,
    .ProbeTrials = PLATFORM_TOUCH_I2C_PROBE_TRIALS,
    .TimeoutMs = PLATFORM_TOUCH_I2C_TIMEOUT_MS
};

/* 仅在启动与 GUI Task 中读写；false 表示不得再进入触摸 I2C 访问路径。 */
static bool platform_touch_available;

/* 读点连续失败计数与待取走的故障报告；与 platform_touch_available 同样只在 GUI Task 中访问。 */
static platform_touch_fault_t platform_touch_fault;

/* 故障注入钩子的读点序号；钩子关闭时不使用。 */
static uint32_t platform_touch_hook_reads;

/**
  * @brief  故障注入钩子：本次读点是否按配置的模式假装失败。
  * @retval true 跳过 I2C，按一次读失败处理。
  * @note   写成 if 而不是 #if，钩子关闭的默认构建也编译这段（DIAG-7），
  *         常量条件由编译器消除。
  */
static bool platform_touch_hook_should_fail(void)
{
    if (PLATFORM_TOUCH_HOOK_FAULT == 1u)
    {
        platform_touch_hook_reads++;
        return (platform_touch_hook_reads % PLATFORM_TOUCH_HOOK_FAULT_SINGLE_EVERY) == 0u;
    }

    if (PLATFORM_TOUCH_HOOK_FAULT == 2u)
    {
        if (platform_touch_hook_reads < PLATFORM_TOUCH_HOOK_FAULT_CONTINUOUS_AFTER)
        {
            platform_touch_hook_reads++;
        }
        return platform_touch_hook_reads >= PLATFORM_TOUCH_HOOK_FAULT_CONTINUOUS_AFTER;
    }

    return false;
}

/**
  * @brief  把 HAL I2C 错误码与 Port 状态归为对上发布的总线错误种类。
  * @param[in] hal_error 失败后立即读到的 HAL_I2C_ERROR_* 组合。
  * @param[in] port_status Device 记下的归一化 Port 状态。
  * @retval PLATFORM_TOUCH_BUS_ERROR_* 组合，至少一位。
  */
static uint32_t platform_touch_map_bus_error(uint32_t hal_error,
                                             FT6X36_PortStatusTypeDef port_status)
{
    uint32_t bus_error = 0u;

    if ((hal_error & HAL_I2C_ERROR_BERR) != 0u)
    {
        bus_error |= PLATFORM_TOUCH_BUS_ERROR_BERR;
    }
    if ((hal_error & HAL_I2C_ERROR_ARLO) != 0u)
    {
        bus_error |= PLATFORM_TOUCH_BUS_ERROR_ARLO;
    }
    if ((hal_error & HAL_I2C_ERROR_AF) != 0u)
    {
        bus_error |= PLATFORM_TOUCH_BUS_ERROR_NACK;
    }
    if (((hal_error & HAL_I2C_ERROR_TIMEOUT) != 0u) ||
        (port_status == FT6X36_PORT_TIMEOUT))
    {
        bus_error |= PLATFORM_TOUCH_BUS_ERROR_TIMEOUT;
    }
    if (((hal_error & ~(HAL_I2C_ERROR_BERR | HAL_I2C_ERROR_ARLO |
                        HAL_I2C_ERROR_AF | HAL_I2C_ERROR_TIMEOUT)) != 0u) ||
        (bus_error == 0u))
    {
        bus_error |= PLATFORM_TOUCH_BUS_ERROR_OTHER;
    }

    return bus_error;
}

/**
  * @brief  处理一次读点失败：计数计时，连续失败未满停用时长则重置 I2C2 并让 Device 回到可读。
  * @param[in] bus_error 本次失败的 PLATFORM_TOUCH_BUS_ERROR_* 组合。
  * @note   不复位触摸芯片（FT6X36_Init() 要阻塞约 0.2 s）。I2C 重置或清除失败不单独
  *         处理：下一帧读取会再失败并计数，最终按上限停用。
  */
static void platform_touch_handle_read_failure(uint32_t bus_error)
{
    /* HAL 毫秒时基（HAL_GetTick），回绕由失败计数块处理。 */
    if (platform_touch_fault_on_failure(&platform_touch_fault, bus_error, HAL_GetTick()) ==
        PLATFORM_TOUCH_FAULT_DISABLE)
    {
        platform_touch_available = false;
        return;
    }

    (void)FT6X36_I2C_STM32HALAdapter_ResetBus(&hplatform_touch_adapter);
    (void)FT6X36_ClearReadError(&hplatform_touch);
}

/**
  * @brief  初始化当前 PCB 的 FT6X36 并确认 I2C2 通信可用。
  * @retval PLATFORM_OK 触摸控制器已完成启动初始化且可读取寄存器。
  * @retval PLATFORM_TOUCH_ERROR Adapter 绑定、初始化或 I2C 地址探测失败。
  * @note   本 Module 不设置 LCD 电源轨；调用者必须先完成当前显示模组所需的
  *         供电。当前实现只允许由 app_init() 经 Platform_Init() 在 FreeRTOS
  *         调度器启动前调用，这样触摸的供电策略仍由 Platform LCD/Power 单独
  *         拥有。
  */
Platform_StatusTypeDef Platform_Touch_Init(void)
{
    /* 重新初始化失败时，不能泄漏上一次成功初始化留下的可用状态。 */
    platform_touch_available = false;
    platform_touch_fault_init(&platform_touch_fault, PLATFORM_TOUCH_FAULT_DISABLE_MS);

    if (FT6X36_I2C_STM32HALAdapter_Bind(&hplatform_touch,
                                         &hplatform_touch_adapter) != FT6X36_OK)
    {
        (void)LOG_Printf(LOG_LEVEL_ERROR, "TOUCH", "I2C adapter bind failed.");
        return PLATFORM_TOUCH_ERROR;
    }

    if (FT6X36_Init(&hplatform_touch) != FT6X36_OK)
    {
        (void)LOG_Printf(LOG_LEVEL_ERROR,
                         "TOUCH",
                         "initialization failed: error=%u, port=%u.",
                         (unsigned int)hplatform_touch.ErrorCode,
                         (unsigned int)hplatform_touch.LastPortStatus);
        return PLATFORM_TOUCH_ERROR;
    }

    platform_touch_available = true;
    return PLATFORM_OK;
}

/**
  * @brief  查询当前触摸硬件是否仍可供上层读取。
  * @retval true 最近一次初始化成功，且读点未因连续失败满停用时长而停用。
  * @retval false 初始化失败，或读点连续失败已满停用时长（停用后不再重试）。
  * @note   该查询不访问 I2C。当前只由启动阶段和唯一 GUI Task 使用，故无需额外
  *         同步；未来若由多个 Task 共享触摸能力，应重新定义状态并发规则。
  */
bool Platform_Touch_IsAvailable(void)
{
    return platform_touch_available;
}

/**
  * @brief  读取当前触摸控制器返回的原始 Chip ID 字节。
  * @param  chip_id 接收 Chip ID 的有效地址。
  * @retval PLATFORM_OK 成功读取寄存器 0xA3。
  * @retval PLATFORM_TOUCH_ERROR 参数无效、控制器未初始化或 I2C 读取失败。
  * @note   当前不比较固定 ID 值；日志中的实际结果将用于确认当前模组的具体
  *         FT6X36 系列型号，再决定后续是否增加型号校验。
  */
Platform_StatusTypeDef Platform_Touch_ReadID(uint8_t *chip_id)
{
    if (FT6X36_ReadID(&hplatform_touch, chip_id) != FT6X36_OK)
    {
        (void)LOG_Printf(LOG_LEVEL_ERROR,
                         "TOUCH",
                         "Chip ID read failed: error=%u, port=%u, reg=0x%02X.",
                         (unsigned int)hplatform_touch.ErrorCode,
                         (unsigned int)hplatform_touch.LastPortStatus,
                         (unsigned int)hplatform_touch.LastFailedRegister);
        return PLATFORM_TOUCH_ERROR;
    }

    return PLATFORM_OK;
}

/**
  * @brief  读取当前触摸控制器的第一触点原始状态和坐标。
  * @param  point 接收原始按下状态与 X/Y 的有效地址。
  * @retval PLATFORM_OK 触点帧读取成功；无触摸时 IsPressed 为 false。
  * @retval PLATFORM_TOUCH_ERROR 参数无效、触摸已停用，或本帧读取失败。
  * @note   本 Module 不转换坐标方向或解释多指手势；这些 UI 语义由调用者按
  *         当前显示方向决定。当前实现只转发 FT6X36 的第一触点。
  *         HWD-7：本帧失败时 point 报告释放，并已重置 I2C2 供下一帧重试；连续失败
  *         持续满 PLATFORM_TOUCH_FAULT_DISABLE_MS 才停用。不在此记日志。
  */
Platform_StatusTypeDef Platform_Touch_ReadRawPoint(
    Platform_Touch_RawPointTypeDef *point)
{
    FT6X36_RawPointTypeDef raw_point;

    if (point == NULL)
    {
        return PLATFORM_TOUCH_ERROR;
    }

    point->IsPressed = false;
    point->X = 0u;
    point->Y = 0u;

    if (!platform_touch_available)
    {
        return PLATFORM_TOUCH_ERROR;
    }

    if (platform_touch_hook_should_fail())
    {
        platform_touch_handle_read_failure(PLATFORM_TOUCH_BUS_ERROR_INJECTED);
        return PLATFORM_TOUCH_ERROR;
    }

    if (FT6X36_ReadRawPoint(&hplatform_touch, &raw_point) != FT6X36_OK)
    {
        /* HAL 错误码要在重置外设之前读：DeInit 会把它清零。 */
        platform_touch_handle_read_failure(platform_touch_map_bus_error(
            FT6X36_I2C_STM32HALAdapter_GetBusError(&hplatform_touch_adapter),
            hplatform_touch.LastPortStatus));
        return PLATFORM_TOUCH_ERROR;
    }

    platform_touch_fault_on_success(&platform_touch_fault);
    point->IsPressed = raw_point.IsPressed;
    point->X = raw_point.X;
    point->Y = raw_point.Y;
    return PLATFORM_OK;
}

/**
  * @brief  取走自上次取走以来的读点故障报告。
  * @param[out] report 接收报告的有效地址；无事件时写入全 0。
  * @retval true 有首次失败、恢复或停用事件，report 有效。
  * @retval false 无事件或参数无效。
  * @note   不访问 I2C。与读点同在唯一 GUI Task 中调用（GUI Service 在 LVGL 读点
  *         回调之外取走并记日志），无需额外同步。
  */
bool Platform_Touch_TakeFaultReport(Platform_Touch_FaultReportTypeDef *report)
{
    return platform_touch_fault_take_report(&platform_touch_fault, report);
}
