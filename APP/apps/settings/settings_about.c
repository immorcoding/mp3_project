/**
  ******************************************************************************
  * @file    settings_about.c
  * @brief   Settings About 界面数据格子定义与 5 行只读状态纯整数格式化实现。
  *
  * @details
  *          所有格式化文本严格使用 Montserrat 内建支持的 ASCII 字符，不引入
  *          Unicode 中点（U+00B7）等缺字字符，并采用纯整数运算避免固件引入
  *          浮点 printf 或 64 位 %llu 格式化代码。固件版本与启动日志同源
  *          （generated/fw_version.h），主机测试与 GUI 模拟器经覆盖宏固定文本。
  ******************************************************************************
  */

#include "APP/apps/settings/settings_about.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "APP/apps/settings/settings_config.h"
#include "APP/tasks/foreground/foreground_task.h"

#if defined(SETTINGS_ABOUT_FW_VERSION_OVERRIDE) && defined(SETTINGS_ABOUT_FW_BUILD_TYPE_OVERRIDE)
#define SETTINGS_ABOUT_FW_VERSION    SETTINGS_ABOUT_FW_VERSION_OVERRIDE
#define SETTINGS_ABOUT_FW_BUILD_TYPE SETTINGS_ABOUT_FW_BUILD_TYPE_OVERRIDE
#else
#include "generated/fw_version.h"
#define SETTINGS_ABOUT_FW_VERSION    FW_VERSION_STRING
#define SETTINGS_ABOUT_FW_BUILD_TYPE FW_BUILD_TYPE_STRING
#endif

#define SETTINGS_ABOUT_BYTES_PER_KIB  (1024ULL)
#define SETTINGS_ABOUT_BYTES_PER_MIB  (1024ULL * 1024ULL)
#define SETTINGS_ABOUT_BYTES_PER_GIB  (1024ULL * 1024ULL * 1024ULL)

_Static_assert(sizeof(Settings_AboutRequestTypeDef) <= 256U,
               "about request cell must stay small within ui_cell budget");
_Static_assert(sizeof(Settings_AboutResultTypeDef) <= 256U,
               "about result cell must stay small within ui_cell budget");

/** @brief 需求格与结果格的 AXI NOLOAD 存储；须在 boot_init 完整清零（HWD-2）。 */
static Settings_AboutRequestTypeDef settings_about_request_storage
    __attribute__((section(SETTINGS_AXI_SECTION), aligned(4)));
static Settings_AboutResultTypeDef settings_about_result_storage
    __attribute__((section(SETTINGS_AXI_SECTION), aligned(4)));

UiCellTypeDef settings_cell_about_request;
UiCellTypeDef settings_cell_about_result;

/**
 * @brief 在创建任务前整块清零 About 两个界面数据格子的 NOLOAD 存储并初始化。
 * @note  由 Boot 任务的 settings_boot_init() 调用一次；需求格叫醒前台任务，结果格不叫醒 GUI。
 */
void settings_about_cells_boot_init(void)
{
    (void)memset(&settings_about_request_storage, 0, sizeof(settings_about_request_storage));
    (void)memset(&settings_about_result_storage, 0, sizeof(settings_about_result_storage));

    ui_cell_init(&settings_cell_about_request,
                 &settings_about_request_storage,
                 sizeof(settings_about_request_storage),
                 foreground_task_wake);
    ui_cell_init(&settings_cell_about_result,
                 &settings_about_result_storage,
                 sizeof(settings_about_result_storage),
                 NULL);
}

/**
 * @brief 格式化 Firmware 右值文本（提交号与构建类型）。
 * @param[out] out 输出字符串缓冲；NULL 或 size 为 0 时不操作。
 * @param[in] size 输出缓冲字节数。
 * @param[in] version 固件版本/提交号字符串；NULL 或空串回退为 "unknown"。
 * @param[in] build_type 构建类型字符串（如 Debug / Release）；NULL 或空串时省略。
 */
void settings_about_format_firmware(char *out, size_t size, const char *version, const char *build_type)
{
    const char *ver = ((version == NULL) || (version[0] == '\0')) ? "unknown" : version;

    if ((out == NULL) || (size == 0U))
    {
        return;
    }

    if ((build_type == NULL) || (build_type[0] == '\0'))
    {
        (void)snprintf(out, size, "%s", ver);
    }
    else
    {
        (void)snprintf(out, size, "%s %s", ver, build_type);
    }
}

/**
 * @brief 格式化 SD Card 右值文本（No Card、Ready 或 Ready / <容量>）。
 * @param[out] out 输出字符串缓冲；NULL 或 size 为 0 时不操作。
 * @param[in] size 输出缓冲字节数。
 * @param[in] mounted SD 音乐卷是否已挂载。
 * @param[in] capacity_bytes SD 卡总容量字节数；为 0 表示未知，仅显示 Ready。
 * @note  按 1024 进制纯整数四舍五入，不依赖浮点 printf 或 %llu。
 */
void settings_about_format_sd(char *out, size_t size, bool mounted, uint64_t capacity_bytes)
{
    if ((out == NULL) || (size == 0U))
    {
        return;
    }

    if (!mounted)
    {
        (void)snprintf(out, size, "No Card");
        return;
    }

    if (capacity_bytes == 0ULL)
    {
        (void)snprintf(out, size, "Ready");
        return;
    }

    if (capacity_bytes >= SETTINGS_ABOUT_BYTES_PER_GIB)
    {
        const uint64_t kib = capacity_bytes / SETTINGS_ABOUT_BYTES_PER_KIB;
        const uint64_t tenths = (kib * 10ULL + (SETTINGS_ABOUT_BYTES_PER_MIB / 2ULL)) / SETTINGS_ABOUT_BYTES_PER_MIB;

        (void)snprintf(out,
                       size,
                       "Ready / %lu.%lu GB",
                       (unsigned long)(tenths / 10ULL),
                       (unsigned long)(tenths % 10ULL));
        return;
    }

    if (capacity_bytes >= SETTINGS_ABOUT_BYTES_PER_MIB)
    {
        const uint64_t tenths =
            (capacity_bytes * 10ULL + (SETTINGS_ABOUT_BYTES_PER_MIB / 2ULL)) / SETTINGS_ABOUT_BYTES_PER_MIB;

        if (tenths >= 10240ULL)
        {
            (void)snprintf(out, size, "Ready / 1.0 GB");
        }
        else
        {
            (void)snprintf(out,
                           size,
                           "Ready / %lu.%lu MB",
                           (unsigned long)(tenths / 10ULL),
                           (unsigned long)(tenths % 10ULL));
        }
        return;
    }

    {
        uint64_t kb = (capacity_bytes + (SETTINGS_ABOUT_BYTES_PER_KIB / 2ULL)) / SETTINGS_ABOUT_BYTES_PER_KIB;

        if (kb == 0ULL)
        {
            kb = 1ULL;
        }

        if (kb >= 1024ULL)
        {
            (void)snprintf(out, size, "Ready / 1.0 MB");
        }
        else
        {
            (void)snprintf(out, size, "Ready / %lu KB", (unsigned long)kb);
        }
    }
}

/**
 * @brief 格式化 Internal Flash 右值文本与强调色标记。
 * @param[out] out 输出字符串缓冲；NULL 或 size 为 0 时不操作。
 * @param[in] size 输出缓冲字节数。
 * @param[in] mounted Flash 机内卷是否已挂载。
 * @param[out] accent 非 NULL 时写入是否应使用 Accent 强调色（未挂载为 true）。
 */
void settings_about_format_flash(char *out, size_t size, bool mounted, bool *accent)
{
    if (accent != NULL)
    {
        *accent = !mounted;
    }

    if ((out == NULL) || (size == 0U))
    {
        return;
    }

    (void)snprintf(out, size, "%s", mounted ? "Ready" : "Unavailable");
}

/**
 * @brief 格式化 MCU Temp 右值文本（纯整数四舍五入至一位小数，如 41.8 C）。
 * @param[out] out 输出字符串缓冲；NULL 或 size 为 0 时不操作。
 * @param[in] size 输出缓冲字节数。
 * @param[in] valid 温度读数是否有效；为假时输出 "--"。
 * @param[in] temp_mC MCU 结温，单位为毫摄氏度。
 */
void settings_about_format_temp(char *out, size_t size, bool valid, int32_t temp_mC)
{
    bool negative;
    uint32_t abs_mC;
    uint32_t tenths;
    const char *sign;

    if ((out == NULL) || (size == 0U))
    {
        return;
    }

    if (!valid)
    {
        (void)snprintf(out, size, "--");
        return;
    }

    negative = (temp_mC < 0);
    abs_mC = negative ? ((uint32_t)(-(temp_mC + 1)) + 1U) : (uint32_t)temp_mC;
    tenths = (abs_mC + 50U) / 100U;
    sign = (negative && (tenths != 0U)) ? "-" : "";

    (void)snprintf(out,
                   size,
                   "%s%lu.%lu C",
                   sign,
                   (unsigned long)(tenths / 10U),
                   (unsigned long)(tenths % 10U));
}

/**
 * @brief 格式化 Touch / Font 右值文本。
 * @param[out] out 输出字符串缓冲；NULL 或 size 为 0 时不操作。
 * @param[in] size 输出缓冲字节数。
 * @param[in] touch_available 触摸链路当前是否可用。
 * @param[in] cjk_font_ready 12 px 中文字库是否就绪（否表示回退内建西文）。
 */
void settings_about_format_touch_font(char *out, size_t size, bool touch_available, bool cjk_font_ready)
{
    if ((out == NULL) || (size == 0U))
    {
        return;
    }

    (void)snprintf(out,
                   size,
                   "%s / %s",
                   touch_available ? "OK" : "Disabled",
                   cjk_font_ready ? "CJK 12px" : "Built-in");
}

/**
 * @brief 按前台结果快照与 GUI 侧只读状态组装完整的 About 5 行纯显示结构。
 * @param[out] out 输出纯显示参数；为 NULL 时忽略。
 * @param[in] result 前台任务发布的 About 结果副本；NULL 或 valid 为假时卷状态按未就绪、温度按 "--" 处理。
 * @param[in] touch_available 触摸可用性。
 * @param[in] cjk_font_ready 12 px 曲名字库是否就绪。
 */
void settings_about_build_view(
    Service_GUI_SettingsAboutTypeDef *out,
    const Settings_AboutResultTypeDef *result,
    bool touch_available,
    bool cjk_font_ready)
{
    const bool valid = (result != NULL) && result->valid;
    const bool sd_mounted = valid && result->sd_mounted;
    const uint64_t sd_capacity = valid ? result->sd_capacity_bytes : 0ULL;
    const bool flash_mounted = valid && result->flash_mounted;
    const bool temp_valid = valid && result->temp_valid;
    const int32_t temp_mC = valid ? result->temp_mC : 0;

    if (out == NULL)
    {
        return;
    }

    (void)memset(out, 0, sizeof(*out));
    settings_about_format_firmware(out->firmware,
                                   sizeof(out->firmware),
                                   SETTINGS_ABOUT_FW_VERSION,
                                   SETTINGS_ABOUT_FW_BUILD_TYPE);
    settings_about_format_sd(out->sd_card, sizeof(out->sd_card), sd_mounted, sd_capacity);
    settings_about_format_flash(out->internal_flash,
                                sizeof(out->internal_flash),
                                flash_mounted,
                                &out->internal_flash_accent);
    settings_about_format_temp(out->mcu_temp, sizeof(out->mcu_temp), temp_valid, temp_mC);
    settings_about_format_touch_font(out->touch_font,
                                     sizeof(out->touch_font),
                                     touch_available,
                                     cjk_font_ready);
}
