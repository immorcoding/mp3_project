/**
  ******************************************************************************
  * @file    ft6x36_i2c_stm32_hal_adapter.c
  * @brief   STM32 HAL I2C 与 GPIO 到 FT6X36 PortOps 的 Adapter 实现。
  *
  * @details
  *          本 Module 将 HAL I2C 从机探测、8-bit 寄存器读和触摸复位 GPIO
  *          转换为 FT6X36 Device 所拥有的 PortOps。它不选择 I2C2、
  *          TP_RST 引脚或设备地址；这些板级对象由 Platform Touch 注入。
  ******************************************************************************
  */

#include "Adapters/stm32_hal/ft6x36_i2c/ft6x36_i2c_stm32_hal_adapter.h"
#include "Adapters/stm32_hal/ft6x36_i2c/ft6x36_i2c_stm32_hal_adapter_config.h"

#include <stdbool.h>
#include <limits.h>
#include <stddef.h>

/**
  * @brief  将 STM32 HAL 返回状态转换为 FT6X36 的归一化端口状态。
  * @param  hal_status HAL I2C 调用的返回值。
  * @retval 对应的 FT6X36 端口状态。
  */
static FT6X36_PortStatusTypeDef ft6x36_i2c_stm32_hal_map_status(
    HAL_StatusTypeDef hal_status)
{
    switch (hal_status)
    {
        case HAL_OK:
            return FT6X36_PORT_OK;

        case HAL_BUSY:
            return FT6X36_PORT_BUSY;

        case HAL_TIMEOUT:
            return FT6X36_PORT_TIMEOUT;

        default:
            return FT6X36_PORT_ERROR;
    }
}

/**
  * @brief  驱动或释放 FT6X36 的硬件复位 GPIO。
  * @param  adapter 指向 Platform 长期持有的 Adapter Context。
  * @param  asserted true 表示使复位信号有效，false 表示释放复位。
  * @note   Adapter 只按 Context 中的有效电平翻译逻辑复位状态，不假设本板复位
  *         引脚一定低有效。
  */
static bool ft6x36_i2c_stm32_hal_write_reset(
    FT6X36_I2C_STM32HALAdapterTypeDef *adapter,
    bool asserted)
{
    GPIO_PinState pin_state;

    if ((adapter == NULL) || (adapter->ResetPort == NULL))
    {
        return false;
    }

    pin_state = asserted ? adapter->ResetAssertState :
                ((adapter->ResetAssertState == GPIO_PIN_RESET) ?
                 GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(adapter->ResetPort, adapter->ResetPin, pin_state);
    return true;
}

/**
  * @brief  在 FreeRTOS 调度器启动前复位并稳定当前触摸控制器。
  * @param  context 指向 Platform 长期持有的 Adapter Context。
  * @retval FT6X36_PORT_OK 初始化时序完成。
  * @retval FT6X36_PORT_ERROR Context 或复位 GPIO 无效。
  * @note   该实现只允许由 app_init() 经 Platform_Init() 在调度器启动前调用，
  *         因此 HAL_Delay() 不会在普通 FreeRTOS Task 中忙等待。复位的逻辑
  *         断言/释放与低有效或高有效的物理极性仍由 Adapter Context 转换，
  *         FT6X36 Device 不感知 GPIO 电平。
  */
static FT6X36_PortStatusTypeDef ft6x36_i2c_stm32_hal_initialize(void *context)
{
    FT6X36_I2C_STM32HALAdapterTypeDef *adapter = context;

    if (!ft6x36_i2c_stm32_hal_write_reset(adapter, true))
    {
        return FT6X36_PORT_ERROR;
    }

    HAL_Delay(FT6X36_I2C_STM32HAL_RESET_ASSERT_DELAY_MS);

    if (!ft6x36_i2c_stm32_hal_write_reset(adapter, false))
    {
        return FT6X36_PORT_ERROR;
    }

    HAL_Delay(FT6X36_I2C_STM32HAL_RESET_RELEASE_DELAY_MS);
    return FT6X36_PORT_OK;
}

/**
  * @brief  检查指定 7-bit I2C 地址上的 FT6X36 是否应答。
  * @param  context 指向 Platform 长期持有的 Adapter Context。
  * @param  address_7bit FT6X36 的 7-bit I2C 从机地址。
  * @retval 归一化的 I2C 探测结果。
  * @note   STM32 HAL 采用左移一位后的地址表达；转换只留在 Adapter 内，避免
  *         Component 和 Platform 混用 7-bit、8-bit 地址表示。
  */
static FT6X36_PortStatusTypeDef ft6x36_i2c_stm32_hal_is_ready(
    void *context,
    uint8_t address_7bit)
{
    FT6X36_I2C_STM32HALAdapterTypeDef *adapter = context;

    if ((adapter == NULL) ||
        (adapter->I2CHandle == NULL) ||
        (address_7bit > 0x7Fu) ||
        (adapter->ProbeTrials == 0u))
    {
        return FT6X36_PORT_ERROR;
    }

    return ft6x36_i2c_stm32_hal_map_status(
        HAL_I2C_IsDeviceReady(adapter->I2CHandle,
                              (uint16_t)address_7bit << 1u,
                              adapter->ProbeTrials,
                              adapter->TimeoutMs));
}

/**
  * @brief  从 FT6X36 的 8-bit 寄存器地址连续读取数据。
  * @param  context 指向 Platform 长期持有的 Adapter Context。
  * @param  address_7bit FT6X36 的 7-bit I2C 从机地址。
  * @param  register_address 起始 8-bit 寄存器地址。
  * @param  data 接收数据的有效缓冲区。
  * @param  length 要读取的字节数。
  * @retval 归一化的 HAL I2C 存储器读取结果。
  * @note   HAL 的传输长度为 uint16_t；本 Adapter 在调用前拒绝更大的长度，避免
  *         隐式截断。后续读取触点状态和坐标仍复用这一条连续寄存器读取路径。
  */
static FT6X36_PortStatusTypeDef ft6x36_i2c_stm32_hal_mem_read(
    void *context,
    uint8_t address_7bit,
    uint8_t register_address,
    uint8_t *data,
    uint32_t length)
{
    FT6X36_I2C_STM32HALAdapterTypeDef *adapter = context;

    if ((adapter == NULL) ||
        (adapter->I2CHandle == NULL) ||
        (address_7bit > 0x7Fu) ||
        (data == NULL) ||
        (length == 0u) ||
        (length > UINT16_MAX))
    {
        return FT6X36_PORT_ERROR;
    }

    return ft6x36_i2c_stm32_hal_map_status(
        HAL_I2C_Mem_Read(adapter->I2CHandle,
                         (uint16_t)address_7bit << 1u,
                         register_address,
                         I2C_MEMADD_SIZE_8BIT,
                         data,
                         (uint16_t)length,
                         adapter->TimeoutMs));
}

/** @brief FT6X36 Device 使用的 STM32 HAL I2C PortOps 表。 */
static const FT6X36_PortOpsTypeDef ft6x36_i2c_stm32_hal_ops = {
    .Initialize = ft6x36_i2c_stm32_hal_initialize,
    .IsReady = ft6x36_i2c_stm32_hal_is_ready,
    .MemRead = ft6x36_i2c_stm32_hal_mem_read
};

/**
  * @brief  把 STM32 HAL I2C/GPIO Context 绑定到 FT6X36 Device。
  * @param  hft6x36 待绑定的 FT6X36 Handle。
  * @param  adapter 由 Platform 长期持有的 HAL I2C/GPIO Adapter Context。
  * @retval FT6X36_OK 绑定成功。
  * @retval FT6X36_ERROR 参数或必需 HAL/GPIO 对象无效。
  * @note   绑定不执行硬件访问。Platform 在 Context 中提供本板 I2C Handle、复位
  *         GPIO、有效极性和超时；FT6X36_Init() 才会实际执行复位和探测。
  */
FT6X36_StatusTypeDef FT6X36_I2C_STM32HALAdapter_Bind(
    FT6X36_HandleTypeDef *hft6x36,
    FT6X36_I2C_STM32HALAdapterTypeDef *adapter)
{
    if ((hft6x36 == NULL) ||
        (adapter == NULL) ||
        (adapter->I2CHandle == NULL) ||
        (adapter->ResetPort == NULL) ||
        (adapter->ProbeTrials == 0u))
    {
        return FT6X36_ERROR;
    }

    hft6x36->PortOps = &ft6x36_i2c_stm32_hal_ops;
    hft6x36->PortContext = adapter;
    hft6x36->State = FT6X36_STATE_RESET;
    hft6x36->ErrorCode = FT6X36_ERROR_NONE;
    hft6x36->LastPortStatus = FT6X36_PORT_OK;
    hft6x36->LastFailedRegister = 0u;

    return FT6X36_OK;
}

/**
  * @brief  读取最近一次 HAL I2C 传输留下的错误码。
  * @param[in] adapter 已绑定的 Adapter Context。
  * @retval HAL_I2C_ERROR_* 位组合；Context 无效时为 HAL_I2C_ERROR_NONE。
  * @note   必须在失败后、下一次传输或 ResetBus() 之前读取：两者都会清除错误码。
  */
uint32_t FT6X36_I2C_STM32HALAdapter_GetBusError(
    const FT6X36_I2C_STM32HALAdapterTypeDef *adapter)
{
    if ((adapter == NULL) || (adapter->I2CHandle == NULL))
    {
        return HAL_I2C_ERROR_NONE;
    }

    return HAL_I2C_GetError(adapter->I2CHandle);
}

/**
  * @brief  重置已绑定的 I2C 外设：HAL_I2C_DeInit() 后按原配置重新初始化。
  * @param[in,out] adapter 已绑定的 Adapter Context；其 I2C Handle 被重新初始化。
  * @retval FT6X36_OK 外设已按原时序与滤波配置重新就绪。
  * @retval FT6X36_ERROR Context 无效或 HAL 重新初始化失败；之后的读取会继续失败，
  *         由调用者按连续失败计数处理。
  * @note   HWD-7：读点失败后由 Platform Touch 在 GUI Task 中调用，不复位触摸芯片、
  *         不延时，耗时为微秒到毫秒级。Init 字段保留在 Handle 中；HAL_I2C_Init()
  *         会改写 CR1，所以先读出模拟/数字滤波配置，重新初始化后再写回。
  *         DeInit 经 MSP 关闭外设时钟并释放引脚，Init 经 MSP 重新配置，二者不在
  *         中断里调用。
  */
FT6X36_StatusTypeDef FT6X36_I2C_STM32HALAdapter_ResetBus(
    FT6X36_I2C_STM32HALAdapterTypeDef *adapter)
{
    I2C_HandleTypeDef *handle;
    uint32_t control;
    uint32_t analog_filter;
    uint32_t digital_filter;

    if ((adapter == NULL) || (adapter->I2CHandle == NULL) ||
        (adapter->I2CHandle->Instance == NULL))
    {
        return FT6X36_ERROR;
    }

    handle = adapter->I2CHandle;
    control = handle->Instance->CR1;
    analog_filter = ((control & I2C_CR1_ANFOFF) != 0u) ?
                    I2C_ANALOGFILTER_DISABLE : I2C_ANALOGFILTER_ENABLE;
    digital_filter = (control & I2C_CR1_DNF) >> I2C_CR1_DNF_Pos;

    if (HAL_I2C_DeInit(handle) != HAL_OK)
    {
        return FT6X36_ERROR;
    }

    if ((HAL_I2C_Init(handle) != HAL_OK) ||
        (HAL_I2CEx_ConfigAnalogFilter(handle, analog_filter) != HAL_OK) ||
        (HAL_I2CEx_ConfigDigitalFilter(handle, digital_filter) != HAL_OK))
    {
        return FT6X36_ERROR;
    }

    return FT6X36_OK;
}
