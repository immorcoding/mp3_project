/**
 ******************************************************************************
 * @file    test_ft6x36_clear_read_error.c
 * @brief   FT6X36 Device 读失败后清除读错误、回到可读的主机行为测试。
 *
 * @details
 *          经公开接口与假 PortOps 观察：读点失败后 Device 拒绝再读；清除读错误后
 *          不重新初始化芯片即可再次读点；初始化失败、未初始化时不能借清除读错误绕过。
 ******************************************************************************
 */

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "Components/ft6x36/ft6x36.h"

typedef struct
{
    FT6X36_PortStatusTypeDef initialize_status;
    FT6X36_PortStatusTypeDef read_status;
    uint32_t initialize_calls;
    uint32_t read_calls;
} fake_port_t;

/**
 * @brief 假初始化：计数并返回预设状态。
 * @param[in,out] context 假端口。
 * @return 预设的初始化状态。
 */
static FT6X36_PortStatusTypeDef fake_initialize(void *context)
{
    fake_port_t *port = context;

    port->initialize_calls++;
    return port->initialize_status;
}

/**
 * @brief 假探测：恒应答。
 * @param[in] context 假端口（不使用）。
 * @param[in] address_7bit 从机地址（不使用）。
 * @return FT6X36_PORT_OK。
 */
static FT6X36_PortStatusTypeDef fake_is_ready(void *context, uint8_t address_7bit)
{
    (void)context;
    (void)address_7bit;
    return FT6X36_PORT_OK;
}

/**
 * @brief 假寄存器读：计数；预设失败时返回失败，否则给一帧 1 个触点，X = 0x123，Y = 0x045。
 * @param[in,out] context 假端口。
 * @param[in] address_7bit 从机地址（不使用）。
 * @param[in] register_address 起始寄存器（不使用）。
 * @param[out] data 接收帧。
 * @param[in] length 要读的字节数。
 * @return 预设的读状态。
 */
static FT6X36_PortStatusTypeDef fake_mem_read(void *context,
                                              uint8_t address_7bit,
                                              uint8_t register_address,
                                              uint8_t *data,
                                              uint32_t length)
{
    static const uint8_t frame[] = {0x01u, 0x01u, 0x23u, 0x00u, 0x45u};
    fake_port_t *port = context;

    (void)address_7bit;
    (void)register_address;
    port->read_calls++;
    if (port->read_status != FT6X36_PORT_OK)
    {
        return port->read_status;
    }
    memcpy(data, frame, (length < sizeof(frame)) ? length : sizeof(frame));
    return FT6X36_PORT_OK;
}

static const FT6X36_PortOpsTypeDef fake_ops = {
    .Initialize = fake_initialize,
    .IsReady = fake_is_ready,
    .MemRead = fake_mem_read
};

/**
 * @brief 把 Device 绑定到清零的假端口。
 * @param[out] device 待绑定的 Device。
 * @param[out] port 假端口。
 */
static void bind(FT6X36_HandleTypeDef *device, fake_port_t *port)
{
    memset(device, 0, sizeof(*device));
    memset(port, 0, sizeof(*port));
    device->PortOps = &fake_ops;
    device->PortContext = port;
    device->Address7Bit = 0x38u;
}

/**
 * @brief 读点失败后再读被拒；清除读错误后不重新初始化即可读到坐标。
 */
static void test_clear_after_read_failure_allows_next_read(void)
{
    FT6X36_HandleTypeDef device;
    fake_port_t port;
    FT6X36_RawPointTypeDef point;

    bind(&device, &port);
    assert(FT6X36_Init(&device) == FT6X36_OK);

    port.read_status = FT6X36_PORT_ERROR;
    assert(FT6X36_ReadRawPoint(&device, &point) == FT6X36_ERROR);
    assert(!point.IsPressed);

    port.read_status = FT6X36_PORT_OK;
    assert(FT6X36_ReadRawPoint(&device, &point) == FT6X36_ERROR);
    assert(port.read_calls == 1u);

    assert(FT6X36_ClearReadError(&device) == FT6X36_OK);
    assert(FT6X36_ReadRawPoint(&device, &point) == FT6X36_OK);
    assert(point.IsPressed);
    assert(point.X == 0x123u);
    assert(point.Y == 0x045u);
    assert(port.initialize_calls == 1u);
}

/**
 * @brief 设备正常时清除读错误不改变什么，仍可读。
 */
static void test_clear_when_ready_is_harmless(void)
{
    FT6X36_HandleTypeDef device;
    fake_port_t port;
    FT6X36_RawPointTypeDef point;

    bind(&device, &port);
    assert(FT6X36_Init(&device) == FT6X36_OK);
    assert(FT6X36_ClearReadError(&device) == FT6X36_OK);
    assert(FT6X36_ReadRawPoint(&device, &point) == FT6X36_OK);
}

/**
 * @brief 初始化失败或从未初始化时清除读错误被拒，读点仍不访问总线。
 */
static void test_clear_cannot_bypass_failed_or_missing_init(void)
{
    FT6X36_HandleTypeDef device;
    fake_port_t port;
    FT6X36_RawPointTypeDef point;

    bind(&device, &port);
    assert(FT6X36_ClearReadError(&device) == FT6X36_ERROR);
    assert(FT6X36_ReadRawPoint(&device, &point) == FT6X36_ERROR);

    bind(&device, &port);
    port.initialize_status = FT6X36_PORT_ERROR;
    assert(FT6X36_Init(&device) == FT6X36_ERROR);
    assert(FT6X36_ClearReadError(&device) == FT6X36_ERROR);
    assert(FT6X36_ReadRawPoint(&device, &point) == FT6X36_ERROR);
    assert(port.read_calls == 0u);

    assert(FT6X36_ClearReadError(NULL) == FT6X36_ERROR);
}

/**
 * @brief 依次运行全部用例。
 * @return 0 表示全部通过；失败时 assert 终止进程。
 */
int main(void)
{
    test_clear_after_read_failure_allows_next_read();
    test_clear_when_ready_is_harmless();
    test_clear_cannot_bypass_failed_or_missing_init();
    printf("ft6x36 clear read error tests passed\n");
    return 0;
}
