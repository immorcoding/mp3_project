/**
  ******************************************************************************
  * @file    gui_service_font.c
  * @brief   曲名与阅读字体子模块：查询 Resource Service 的可选 FONT 载荷，解码到 GUI 自有的 SDRAM 区。
  *
  * @details
  *          Service_GUI_Init() 在创建 Screen 之前调用 service_gui_font_init() 一次（GUI Task）。
  *          载荷可用时由 Build 校验容量后再写，把字形描述、cmap、字距与重排位图写进链接器为本模块
  *          预留的 `.sdram_gui_font` 区，并填写本模块持有的 lv_font_t；只读访问 Resource 的 FONT
  *          区，不写回。成功记一条 INFO（字形数、解码耗时），不可用或失败记一条带原因的 WARN，
  *          曲名 Label 改用 lv_font_montserrat_12。不使用 LVGL 堆。
  *
  *          解码区只经 CPU 读写（LVGL 软件渲染逐字形读取位图），不作 DMA 源或目标，
  *          因此不需要 Cache 维护。
  ******************************************************************************
  */

#include "Service/gui/font/gui_service_font.h"

#include <stdbool.h>
#include <stdint.h>

#include "Adapters/cortex/cycle_counter/cortex_m7_cycle_counter_adapter.h"
#include "Service/gui/font/gui_service_font_decoder.h"
#include "Service/log/log_service.h"
#include "Service/resource/resource_service.h"

/** @brief 链接器为 GUI 字体解码区预留的 SDRAM 起点（32 B 对齐）。 */
extern uint8_t __gui_font_decode_start__[];
/** @brief 链接器为 GUI 字体解码区预留的 SDRAM 终点。 */
extern uint8_t __gui_font_decode_end__[];

/* 正文只保留一档，曲名从不使用这个区域。 */
extern uint8_t __gui_reader_decode_start__[], __gui_reader_decode_end__[];
static lv_font_t reader_font;
static uint8_t reader_pixels;

/** @brief 日志 tag，静态存储期（DIAG-1）。 */
static const char service_gui_font_log_tag[] = "GUI";

/** @brief 解码成功后的曲名字体；dsc 指向解码区首块。 */
static lv_font_t service_gui_font_decoded;

/** @brief 解码成功后为真；为假时曲名用 Montserrat 12。 */
static bool service_gui_font_ready;

/**
 * @brief 记一条字体回退 WARN。
 * @param[in] reason 静态英文短语，说明为何不可用。
 */
static void service_gui_font_warn(const char *reason)
{
    char text[64];

    (void)lv_snprintf(text, sizeof(text), "Title font fallback: %s.", reason);
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_WARN, service_gui_font_log_tag, text);
}

/**
 * @brief 查询可选字体并解码；只在 GUI Task 的 Service_GUI_Init() 中调用一次。
 * @note  任何失败都不返回错误：记 WARN 后曲名回退 Montserrat，GUI 照常启动。
 *        解码器失败时不写解码区与字体对象，因此回退后不会留下半成品。
 */
void service_gui_font_init(void)
{
    Service_ResourceFontTypeDef payload;
    Service_GUI_FontDecodeInfoTypeDef info;
    Service_GUI_FontDecodeStatusTypeDef status;
    const uint32_t region_size = (uint32_t)(__gui_font_decode_end__ - __gui_font_decode_start__);
    uint32_t start_cycles;
    uint32_t elapsed_cycles;
    uint32_t frequency_hz;
    char text[80];

    reader_pixels = 0U;
    service_gui_font_ready = false;

    if ((Service_Resource_GetFont(&payload) != SERVICE_OK) || !payload.IsAvailable)
    {
        service_gui_font_warn("resource unavailable");
        return;
    }

    /* 计数器由 app_init() 在 Resource 加载前启动；这里只读，不复位，避免干扰其他测量。 */
    start_cycles = CortexM7CycleCounter_Read();

    status = service_gui_font_decode_build(payload.Data, payload.Length,
                                           __gui_font_decode_start__, region_size,
                                           &service_gui_font_decoded, &info);
    elapsed_cycles = CortexM7CycleCounter_Read() - start_cycles;

    if (status != SERVICE_GUI_FONT_DECODE_OK)
    {
        service_gui_font_warn(service_gui_font_decode_status_text(status));
        return;
    }

    service_gui_font_ready = true;

    frequency_hz = CortexM7CycleCounter_GetFrequencyHz();
    (void)lv_snprintf(text,
                      sizeof(text),
                      "Title font ready: glyphs=%lu, bytes=%lu, decode=%lu us.",
                      (unsigned long)info.GlyphCount,
                      (unsigned long)info.RegionSize,
                      (unsigned long)((frequency_hz == 0U) ? 0ULL :
                          ((uint64_t)elapsed_cycles * 1000000ULL / frequency_hz)));
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, service_gui_font_log_tag, text);
}

/**
 * @brief 显示曲目元数据的 Label（唱盘页曲名、Queue 曲名与歌手）应使用的字体（GUI-24）。
 * @return 解码成功时为资源包 FONT 解码出的字体，否则为 lv_font_montserrat_12。
 * @note  在 service_gui_font_init() 之后调用；结果在 GUI 生命周期内不变。
 */
const lv_font_t *service_gui_font_track_text(void)
{
    return service_gui_font_ready ? &service_gui_font_decoded : &lv_font_montserrat_12;
}

/**
 * @brief 只从 SDRAM 解码一档。Build 在写入前完成全部校验，失败保留旧字形和字号。
 * @param[in] pixels 请求的标称像素高度。
 * @return 已选中本档返回真，载荷不可用或解码失败返回假。
 */
static bool reader_decode(uint8_t pixels)
{
    Service_ResourceFontTypeDef payload;
    Service_GUI_FontDecodeInfoTypeDef info;
    char text[112];
    if ((Service_Resource_GetReaderFont(pixels, &payload) != SERVICE_OK) || !payload.IsAvailable)
    {
        return false;
    }
    const uint32_t start = CortexM7CycleCounter_Read();
    const uint32_t capacity = (uint32_t)(__gui_reader_decode_end__ - __gui_reader_decode_start__);
    const Service_GUI_FontDecodeStatusTypeDef status = service_gui_font_decode_build(
        payload.Data, payload.Length, __gui_reader_decode_start__, capacity, &reader_font, &info);
    const uint32_t us = CortexM7CycleCounter_CyclesToUs(CortexM7CycleCounter_Read() - start);
    if (status != SERVICE_GUI_FONT_DECODE_OK)
    {
        (void)lv_snprintf(text, sizeof(text), "Reader font %u px: %s, decode=%lu us.",
                          (unsigned)pixels, service_gui_font_decode_status_text(status), (unsigned long)us);
        (void)Service_Log_Post(SERVICE_LOG_LEVEL_WARN, service_gui_font_log_tag, text);
        return false;
    }
    reader_pixels = pixels;
    (void)lv_snprintf(text, sizeof(text), "Reader font %u px: glyphs=%lu, bytes=%lu, decode=%lu us, width=%u.",
                      (unsigned)pixels, (unsigned long)info.GlyphCount, (unsigned long)info.RegionSize,
                      (unsigned long)us, (unsigned)lv_font_get_glyph_width(&reader_font, 0x9F99U, 0U));
    (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, service_gui_font_log_tag, text);
    return true;
}

/**
 * @brief GUI 任务同步切换字号；复用解码区前解除旧引用，失败优先保留当前字号。
 * @param[in] pixels 请求字号。首次加载失败时按默认、较小、较大次序试可用档位。
 * @param[in] bind 每次都须同步更新所有持有旧字体的控件；无控件引用字体时可传 NULL。
 * @param[in,out] context 回调上下文，仅在本次调用期间使用。
 * @return 实际选中的字号；全部不可用时返回零，控件保持安全字体，由调用方提示用户。
 */
uint8_t service_gui_font_reader_select(uint8_t pixels, Service_GUI_FontBind_Callback_t bind, void *context)
{
    static const uint8_t fallback[] = {16U, 14U, 18U, 20U};
    if ((reader_pixels == 0U) || (reader_pixels != pixels))
    {
        if (bind != NULL)
        {
            bind(service_gui_font_track_text(), context);
        }
        if (!reader_decode(pixels) && (reader_pixels == 0U))
        {
            for (size_t i = 0; i < sizeof(fallback); ++i)
            {
                if ((pixels != fallback[i]) && reader_decode(fallback[i]))
                {
                    break;
                }
            }
        }
        if (reader_pixels != pixels)
        {
            char text[64];
            (void)lv_snprintf(text, sizeof(text), "Reader font fallback: requested=%u, active=%u.",
                              (unsigned)pixels, (unsigned)reader_pixels);
            (void)Service_Log_Post(SERVICE_LOG_LEVEL_WARN, service_gui_font_log_tag, text);
        }
    }
    if ((bind != NULL) && (reader_pixels != 0U))
    {
        bind(&reader_font, context);
    }
    return reader_pixels;
}

/**
 * @brief GUI 任务在选中字号后取字体供 LVGL 度量与渲染。
 * @return 当前字体或 NULL；只借用到下次换档，禁止跨换档持有字形或位图指针。
 */
const lv_font_t *service_gui_font_reader(void)
{
    return reader_pixels == 0U ? NULL : &reader_font;
}
