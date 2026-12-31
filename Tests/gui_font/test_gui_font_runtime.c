/**
 * @file test_gui_font_runtime.c
 * @brief 以假映射窗口、链接区和 Cache 接口验证真实资源启动与字体生命周期。
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "Adapters/cortex/cache/cortex_m7_dcache_adapter.h"
#include "Adapters/cortex/cycle_counter/cortex_m7_cycle_counter_adapter.h"
#include "Components/log/log.h"
#include "Platform/flash/platform_flash.h"
#include "Service/resource/resource_service.h"
#include "Service/gui/font/gui_service_font.h"
#include "Service/log/log_service.h"

/* 用主机链接符号模拟 NOLOAD 区，不接触板上物理地址。 */
#define TEST_REGION(name, bytes) \
    ".balign 32\n.globl __" #name "_start__\n__" #name "_start__:\n.space " #bytes \
    "\n.globl __" #name "_end__\n__" #name "_end__:\n"
__asm__(".bss\n"
        TEST_REGION(external_resource_uni2oem, 0x15484)
        TEST_REGION(external_resource_oem2uni, 0x15484)
        TEST_REGION(external_resource_wallpaper, 0x38400)
        TEST_REGION(external_resource_vinyl, 0xF300)
        TEST_REGION(external_resource_font, 0xA4800)
        TEST_REGION(external_resource_reader_14, 0xC8000)
        TEST_REGION(external_resource_reader_16, 0xF8000)
        TEST_REGION(external_resource_reader_18, 0x130000)
        TEST_REGION(external_resource_reader_20, 0x170000)
        TEST_REGION(gui_font_decode, 0xB8000)
        TEST_REGION(gui_reader_decode, 0x180000)
        ".text\n");

static uint8_t flash[PLATFORM_FLASH_RESOURCE_OFFSET + PLATFORM_FLASH_RESOURCE_SIZE_BYTES];
static uint8_t *const pack = flash + PLATFORM_FLASH_RESOURCE_OFFSET;
static unsigned messages;
static unsigned warnings;
static unsigned cleaned;

/**
 * @brief 将假 Flash 交给生产资源加载服务。
 * @param[out] mapped_base 窗口起点。
 * @param[out] mapped_size 覆盖完整资源分区的窗口字节数。
 * @return 映射成功。
 */
Platform_StatusTypeDef Platform_Flash_EnableMemoryMappedMode(const uint8_t **mapped_base,
                                                            uint32_t *mapped_size)
{
    *mapped_base = flash;
    *mapped_size = sizeof(flash);
    return PLATFORM_OK;
}

/**
 * @brief 只核对 Cache 交接的对齐和次数。
 * @param[in] buffer 复制后的目标地址。
 * @param[in] byte_count 复制长度。
 * @return Clean 成功。
 */
bool CortexM7DCache_Clean_Rounded(const void *buffer, uint32_t byte_count)
{
    assert(((uintptr_t)buffer % 32U) == 0U && byte_count > 0U);
    cleaned++;
    return true;
}

/**
 * @brief 主机不测启动耗时。
 * @return 零周期。
 */
uint32_t CortexM7CycleCounter_Read(void)
{
    return 0U;
}

/**
 * @brief 模拟计数器未启动。
 * @return 零频率。
 */
uint32_t CortexM7CycleCounter_GetFrequencyHz(void)
{
    return 0U;
}

/**
 * @brief 累计启动警告，区分可选故障和致命失败。
 * @param[in] level 日志级别。
 * @param[in] tag 模块名称。
 * @param[in] format 日志格式。
 * @return 接收成功。
 */
LOG_StatusTypeDef LOG_Printf(LOG_LevelTypeDef level, const char *tag, const char *format, ...)
{
    (void)tag;
    (void)format;
    messages++;
    warnings += (level == LOG_LEVEL_WARN);
    return LOG_OK;
}

/**
 * @brief 将打包器生成的完整镜像装入可覆写的假 NOR。
 * @param[in] path 镜像路径。
 */
static void load(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file != NULL);
    memset(flash, 0xff, sizeof(flash));
    assert(fread(pack, 1U, PLATFORM_FLASH_RESOURCE_SIZE_BYTES, file) > 0U);
    assert(feof(file));
    assert(fclose(file) == 0);
    messages = 0U;
    warnings = 0U;
    cleaned = 0U;
}

/**
 * @brief 断言资源是否发布以及不可用时的空结果。
 * @param[in] px 标称字号。
 * @param[in] length 预期长度，零为不可用。
 */
static void check_font(uint8_t px, uint32_t length)
{
    Service_ResourceFontTypeDef font;
    assert((px == 12U ? Service_Resource_GetFont(&font) :
            Service_Resource_GetReaderFont(px, &font)) == SERVICE_OK);
    assert(font.IsAvailable == (length > 0U));
    assert(font.Length == length);
    assert((font.Data != NULL) == font.IsAvailable);
    if (font.IsAvailable)
    {
        assert(font.Data[14] == px && font.Data[0x25] == 4U);
        assert(((uintptr_t)font.Data % 32U) == 0U);
    }
}

/**
 * @brief 输出生产解码日志供人工核对实际字节数。
 * @param[in] level 日志等级。
 * @param[in] tag 模块名。
 * @param[in] text 日志内容。
 * @return 接收成功。
 */
Service_StatusTypeDef Service_Log_Post(Service_Log_LevelTypeDef level, const char *tag, const char *text)
{
    (void)level;
    (void)tag;
    puts(text);
    return SERVICE_OK;
}

/**
 * @brief 模拟正文换绑，每次替换旧正文前都必须先换到安全字体。
 * @param[in] font 待绑定字体。
 * @param[in,out] context 正文当前持有的字体引用。
 */
static void bind_font(const lv_font_t *font, void *context)
{
    const lv_font_t **label = context;
    assert(font != NULL);
    assert((*label == NULL) || (*label == service_gui_font_track_text()) ||
           (font == service_gui_font_track_text()));
    *label = font;
}

/**
 * @brief 核实四档中文、英文、缺字占位和曲名字体独立性。
 */
static void check_switches(void)
{
    const uint8_t sizes[] = {16, 18, 20, 14, 16};
    const uint8_t heights[] = {21, 23, 26, 19, 21};
    const lv_font_t *label = NULL;
    service_gui_font_init();
    const lv_font_t *title = service_gui_font_track_text();
    assert(title != &lv_font_montserrat_12);
    assert(service_gui_font_reader() == NULL);
    for (unsigned i = 0U; i < sizeof(sizes); ++i)
    {
        lv_font_glyph_dsc_t glyph;
        assert(service_gui_font_reader_select(sizes[i], bind_font, &label) == sizes[i]);
        assert(label == service_gui_font_reader() && label->line_height == heights[i]);
        assert(lv_font_get_glyph_width(label, 0x9f99U, 0U) == sizes[i]);
        assert(lv_font_get_glyph_bitmap(label, 0x9f99U) != NULL);
        assert(lv_font_get_glyph_width(label, 'A', 'V') > 0U);
        assert(!lv_font_get_glyph_dsc(label, &glyph, 0x9555U, 0U) && glyph.is_placeholder);
        assert(service_gui_font_track_text() == title);
        assert(lv_font_get_glyph_width(title, 0x9f99U, 0U) == 12U);
    }
}

/**
 * @brief v6 复制后撤销窗口；旧包、单项损坏可用；必需项和公共头损坏阻止启动。
 * @param[in] argc 参数数量。
 * @param[in] argv 测试程序路径、新旧包路径与结构故障包路径。
 * @return 所有断言通过返回零。
 */
int main(int argc, char **argv)
{
    Service_ResourceDiagnosticsTypeDef diag;
    const lv_font_t *label = NULL;
    assert(argc == 4);
    load(argv[1]);
    assert(Service_Resource_Init() == SERVICE_OK);
    memset(flash, 0U, sizeof(flash));
    assert(Service_Resource_IsReady() && cleaned == 9U && warnings == 0U);
    /* 假计数器停用时，包身份、四项必需资源和字体汇总共六行，保持 v5 的启动行数。 */
    assert(messages == 6U);
    check_font(12U, 623520U);
    check_font(14U, 790420U);
    check_font(16U, 975536U);
    check_font(18U, 1206840U);
    check_font(20U, 1450880U);

    check_switches();

    load(argv[3]);
    assert(Service_Resource_Init() == SERVICE_OK && warnings == 1U && cleaned == 8U);
    check_font(20U, 0U);
    check_font(18U, 1206840U);
    service_gui_font_init();
    assert(service_gui_font_reader_select(16U, bind_font, &label) == 16U);
    assert(service_gui_font_reader_select(18U, bind_font, &label) == 16U);
    assert(lv_font_get_glyph_width(label, 0x9f99U, 0U) == 16U);
    assert(service_gui_font_reader_select(20U, bind_font, &label) == 16U);

    load(argv[2]);
    assert(Service_Resource_Init() == SERVICE_OK && warnings == 4U && cleaned == 5U);
    check_font(12U, 623520U);
    check_font(16U, 0U);
    service_gui_font_init();
    label = NULL;
    assert(service_gui_font_reader_select(16U, bind_font, &label) == 0U);
    assert(service_gui_font_reader() == NULL && label == service_gui_font_track_text());

    load(argv[1]);
    pack[0x77000 + 100] ^= 1U;
    assert(Service_Resource_Init() == SERVICE_OK && warnings == 1U);
    service_gui_font_init();
    assert(service_gui_font_track_text() == &lv_font_montserrat_12);
    assert(service_gui_font_reader_select(16U, NULL, NULL) == 16U);

    load(argv[1]);
    pack[0x1D1000 + 100] ^= 1U;
    assert(Service_Resource_Init() == SERVICE_OK && warnings == 1U && cleaned == 8U);
    assert(Service_Resource_GetDiagnostics(&diag) == SERVICE_OK);
    assert(diag.IsReady && diag.FailedStage == SERVICE_RESOURCE_STAGE_NONE && diag.FailedResourceID == 0U);
    check_font(16U, 0U);
    check_font(20U, 1450880U);
    service_gui_font_init();
    assert(service_gui_font_reader_select(16U, NULL, NULL) == 14U);

    load(argv[1]);
    pack[0x2000] ^= 1U;
    assert(Service_Resource_Init() == SERVICE_ERROR && !Service_Resource_IsReady());
    assert(Service_Resource_GetDiagnostics(&diag) == SERVICE_OK);
    assert(diag.FailedStage == SERVICE_RESOURCE_STAGE_VERIFY_DATA && diag.FailedResourceID == 1U);
    check_font(20U, 0U);

    load(argv[1]);
    pack[0] = 0U;
    assert(Service_Resource_Init() == SERVICE_ERROR && !Service_Resource_IsReady());
    assert(Service_Resource_GetDiagnostics(&diag) == SERVICE_OK);
    assert(diag.FailedStage == SERVICE_RESOURCE_STAGE_OPEN_PACKAGE && diag.FailedResourceID == 0U);
    return 0;
}
