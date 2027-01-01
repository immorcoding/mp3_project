/**
  ******************************************************************************
  * @file    settings_store.c
  * @brief   系统设置只读快照存储与纯数值归约实现。
  *
  * @details
  *          快照本体放 `.app_axi_ram`（NOLOAD，不自动清零，`settings_store_boot_init()`
  *          在创建任务前整块清零并写入出厂默认值）。跨任务读快照经本文件私有静态
  *          互斥量保护，持锁区间只做 `memcpy`，不暴露锁句柄或内部指针（ADR-0027）。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_store.h"
#include "APP/apps/settings/settings_config.h"

#include <stddef.h>
#include <string.h>

#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/semphr.h"
#include "Service/gui/gui_service.h"

/* 显式校验枚举映射关系，防止后续误把 Settings 外观枚举直接强转为 Service GUI 主题号。 */
_Static_assert((unsigned)SETTINGS_APPEARANCE_SOLID == 0U,
               "SETTINGS_APPEARANCE_SOLID must stay 0");
_Static_assert((unsigned)SETTINGS_APPEARANCE_DEFAULT == 1U,
               "SETTINGS_APPEARANCE_DEFAULT must stay 1");
_Static_assert((unsigned)SERVICE_GUI_THEME_DEFAULT == 0U,
               "SERVICE_GUI_THEME_DEFAULT must stay 0");
_Static_assert((unsigned)SERVICE_GUI_THEME_SOLID == 1U,
               "SERVICE_GUI_THEME_SOLID must stay 1");

/* 编译期锁定 APP 设置枚举计数与 Service/gui Settings 视图配置完全一致，杜绝跨层下标漂移。 */
_Static_assert(SETTINGS_CUSTOM_KEY_COUNT == SERVICE_GUI_SETTINGS_CUSTOM_KEYS,
               "SETTINGS_CUSTOM_KEY_COUNT must match SERVICE_GUI_SETTINGS_CUSTOM_KEYS");
_Static_assert(SETTINGS_AUTOLOCK_COUNT == SERVICE_GUI_SETTINGS_AUTOLOCK_OPTIONS,
               "SETTINGS_AUTOLOCK_COUNT must match SERVICE_GUI_SETTINGS_AUTOLOCK_OPTIONS");
_Static_assert(SETTINGS_KEY_ACTION_COUNT == SERVICE_GUI_SETTINGS_KEY_ACTION_COUNT,
               "SETTINGS_KEY_ACTION_COUNT must match SERVICE_GUI_SETTINGS_KEY_ACTION_COUNT");
_Static_assert(SETTINGS_VOLUME_SEGMENTS == SERVICE_GUI_SETTINGS_VOLUME_SEGMENTS,
               "SETTINGS_VOLUME_SEGMENTS must match SERVICE_GUI_SETTINGS_VOLUME_SEGMENTS");

/** @brief 唯一生效的系统设置快照本体；NOLOAD，须由 boot_init 完整写入（HWD-2）。 */
static Settings_SnapshotTypeDef settings_snapshot_storage
    __attribute__((section(SETTINGS_AXI_SECTION), aligned(4)));

/** @brief 快照存储是否已完成 boot_init（位于 .bss，上电为 false）。 */
static bool settings_store_ready;

/** @brief 快照私有短锁（静态互斥量，不占堆）。 */
static StaticSemaphore_t settings_store_lock_buffer;
static SemaphoreHandle_t settings_store_lock;

/**
 * @brief 填写出厂与冷启动默认系统设置。
 * @param[out] snapshot 输出默认快照；为 NULL 时忽略。
 */
void settings_store_defaults(Settings_SnapshotTypeDef *snapshot)
{
    if (snapshot == NULL)
    {
        return;
    }

    (void)memset(snapshot, 0, sizeof(*snapshot));
    snapshot->Appearance = SETTINGS_APPEARANCE_SOLID;
    snapshot->VolumePercent = SETTINGS_VOLUME_DEFAULT;
    snapshot->AutoLock = SETTINGS_AUTOLOCK_OFF;
    snapshot->KeyBindings[0] = SETTINGS_KEY_ACTION_LOCK_SCREEN;
    snapshot->KeyBindings[1] = SETTINGS_KEY_ACTION_PLAY_PAUSE;
    snapshot->KeyBindings[2] = SETTINGS_KEY_ACTION_NEXT_TRACK;
}

/**
 * @brief 校验系统设置快照内各枚举与数值是否全部落在合法范围内。
 * @param[in] snapshot 待校验快照。
 * @retval true 全部字段合法。
 * @retval false 指针为空或存在越界枚举/音量。
 */
bool settings_snapshot_is_valid(const Settings_SnapshotTypeDef *snapshot)
{
    uint32_t i;

    if (snapshot == NULL)
    {
        return false;
    }

    if (((uint32_t)snapshot->Appearance >= SETTINGS_APPEARANCE_COUNT) ||
        (snapshot->VolumePercent > SETTINGS_VOLUME_MAX) ||
        ((uint32_t)snapshot->AutoLock >= SETTINGS_AUTOLOCK_COUNT))
    {
        return false;
    }

    for (i = 0U; i < SETTINGS_CUSTOM_KEY_COUNT; i++)
    {
        if ((uint32_t)snapshot->KeyBindings[i] >= SETTINGS_KEY_ACTION_COUNT)
        {
            return false;
        }
    }

    return true;
}

/**
 * @brief 在创建任务前清零 NOLOAD 快照存储、写入出厂默认并创建静态短锁。
 * @note  由 Boot 任务的 settings_boot_init() 调用一次；不阻塞、不碰文件。
 */
void settings_store_boot_init(void)
{
    settings_store_defaults(&settings_snapshot_storage);
    settings_store_lock = xSemaphoreCreateMutexStatic(&settings_store_lock_buffer);
    configASSERT(settings_store_lock != NULL);
    settings_store_ready = true;
}

/**
 * @brief 把已校验的新系统设置发布到只读快照存储。
 * @param[in] snapshot 待发布的系统设置；非法或未初始化时忽略。
 * @note  持锁区间只做 memcpy，不调文件或日志接口。
 */
void settings_store_publish(const Settings_SnapshotTypeDef *snapshot)
{
    if (!settings_store_ready || !settings_snapshot_is_valid(snapshot))
    {
        return;
    }

    if (xSemaphoreTake(settings_store_lock, portMAX_DELAY) == pdTRUE)
    {
        (void)memcpy(&settings_snapshot_storage, snapshot, sizeof(settings_snapshot_storage));
        (void)xSemaphoreGive(settings_store_lock);
    }
}

/**
 * @brief 按值读取当前已生效的系统设置只读快照。
 * @param[out] snapshot 接收快照副本的结构体指针；为 NULL 时不操作。
 * @note  任意任务可调用；未完成 boot_init 时回退返回出厂默认值；持锁只拷贝内存。
 */
void Settings_SnapshotRead(Settings_SnapshotTypeDef *snapshot)
{
    if (snapshot == NULL)
    {
        return;
    }

    if (!settings_store_ready || (settings_store_lock == NULL))
    {
        settings_store_defaults(snapshot);
        return;
    }

    if (xSemaphoreTake(settings_store_lock, portMAX_DELAY) == pdTRUE)
    {
        (void)memcpy(snapshot, &settings_snapshot_storage, sizeof(*snapshot));
        (void)xSemaphoreGive(settings_store_lock);
    }
    else
    {
        settings_store_defaults(snapshot);
    }
}

/**
 * @brief 按步进增量调整系统音量并夹紧在 [SETTINGS_VOLUME_MIN, SETTINGS_VOLUME_MAX]。
 * @param[in] current 当前音量百分比。
 * @param[in] delta 步进增量（可正可负）。
 * @return 夹紧后的新音量百分比（0..100）。
 */
uint8_t settings_volume_step_delta(uint8_t current, int8_t delta)
{
    int32_t next = (int32_t)current + (int32_t)delta;

    if (next < (int32_t)SETTINGS_VOLUME_MIN)
    {
        return SETTINGS_VOLUME_MIN;
    }

    if (next > (int32_t)SETTINGS_VOLUME_MAX)
    {
        return SETTINGS_VOLUME_MAX;
    }

    return (uint8_t)next;
}

/**
 * @brief 把 0..9 的分段音量柱下标换算为 10%..100% 直达音量。
 * @param[in] segment_index 分段柱下标（0 对应第 1 格 10%，9 对应第 10 格 100%）。
 * @return 夹紧在 10..100 的目标音量百分比。
 */
uint8_t settings_volume_from_segment(uint8_t segment_index)
{
    uint32_t target;

    if (segment_index >= SETTINGS_VOLUME_SEGMENTS)
    {
        return SETTINGS_VOLUME_MAX;
    }

    target = ((uint32_t)segment_index + 1U) * SETTINGS_VOLUME_SEGMENT_PERCENT;
    if (target > SETTINGS_VOLUME_MAX)
    {
        return SETTINGS_VOLUME_MAX;
    }

    return (uint8_t)target;
}

/**
 * @brief 把 Settings 外观枚举显式映射到 Service_GUI_ThemeApply 主题编号。
 * @param[in] appearance Settings 外观枚举。
 * @return `SERVICE_GUI_THEME_SOLID` 或 `SERVICE_GUI_THEME_DEFAULT`。
 * @note  两者 0/1 数值相反，严禁直接强转。
 */
uint8_t settings_appearance_to_gui_theme(Settings_AppearanceTypeDef appearance)
{
    switch (appearance)
    {
        case SETTINGS_APPEARANCE_DEFAULT:
            return SERVICE_GUI_THEME_DEFAULT;

        case SETTINGS_APPEARANCE_SOLID:
        default:
            return SERVICE_GUI_THEME_SOLID;
    }
}

/**
 * @brief 将自动锁屏档位枚举换算为无操作超时毫秒数。
 * @param[in] autolock 自动锁屏档位枚举。
 * @return 超时毫秒数；`SETTINGS_AUTOLOCK_OFF` 或非法值返回 0（关闭自动锁屏）。
 */
uint32_t settings_autolock_timeout_ms(Settings_AutoLockTypeDef autolock)
{
    switch (autolock)
    {
        case SETTINGS_AUTOLOCK_1_MIN:
            return SETTINGS_AUTOLOCK_1_MIN_MS;

        case SETTINGS_AUTOLOCK_3_MIN:
            return SETTINGS_AUTOLOCK_3_MIN_MS;

        case SETTINGS_AUTOLOCK_5_MIN:
            return SETTINGS_AUTOLOCK_5_MIN_MS;

        case SETTINGS_AUTOLOCK_OFF:
        default:
            return 0U;
    }
}

/**
 * @brief 在 7 种自定义按键动作枚举之间向前或向后循环切换一步。
 * @param[in] current 当前按键动作枚举；非法值按 SETTINGS_KEY_ACTION_LOCK_SCREEN 归一化。
 * @param[in] forward true 向后循环（+1 环绕），false 向前循环（-1 环绕）。
 * @return 切换后的合法动作枚举。
 */
Settings_KeyActionTypeDef settings_key_action_step(
    Settings_KeyActionTypeDef current,
    bool forward)
{
    uint32_t idx = ((uint32_t)current < SETTINGS_KEY_ACTION_COUNT) ? (uint32_t)current : 0U;

    if (forward)
    {
        idx = (idx + 1U) % SETTINGS_KEY_ACTION_COUNT;
    }
    else
    {
        idx = (idx == 0U) ? (SETTINGS_KEY_ACTION_COUNT - 1U) : (idx - 1U);
    }

    return (Settings_KeyActionTypeDef)idx;
}
