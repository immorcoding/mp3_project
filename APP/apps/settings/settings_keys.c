/**
  ******************************************************************************
  * @file    settings_keys.c
  * @brief   自定义物理按键按下事件的静态无锁环形队列实现。
  *
  * @details
  *          队列存储放 `.app_axi_ram`（NOLOAD，由 settings_boot_init() 整块清零，HWD-2）；
  *          生产者（模拟器或后续按键扫描任务/回调）经 Settings_KeyPress() 非阻塞入队，
  *          唯一消费者（GUI Task）在 gui_settings_step() 中经 settings_keys_pop() 顺序
  *          取走并分发动作，确保 LVGL 切屏绝不跨线程调用。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_keys.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "APP/apps/settings/settings_config.h"

_Static_assert((SETTINGS_KEY_QUEUE_CAPACITY >= 2U) &&
                   ((SETTINGS_KEY_QUEUE_CAPACITY & (SETTINGS_KEY_QUEUE_CAPACITY - 1U)) == 0U),
               "SETTINGS_KEY_QUEUE_CAPACITY must be a power of two >= 2");

/** @brief 自定义按键无锁单生产者/单消费者环形队列（位于 .app_axi_ram NOLOAD）。 */
typedef struct
{
    uint32_t write_idx;
    uint32_t read_idx;
    uint8_t slots[SETTINGS_KEY_QUEUE_CAPACITY];
} Settings_KeyQueueTypeDef;

static Settings_KeyQueueTypeDef settings_key_queue
    __attribute__((section(SETTINGS_AXI_SECTION), aligned(4)));

/** @brief 按键队列是否已完成 boot_init（位于 .bss，上电为 false）。 */
static bool settings_key_queue_ready;

/**
 * @brief 在创建任务前清零自定义按键事件队列 NOLOAD 存储并开放入队。
 * @note  由 Boot 任务的 settings_boot_init() 调用一次；不阻塞、不碰文件。
 */
void settings_keys_boot_init(void)
{
    (void)memset(&settings_key_queue, 0, sizeof(settings_key_queue));
    __atomic_store_n(&settings_key_queue_ready, true, __ATOMIC_RELEASE);
}

/**
 * @brief 统一公开入口：投递一次自定义物理按键按下事件。
 * @param[in] key 自定义物理按键编号（SETTINGS_KEY_1..SETTINGS_KEY_3）。
 * @retval SERVICE_OK 已非阻塞入队，将在下一圈 GUI Task 中按当前屏幕阶段与绑定动作分发。
 * @retval SERVICE_INVALID_PARAM key 超出 SETTINGS_CUSTOM_KEY_COUNT 范围。
 * @retval SERVICE_NOT_READY 设置应用尚未完成 boot_init。
 * @retval SERVICE_BUSY 事件队列已满，本次事件丢弃。
 * @note  非阻塞、无锁，可在单生产者任务或回调上下文安全调用；不直接调用 LVGL。
 */
Service_StatusTypeDef Settings_KeyPress(Settings_KeyIdTypeDef key)
{
    uint32_t write_idx;
    uint32_t read_idx;

    if ((uint32_t)key >= SETTINGS_CUSTOM_KEY_COUNT)
    {
        return SERVICE_INVALID_PARAM;
    }

    if (!__atomic_load_n(&settings_key_queue_ready, __ATOMIC_ACQUIRE))
    {
        return SERVICE_NOT_READY;
    }

    write_idx = __atomic_load_n(&settings_key_queue.write_idx, __ATOMIC_RELAXED);
    read_idx = __atomic_load_n(&settings_key_queue.read_idx, __ATOMIC_ACQUIRE);
    if ((uint32_t)(write_idx - read_idx) >= SETTINGS_KEY_QUEUE_CAPACITY)
    {
        return SERVICE_BUSY;
    }

    settings_key_queue.slots[write_idx & (SETTINGS_KEY_QUEUE_CAPACITY - 1U)] = (uint8_t)key;
    __atomic_store_n(&settings_key_queue.write_idx, write_idx + 1U, __ATOMIC_RELEASE);
    return SERVICE_OK;
}

/**
 * @brief 从按键事件队列取走一条最早入队的按键编号（仅 GUI Task 调用）。
 * @param[out] out_key 输出按键编号；为空或队空时不修改。
 * @retval true 成功取走一条事件。
 * @retval false 队列未初始化、参数为空或队空。
 */
bool settings_keys_pop(Settings_KeyIdTypeDef *out_key)
{
    uint32_t read_idx;
    uint32_t write_idx;

    if ((out_key == NULL) || !__atomic_load_n(&settings_key_queue_ready, __ATOMIC_ACQUIRE))
    {
        return false;
    }

    read_idx = __atomic_load_n(&settings_key_queue.read_idx, __ATOMIC_RELAXED);
    write_idx = __atomic_load_n(&settings_key_queue.write_idx, __ATOMIC_ACQUIRE);
    if (read_idx == write_idx)
    {
        return false;
    }

    *out_key = (Settings_KeyIdTypeDef)settings_key_queue.slots[
        read_idx & (SETTINGS_KEY_QUEUE_CAPACITY - 1U)];
    __atomic_store_n(&settings_key_queue.read_idx, read_idx + 1U, __ATOMIC_RELEASE);
    return true;
}
