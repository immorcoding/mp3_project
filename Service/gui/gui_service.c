/**
  ******************************************************************************
  * @file    gui_service.c
  * @brief   LVGL v8 显示、触摸与 SPI DMA 刷新的 Service 装配实现。
  *
  * @details
  *          本 Module 在唯一 GUI Task 中持有 LVGL 显示/输入驱动和两块 SDRAM
  *          绘制缓冲。它把 LVGL flush/wait callback 映射为 Platform LCD 异步
  *          写入与 FreeRTOS 任务通知，并把 Platform Touch 原始触点提供给
  *          LVGL Pointer 输入驱动。
  ******************************************************************************
  */

#include "Service/gui/gui_service.h"
#include "Service/gui/gui_service_input.h"
#include "Service/gui/gui_service_sleep.h"
#include "Service/gui/boot/gui_service_boot.h"
#include "Service/gui/font/gui_service_font.h"
#include "Service/gui/gui_service_config.h"
#include "Service/gui/main/gui_service_main.h"
#include "Service/gui/main/queue/gui_service_main_queue.h"
#include "Service/gui/main/settings/gui_service_main_settings.h"
#include "Service/gui/main/title/gui_service_main_title.h"
#include "Service/gui/main/transport/gui_service_main_transport.h"
#include "Service/gui/main/vinyl/gui_service_main_vinyl.h"
#include "Service/gui/theme/gui_service_theme.h"
#include "Service/gui/theme/gui_service_theme_style.h"
#include "Service/gui/view/gui_service_view.h"
#include "Service/log/log_service.h"

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "Platform/lcd/platform_lcd.h"
#include "Platform/touch/platform_touch.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"

/* 睡眠上限就是屏幕刷新周期：再睡久就会错过下一次刷新（GUI-28）。 */
_Static_assert(SERVICE_GUI_SLEEP_MAX_MS == LV_DISP_DEF_REFR_PERIOD,
               "SERVICE_GUI_SLEEP_MAX_MS must equal LV_DISP_DEF_REFR_PERIOD");

/**
 * @brief LVGL v8 仅保存两块绘制缓冲的指针，故其存储期必须覆盖显示驱动的整个生命周期。
 */
static lv_color_t service_gui_draw_buffer_1[
    PLATFORM_LCD_WIDTH * SERVICE_GUI_DRAW_BUFFER_LINES]
    __attribute__((section(".sdram_framebuffer"),
                   aligned(PLATFORM_DCACHE_LINE_SIZE)));

static lv_color_t service_gui_draw_buffer_2[
    PLATFORM_LCD_WIDTH * SERVICE_GUI_DRAW_BUFFER_LINES]
    __attribute__((section(".sdram_framebuffer"),
                   aligned(PLATFORM_DCACHE_LINE_SIZE)));

static lv_disp_draw_buf_t service_gui_draw_buffer;
static lv_disp_drv_t service_gui_display_driver;
static lv_indev_drv_t service_gui_touch_driver;
static lv_disp_t *service_gui_display;
static TickType_t service_gui_last_tick;
static uint32_t service_gui_notify_index;

/** @brief Service_GUI_Init() 已完整成功；之前不接受运行时外观切换。 */
static bool service_gui_ready;

/** @brief 有效屏幕触摸（按下或持续滑动）单调活动计数，供无操作自动锁屏重置计时。 */
static uint32_t service_gui_touch_activity_count;

/**
  * @brief  向 LVGL 提供当前触摸状态。
  * @param  indev_drv 当前 LVGL Pointer 输入驱动。
  * @param  data LVGL 提供的输入采样输出。
  * @note   回调由 GUI Task 内的 LVGL 定时器调用。I2C 读取失败时主动报告释放，
  *         防止暂态通信错误使 LVGL 永久保留上一次按下状态；Platform 已在失败时
  *         重置 I2C，下一帧照常读（HWD-7）。本回调不记日志。坐标当前直接使用
  *         控制器原始 X/Y；后续校准仅修改本函数，不向 Platform 下沉 UI 方向。
  */
static void service_gui_touch_read_callback(
    lv_indev_drv_t *indev_drv,
    lv_indev_data_t *data)
{
    Platform_Touch_RawPointTypeDef raw_point;

    (void)indev_drv;
    data->state = LV_INDEV_STATE_RELEASED;

    /* 触摸初始化失败或连续读失败已停用后，不再触发 I2C 轮询（HWD-7）。 */
    if (!Platform_Touch_IsAvailable())
    {
        return;
    }

    if (Platform_Touch_ReadRawPoint(&raw_point) != PLATFORM_OK)
    {
        return;
    }

    if (!raw_point.IsPressed)
    {
        return;
    }

    if ((raw_point.X >= PLATFORM_LCD_WIDTH) ||
        (raw_point.Y >= PLATFORM_LCD_HEIGHT))
    {
        return;
    }

    data->point.x = (lv_coord_t)raw_point.X;
    data->point.y = (lv_coord_t)raw_point.Y;
    data->state = LV_INDEV_STATE_PRESSED;
    service_gui_touch_activity_count++;
}

/** @brief 触摸故障日志的 tag（静态存储期，DIAG-1）。 */
static const char service_gui_touch_log_tag[] = "TOUCH";

/**
  * @brief  把总线错误种类写成 `NACK|TIMEOUT` 形式的短文本。
  * @param[in] bus_error PLATFORM_TOUCH_BUS_ERROR_* 组合。
  * @param[out] text 输出缓冲。
  * @param[in] size 输出缓冲字节数；6 个名字全出现时需 37 字节，放不下时截断。
  */
static void service_gui_touch_format_bus_error(uint32_t bus_error, char *text, uint32_t size)
{
    static const struct
    {
        uint32_t bit;
        const char *name;
    } names[] = {
        {PLATFORM_TOUCH_BUS_ERROR_BERR, "BERR"},
        {PLATFORM_TOUCH_BUS_ERROR_ARLO, "ARLO"},
        {PLATFORM_TOUCH_BUS_ERROR_NACK, "NACK"},
        {PLATFORM_TOUCH_BUS_ERROR_TIMEOUT, "TIMEOUT"},
        {PLATFORM_TOUCH_BUS_ERROR_OTHER, "OTHER"},
        {PLATFORM_TOUCH_BUS_ERROR_INJECTED, "INJECTED"},
    };
    uint32_t used = 0u;
    uint32_t i;

    text[0] = '\0';
    for (i = 0u; i < (uint32_t)(sizeof(names) / sizeof(names[0])); i++)
    {
        if ((bus_error & names[i].bit) == 0u)
        {
            continue;
        }
        used += (uint32_t)lv_snprintf(&text[used], size - used, "%s%s",
                                      (used == 0u) ? "" : "|", names[i].name);
        if (used >= size)
        {
            return;
        }
    }
}

/**
  * @brief  取走 Platform Touch 的读点故障报告并记日志（HWD-7）。
  * @note   在 Service_GUI_Process() 中、LVGL 读点回调之外调用：正常读点时 Platform
  *         没有报告，不投递任何日志；每轮故障最多首次失败、恢复、停用三行（DIAG-3）。
  */
static void service_gui_touch_log_faults(void)
{
    Platform_Touch_FaultReportTypeDef report;
    char bus_text[40];
    char text[96];

    if (!Platform_Touch_TakeFaultReport(&report))
    {
        return;
    }

    if ((report.Events & PLATFORM_TOUCH_FAULT_EVENT_FAILED) != 0u)
    {
        service_gui_touch_format_bus_error(report.FirstBusError, bus_text, sizeof(bus_text));
        (void)lv_snprintf(text, sizeof(text),
                          "Read failed: bus=%s, frame dropped, I2C reset.", bus_text);
        (void)Service_Log_Post(SERVICE_LOG_LEVEL_WARN, service_gui_touch_log_tag, text);
    }

    if ((report.Events & PLATFORM_TOUCH_FAULT_EVENT_RECOVERED) != 0u)
    {
        (void)lv_snprintf(text, sizeof(text), "Recovered after %lu failed reads.",
                          (unsigned long)report.RecoveredAfter);
        (void)Service_Log_Post(SERVICE_LOG_LEVEL_INFO, service_gui_touch_log_tag, text);
    }

    if ((report.Events & PLATFORM_TOUCH_FAULT_EVENT_DISABLED) != 0u)
    {
        (void)lv_snprintf(text, sizeof(text),
                          "Disabled after %lu consecutive failed reads in %lu ms; touch stays released.",
                          (unsigned long)report.DisabledAfter,
                          (unsigned long)report.DisabledAfterMs);
        (void)Service_Log_Post(SERVICE_LOG_LEVEL_ERROR, service_gui_touch_log_tag, text);
    }
}

static void service_gui_lcd_transfer_callback(
    Platform_LCD_TransferEventTypeDef event,
    void *context)
{
    TaskHandle_t gui_task_handle = (TaskHandle_t)context;
    BaseType_t higher_priority_task_woken = pdFALSE;

    (void)event;

    /*
     * Platform LCD 只在 SPI EOT 或错误后发布最终事件。此时缓冲已经不再被 LCD DMA
     * 使用，才可通知 LVGL 归还本次 flush 的绘制缓冲。
     */
    lv_disp_flush_ready(&service_gui_display_driver);

    if (gui_task_handle == NULL)
    {
        return;
    }

    vTaskNotifyGiveIndexedFromISR(
        gui_task_handle,
        (UBaseType_t)service_gui_notify_index,
        &higher_priority_task_woken);
    portYIELD_FROM_ISR(higher_priority_task_woken);
}

static void service_gui_flush_callback(
    lv_disp_drv_t *disp_drv,
    const lv_area_t *area,
    lv_color_t *color_p)
{
    Platform_StatusTypeDef lcd_status;

    lcd_status = Platform_LCD_StartWrite(
        (uint16_t)area->x1,
        (uint16_t)area->y1,
        (uint16_t)area->x2,
        (uint16_t)area->y2,
        (const uint16_t *)color_p);

    if (lcd_status != PLATFORM_OK)
    {
        /* DMA 未启动，当前绘制缓冲可以立即归还 LVGL。 */
        lv_disp_flush_ready(disp_drv);
    }
}

/**
  * @brief  在 GUI Task 中等待当前 SPI DMA 刷新结束。
  * @param  disp_drv 当前 LVGL 显示驱动。
  * @note   只有 LVGL 已标记绘制缓冲为 flushing 时才会进入本回调。DMA 最终事件
  *         由 ISR 同时调用 lv_disp_flush_ready() 并发送任务通知。
  */
static void service_gui_flush_wait_callback(
    lv_disp_drv_t *disp_drv)
{
    (void)disp_drv;

    (void)ulTaskNotifyTakeIndexed(
        (UBaseType_t)service_gui_notify_index,
        pdTRUE,
        portMAX_DELAY);
}

/**
 * @brief  初始化 GUI Task 独占的 LVGL、显示、触摸与启动视觉序列。
 * @param[in] notify_index GUI Task 通知数组中的 LCD DMA 完成槽，由 APP 枚举注入。
 * @retval SERVICE_OK 全部 LVGL Driver、LCD 最终回调、Pointer 输入和 Boot 资源已就绪。
 * @retval SERVICE_BUSY GUI 已初始化，或 Platform LCD 正在使用其唯一最终回调。
 * @retval SERVICE_INVALID_PARAM 通知槽越界，或壁纸资源不满足当前 Canvas 视觉处理约束。
 * @retval SERVICE_ERROR 显示、输入或启动视觉资源的注册/生成失败。
 * @retval SERVICE_NOT_READY GUI 生成对象或内部 Canvas 尚未就绪。
 * @note   只能由 GUI Task 调用一次。先以 STARTUP 外观初始化共享颜色 style，再由
 *         view/ 创建全部 Screen 并加载 Boot，然后应用 Screen 外观、准备 Main 与 Boot。
 *         当前 GUI Task 将任何非 SERVICE_OK 视为致命初始化故障并进入
 *         Error_Handler()；本 Module 尚未提供失败后的回滚或重试。
 */
Service_StatusTypeDef Service_GUI_Init(uint32_t notify_index)
{
    Platform_StatusTypeDef lcd_status;
    Service_StatusTypeDef gui_status;

    if (notify_index >= (uint32_t)configTASK_NOTIFICATION_ARRAY_ENTRIES)
    {
        return SERVICE_INVALID_PARAM;
    }

    if (service_gui_display != NULL)
    {
        return SERVICE_BUSY;
    }

    service_gui_notify_index = notify_index;
    service_gui_touch_activity_count = 0U;

    lv_init();

    lv_disp_draw_buf_init(
        &service_gui_draw_buffer,
        service_gui_draw_buffer_1,
        service_gui_draw_buffer_2,
        PLATFORM_LCD_WIDTH * SERVICE_GUI_DRAW_BUFFER_LINES);

    lv_disp_drv_init(&service_gui_display_driver);
    service_gui_display_driver.hor_res = PLATFORM_LCD_WIDTH;
    service_gui_display_driver.ver_res = PLATFORM_LCD_HEIGHT;
    service_gui_display_driver.draw_buf = &service_gui_draw_buffer;
    service_gui_display_driver.flush_cb = service_gui_flush_callback;
    service_gui_display_driver.wait_cb = service_gui_flush_wait_callback;

    service_gui_display = lv_disp_drv_register(&service_gui_display_driver);

    if (service_gui_display == NULL)
    {
        return SERVICE_ERROR;
    }

    lcd_status = Platform_LCD_SetTransferCallback(
        service_gui_lcd_transfer_callback,
        xTaskGetCurrentTaskHandle());

    if (lcd_status == PLATFORM_BUSY)
    {
        return SERVICE_BUSY;
    }

    if (lcd_status != PLATFORM_OK)
    {
        return SERVICE_ERROR;
    }

    lv_indev_drv_init(&service_gui_touch_driver);
    service_gui_touch_driver.type = LV_INDEV_TYPE_POINTER;
    service_gui_touch_driver.disp = service_gui_display;
    service_gui_touch_driver.read_cb = service_gui_touch_read_callback;

    if (lv_indev_drv_register(&service_gui_touch_driver) == NULL)
    {
        return SERVICE_ERROR;
    }

    service_gui_last_tick = xTaskGetTickCount();

    /* 曲名字体必须先于对象创建：view/ 创建曲名 Label 时取它的字体与行高；失败只回退 Montserrat。 */
    service_gui_font_init();

    /* 共享颜色 style 必须先于对象创建，view/ 创建时直接引用它们。 */
    service_gui_theme_style_init();

    gui_status = service_gui_view_create();
    if (gui_status != SERVICE_OK)
    {
        return gui_status;
    }

    service_gui_theme_style_apply(service_gui_view_get());

    gui_status = service_gui_main_prepare(
        service_gui_view_wallpaper());

    if (gui_status != SERVICE_OK)
    {
        return gui_status;
    }

    gui_status = service_gui_boot_prepare_background(
        service_gui_view_wallpaper());

    if (gui_status != SERVICE_OK)
    {
        return gui_status;
    }

    /*
     * view/ 创建时已经加载 Boot Screen，不能再依赖其 SCREEN_LOADED 事件来启动
     * Service 持有的动画。后续动画在此处显式启动，确保背景资源已完成运行时绑定。
     */
    service_gui_boot_start();
    service_gui_ready = true;

    /* Init 期间没有跑 timer_handler，不能把这段墙钟一次性灌进 lv_tick，
     * 否则 Boot 的切屏延迟会在第一圈 Process 立刻到期。 */
    service_gui_last_tick = xTaskGetTickCount();

    return SERVICE_OK;
}

/**
 * @brief  推进 GUI Task 的 LVGL Tick、输入、动画与刷新处理，并给出本圈之后该睡多久。
 * @return GUI Task 本圈结束后应睡的毫秒数，恒在 SERVICE_GUI_SLEEP_MIN_MS（1）到
 *         SERVICE_GUI_SLEEP_MAX_MS（16，即 LV_DISP_DEF_REFR_PERIOD）之间。
 *         等于 lv_timer_handler() 的返回值减本圈实际耗时再夹上下限；输入槽里有待取走的
 *         命令时只给下限（GUI-28）。
 * @note   只能由完成 Service_GUI_Init() 的同一 GUI Task 周期调用。LCD DMA 传输
 *         期间，LVGL 通过本 Module 的 wait callback 阻塞等待最终 ISR 事件。
 *         本函数自己不睡眠，睡眠由调用方在测量段之外完成；忽略返回值（如 GUI 模拟器）
 *         只是不让出 CPU，LVGL 行为不变。本圈耗时只量本函数内部（lv_tick_inc 到
 *         handler 返回）；下一圈 Process 之前的 gui_step 耗时不在其中，帧间隔会多出这么久。
 */
uint32_t Service_GUI_Process(void)
{
    const TickType_t current_tick = xTaskGetTickCount();
    const TickType_t elapsed_ticks = current_tick - service_gui_last_tick;
    uint32_t timer_ms;
    uint32_t used_ms;

    if (elapsed_ticks != 0U)
    {
        /* TickType_t 无符号回绕的减法仍能得到两次调用之间的正确间隔。 */
        lv_tick_inc((uint32_t)elapsed_ticks * (uint32_t)portTICK_PERIOD_MS);
        service_gui_last_tick = current_tick;
    }

    timer_ms = lv_timer_handler();

    /* 读点回调在 handler 里；故障日志在它之外投递，不进每帧的读点路径。 */
    service_gui_touch_log_faults();

    /*
     * lv_tick 只在上面推进，handler 运行期间时间不动，timer_ms 是按开头的冻结时间算的；
     * 渲染与等 DMA 花掉的时间要用 FreeRTOS tick 另量，睡眠时扣掉，否则会叠到帧间隔上。
     */
    used_ms = (uint32_t)(xTaskGetTickCount() - current_tick) * (uint32_t)portTICK_PERIOD_MS;

    return service_gui_sleep_ms(timer_ms, used_ms, service_gui_input_has_pending());
}

/**
 * @brief 读取 QueueTab 顶部已滚出的整行数，供 GUI Task 计算下一窗 Index。
 * @return 完整滚出顶部的行数；对象未就绪或尚无行时为 0。
 * @note 不包含 APP 的界面数据格子。只能由同一 GUI Task 调用。
 */
uint16_t Service_GUI_QueueScrollLead(void)
{
    return service_gui_main_queue_scroll_lead();
}

/**
 * @brief 取走上一圈 Process() 记下的一次点击。
 * @param[out] input 命令与可选 param；无点击时 command 为 NONE。
 * @retval SERVICE_OK 已写入 input。
 * @retval SERVICE_INVALID_PARAM input 为空。
 * @note 只能由同一 GUI Task 调用。不包含 APP 的界面数据格子。
 *       `MUSIC_QUEUE_SELECT` 时 param 为播放列表下标；进度条手势 `MUSIC_SEEK_PRESS/DRAG/RELEASE` 时为 0..SERVICE_GUI_SEEK_SCALE 千分比。
 *       空闲不是 NOT_READY。
 */
Service_StatusTypeDef Service_GUI_ConsumeInput(Service_GUI_InputTypeDef *input)
{
    return service_gui_input_consume(input);
}

/**
 * @brief 按 playing 更新 Now Playing 播放/暂停符号。
 * @param[in] playing 为真显示 PAUSE，否则 PLAY。
 * @retval SERVICE_OK 已改图标。
 * @retval SERVICE_NOT_READY 图标对象尚未创建。
 * @note 只能由同一 GUI Task 调用。
 */
Service_StatusTypeDef Service_GUI_TransportApply(bool playing)
{
    return service_gui_main_transport_apply(playing);
}

/**
 * @brief 按百分比更新 Now Playing 进度条；按下拖动时不写回。
 * @param[in] percent 0..100 的播放进度；大于 100 时夹到 100。
 * @retval SERVICE_OK 已写入，或拖动中已跳过。
 * @retval SERVICE_NOT_READY 进度条对象尚未创建。
 * @note 只能由同一 GUI Task 调用。不解码、不发跳转命令。
 */
Service_StatusTypeDef Service_GUI_ProgressApply(uint8_t percent)
{
    return service_gui_main_transport_apply_progress(percent);
}

/**
 * @brief 设置 Now Playing 进度条是否响应按压（GUI-10：总时长未知时不响应）。
 * @param[in] enabled 为假时按下进度条不跟手、不 post 手势事件，外观不变（不置灰）；
 *            若此刻正在拖动，按 Service_GUI_SeekCancel() 结束这次拖动。
 * @retval SERVICE_OK 已设置。
 * @retval SERVICE_NOT_READY 进度条对象尚未创建。
 * @note 只能由同一 GUI Task 调用。Init 后为假，由调用方按播放快照打开。
 */
Service_StatusTypeDef Service_GUI_SeekEnable(bool enabled)
{
    return service_gui_main_transport_seek_enable(enabled);
}

/**
 * @brief 结束 Now Playing 进度条正在进行的拖动，不 post 松手或取消（GUI-10：换曲取消拖动）。
 * @retval SERVICE_OK 已结束，或没有在拖。
 * @retval SERVICE_NOT_READY 进度条对象尚未创建。
 * @note 只能由同一 GUI Task 调用。手指不抬起前这次按压的其余部分被忽略；
 *       之后的 Service_GUI_ProgressApply() 立即生效。
 */
Service_StatusTypeDef Service_GUI_SeekCancel(void)
{
    return service_gui_main_transport_seek_cancel();
}

/**
 * @brief 记下 Now Playing 时间 Label 的“已解码/总时长”，状态行显示时间时写入。
 * @param[in] position_ms 已解码时间，按整秒向下取整显示为 `m:ss`。
 * @param[in] duration_ms 总时长；0 表示未知，显示 `--:--`。
 * @retval SERVICE_OK 已记下，并按“常驻文本 > 跳过提示 > 时间”写入或暂不显示。
 * @retval SERVICE_NOT_READY 时间 Label 尚未创建（Init 未成功）。
 * @note 只能由同一 GUI Task 在 Init() 成功后调用。不按墙钟走表；文本未变时不重写 Label。
 */
Service_StatusTypeDef Service_GUI_TimeApply(uint32_t position_ms, uint32_t duration_ms)
{
    return service_gui_main_transport_apply_time(position_ms, duration_ms);
}

/**
 * @brief 设置或取消状态行（时间 Label）的常驻文本，如停止原因短语（#72 D2）。
 * @param[in] text 非 NULL 时常驻显示（Label 拷贝文本）并取消跳过提示；NULL 时回到时间。
 * @retval SERVICE_OK 状态行已刷新。
 * @retval SERVICE_NOT_READY 时间 Label 尚未创建（Init 未成功）。
 * @note 只能由同一 GUI Task 在 Init() 成功后调用。优先级“常驻文本 > 跳过提示 > 时间”只在 Service 内实现。
 */
Service_StatusTypeDef Service_GUI_StatusApply(const char *text)
{
    return service_gui_main_transport_apply_status(text);
}

/**
 * @brief 累加跳过坏文件数并在状态行临时显示 `Skipped 1 file` / `Skipped k files`（#72 D3）。
 * @param[in] added 本次新增的跳过数；0 不做任何事。
 * @retval SERVICE_OK 已累加并重新计时，或因有常驻文本而忽略。
 * @retval SERVICE_NOT_READY 时间 Label 尚未创建（Init 未成功）。
 * @retval SERVICE_ERROR LVGL 未能创建提示计时器，状态行不变。
 * @note 只能由同一 GUI Task 在 Init() 成功后调用。约 SERVICE_GUI_MUSIC_SKIP_NOTICE_MS 后回到时间，
 *       期间再调用则累加并重新计时；累加数在到期或被常驻文本取消时清零。按 LVGL tick 计时。
 */
Service_StatusTypeDef Service_GUI_SkipNoticeApply(uint32_t added)
{
    return service_gui_main_transport_apply_skip_notice(added);
}

/**
 * @brief 让状态行闪一次（约 SERVICE_GUI_MUSIC_STATUS_FLASH_MS 的 text_opa 动画，#72 D4）。
 * @retval SERVICE_OK 闪烁已开始。
 * @retval SERVICE_NOT_READY 时间 Label 尚未创建（Init 未成功）。
 * @note 只能由同一 GUI Task 在 Init() 成功后调用。同一 Label 至多一条闪烁动画，重复调用重启而不叠加。
 */
Service_StatusTypeDef Service_GUI_StatusFlash(void)
{
    return service_gui_main_transport_flash();
}

/**
 * @brief 在 Now Playing 曲名与歌手 Label 一次写入同一曲目身份的两列文本。
 * @param[in] text 曲名，以 '\0' 结尾的 UTF-8 文本（曲目显示名、空串或 `--`），Label 会拷贝；空串表示留空。
 * @param[in] artist 歌手，以 '\0' 结尾的 UTF-8 文本，Label 会拷贝；NULL 或空串表示无歌手（留空）。
 * @retval SERVICE_OK 两列已写入，或与现有文本相同未重写。
 * @retval SERVICE_INVALID_PARAM text 为 NULL；此时两列都不改。
 * @retval SERVICE_NOT_READY 曲名或歌手 Label 尚未创建（Init 未成功）。
 * @note 只能由同一 GUI Task 在 Init() 成功后调用。Service 不认识文本的语义，只负责画：
 *       曲名宽于可见窗口（SERVICE_GUI_MUSIC_TITLE_WIDTH）时单行循环滚动，否则静止居中；
 *       歌手宽于同一窗口时截断加省略号。占位文案（如 `Unknown Artist`）由调用方决定。
 *       调用返回后调用方可释放或复用两段文本（如 GUI 的结果副本被下一次读结果覆盖）。
 */
Service_StatusTypeDef Service_GUI_TitleApply(const char *text, const char *artist)
{
    return service_gui_main_title_apply(text, artist);
}

/**
 * @brief 按 playing 起转或停转 Now Playing 唱盘；reset_angle 先归零。
 * @param[in] playing 为真从当前角度顺时针匀速续转（6 s 一圈），为假停在当前角度。
 * @param[in] reset_angle 为真先把角度归零，用于切歌与清空播放内容。
 * @retval SERVICE_OK 动画状态已与参数一致。
 * @retval SERVICE_NOT_READY 唱盘尚未准备。
 * @note 只能由同一 GUI Task 调用。调用方按播放快照在三态变化或需要归零时调用，
 *       Service 不读播放快照。重复调用不叠加动画。
 */
Service_StatusTypeDef Service_GUI_VinylApply(bool playing, bool reset_angle)
{
    return service_gui_main_vinyl_apply(playing, reset_angle);
}

/**
 * @brief 把一窗曲名与歌手填进 Queue 可见行，不包含 APP 的界面数据格子。
 * @param[in] titles 曲名字符串指针表；length 为 0 时允许为 NULL。
 * @param[in] artists 与 titles 平行的歌手字符串指针表；NULL 表示全部行歌手为空，单项可为 ""。
 * @param[in] length 本窗实际条数，至多 SERVICE_GUI_MAIN_QUEUE_MAX_ROWS。
 * @param[in] window_index 本窗在播放列表上的起点，用于转 head。
 * @param[in] current_index 正在播放的播放列表下标；无当前曲时为
 *            SERVICE_GUI_QUEUE_NO_CURRENT。
 * @retval SERVICE_OK 已按 Length 显示，或 Length 为 0 已全部 Hidden。
 * @retval SERVICE_INVALID_PARAM Length 超上限，或 Length 非 0 但 titles 为空。
 * @retval SERVICE_NOT_READY QueueTab 尚未创建。
 * @retval SERVICE_ERROR 补造行时 LVGL 未能创建对象。
 * @note 只能由完成 Service_GUI_Init() 的同一 GUI Task 调用。曲名由调用方持有，
 *       Label 会拷贝文本，调用返回后调用方可改写自己的窗口副本。曲名与歌手由调用方备好，
 *       本函数不解析路径、不替换空歌手（GUI-25）。
 *       已有行转 head 回收，不按整表无限 create。
 */
Service_StatusTypeDef Service_GUI_QueueApply(
    const char **titles,
    const char **artists,
    uint16_t length,
    uint16_t window_index,
    uint16_t current_index)
{
    return service_gui_main_queue_apply(titles, artists, length, window_index, current_index);
}

/**
 * @brief 运行时切换外观：调色板、Screen 壁纸/Ground 与 Music 毛玻璃/薄层。
 * @param[in] id `SERVICE_GUI_THEME_DEFAULT` 或 `SERVICE_GUI_THEME_SOLID`。
 * @retval SERVICE_OK 已切换。
 * @retval SERVICE_INVALID_PARAM id 非法；或首次生成毛玻璃失败（已回滚）。当前外观不变。
 * @retval SERVICE_NOT_READY Service_GUI_Init() 尚未成功，当前外观不变。
 * @retval SERVICE_BUSY 启动视觉序列（Boot / BootReveal / 淡入 Lock）尚未结束，当前外观不变。
 * @note 只能由 GUI Task 调用。整个启动视觉序列（0..5200 ms）完成前均拒绝切换：既避免
 *       Boot 显示期间改写共享 Canvas 工作帧，也保证 BootReveal 尾段不提前跳变外观。
 *       首次切到 Default 时按需生成 Music 毛玻璃，之后切换不再重复模糊。
 */
Service_StatusTypeDef Service_GUI_ThemeApply(uint8_t id)
{
    const Service_GUI_ViewTypeDef *view = service_gui_view_get();
    const uint8_t previous = service_gui_theme_get_current();
    Service_StatusTypeDef status;

    if (!service_gui_ready)
    {
        return SERVICE_NOT_READY;
    }

    if (service_gui_boot_is_active())
    {
        return SERVICE_BUSY;
    }

    status = service_gui_theme_select(id);
    if (status != SERVICE_OK)
    {
        return status;
    }

    service_gui_theme_style_apply(view);
    status = service_gui_main_apply_theme();

    if (status != SERVICE_OK)
    {
        /* 毛玻璃生成失败时整体回到原外观，不留下半套外观。 */
        (void)service_gui_theme_select(previous);
        service_gui_theme_style_apply(view);
        (void)service_gui_main_apply_theme();
    }

    return status;
}

/**
 * @brief 把纯显示参数刷新到 Settings 页的 A 版分组卡片控件。
 * @param[in] state 外观、音量百分比、自动锁屏档位、三键动作下标与 Session only 标志。
 * @retval SERVICE_OK 已刷新显示。
 * @retval SERVICE_INVALID_PARAM state 为空。
 * @retval SERVICE_NOT_READY Settings 视图尚未准备。
 * @note 只能由同一 GUI Task 在 Service_GUI_Init() 成功后调用。
 */
Service_StatusTypeDef Service_GUI_SettingsApply(
    const Service_GUI_SettingsStateTypeDef *state)
{
    return service_gui_main_settings_apply(state);
}

/**
 * @brief 把纯显示参数刷新到 Settings 页的 About 卡片 5 行与 Internal Flash 强调色。
 * @param[in] about About 5 行只读文本及强调色标记。
 * @retval SERVICE_OK 已刷新显示。
 * @retval SERVICE_INVALID_PARAM about 为空。
 * @retval SERVICE_NOT_READY Settings 视图尚未准备。
 * @note 只能由同一 GUI Task 在 Service_GUI_Init() 成功后调用。
 */
Service_StatusTypeDef Service_GUI_SettingsAboutApply(
    const Service_GUI_SettingsAboutTypeDef *about)
{
    return service_gui_main_settings_apply_about(about);
}

/**
 * @brief 查询 Settings 页当前是否处于主界面前台可见态（非 Boot / BootReveal / Lock / 锁屏过渡 / 其他主页面）。
 * @retval true 当前在主界面且分页器已吸附停稳在 Settings 页。
 * @retval false GUI 未就绪、处于启动或锁屏界面（含已发起回锁过渡）、处于切页吸附途中，或当前停在 Music / Books 页。
 * @note 只能由同一 GUI Task 调用，不阻塞。
 */
bool Service_GUI_IsSettingsVisible(void)
{
    const Service_GUI_ViewTypeDef *view;

    if (!service_gui_ready || (service_gui_display == NULL))
    {
        return false;
    }

    view = service_gui_view_get();
    if (service_gui_boot_is_active() ||
        (view->main.screen == NULL) ||
        ((view->lock != NULL) && (service_gui_display->scr_to_load == view->lock)) ||
        (lv_scr_act() != view->main.screen))
    {
        return false;
    }

    return service_gui_main_is_settings_active();
}

/**
 * @brief 查询当前触摸链路是否处于可用状态（透传 Platform Touch 运行状态）。
 * @return 触摸可用返回 true；初始化失败或连续故障停用返回 false。
 * @note 不触发 I2C 通信，不阻塞。
 */
bool Service_GUI_IsTouchAvailable(void)
{
    return Platform_Touch_IsAvailable();
}

/**
 * @brief 查询 12 px 曲目文本是否已启用可选中文字库（而非回退内建西文 Montserrat）。
 * @return 已启用解码后的中文字库返回 true；未初始化或回退内建字体返回 false。
 * @note 直接比对 service_gui_font_track_text() 返回值，不改动字库子模块；只能由 GUI Task 调用。
 */
bool Service_GUI_IsTrackFontCjkReady(void)
{
    return service_gui_ready && (service_gui_font_track_text() != &lv_font_montserrat_12);
}

/**
 * @brief 查询当前顶层活动屏幕所处的生命周期阶段（Boot / Lock / Main）。
 * @retval SERVICE_GUI_SCREEN_BOOT GUI 未就绪或仍处于 Boot / BootReveal（含淡入 Lock 期间）。
 * @retval SERVICE_GUI_SCREEN_LOCK 当前活动屏幕为 Lock 待机屏，或已发起向 Lock 的过渡动画。
 * @retval SERVICE_GUI_SCREEN_MAIN 当前活动屏幕为 Main 主界面，或正处于上滑解锁至 Main 的过渡中。
 * @note 只能由 GUI Task 调用，不阻塞；纳入 disp->scr_to_load 以消除同帧切屏状态滞后。
 */
Service_GUI_ScreenStateTypeDef Service_GUI_GetScreenState(void)
{
    const Service_GUI_ViewTypeDef *view = service_gui_view_get();
    lv_obj_t *active;
    lv_obj_t *to_load;

    if (!service_gui_ready || (service_gui_display == NULL) || service_gui_boot_is_active())
    {
        return SERVICE_GUI_SCREEN_BOOT;
    }

    active = lv_scr_act();
    to_load = service_gui_display->scr_to_load;
    if ((view->lock != NULL) && (to_load == view->lock))
    {
        return SERVICE_GUI_SCREEN_LOCK;
    }

    if ((view->main.screen != NULL) &&
        ((to_load == view->main.screen) || (active == view->main.screen)))
    {
        return SERVICE_GUI_SCREEN_MAIN;
    }

    if ((view->lock != NULL) && (active == view->lock))
    {
        return SERVICE_GUI_SCREEN_LOCK;
    }

    return SERVICE_GUI_SCREEN_BOOT;
}

/**
 * @brief 读取有效触摸按下或持续滑动的单调活动序号。
 * @return 自 Service_GUI_Init() 以来读到的有效按下采样次数（无符号回绕）。
 * @note 仅在坐标合法且未发生触摸故障时递增，供应用按差值判定是否重置自动锁屏计时；只能由 GUI Task 调用。
 */
uint32_t Service_GUI_TouchActivityCount(void)
{
    return service_gui_touch_activity_count;
}

/**
 * @brief 从主界面平滑淡出切回 Lock 待机屏（保持 Main 逻辑页状态与播放不中断）。
 * @retval SERVICE_OK 已发起淡出回 Lock，或当前本就处于 Lock 屏 / 向 Lock 过渡中（幂等，绝不触发解锁）。
 * @retval SERVICE_NOT_READY GUI 尚未完成初始化或 Screen 句柄未创建。
 * @retval SERVICE_BUSY 启动视觉序列尚未结束，或存在其他在途切屏动画（如 Lock -> Main 解锁淡出），拒绝重入 lv_scr_load_anim。
 * @note 只能由 GUI Task 调用；auto_del 为 false，复用 Lock 呼吸动画随屏幕加载/卸载启停的生命周期。
 */
Service_StatusTypeDef Service_GUI_LockScreen(void)
{
    const Service_GUI_ViewTypeDef *view = service_gui_view_get();
    lv_obj_t *to_load;

    if (!service_gui_ready || (service_gui_display == NULL) ||
        (view->lock == NULL) || (view->main.screen == NULL))
    {
        return SERVICE_NOT_READY;
    }

    if (service_gui_boot_is_active())
    {
        return SERVICE_BUSY;
    }

    to_load = service_gui_display->scr_to_load;
    if (to_load == view->lock)
    {
        /* 已处于回 Lock 的淡出过渡中，幂等返回且绝不重入 lv_scr_load_anim。 */
        return SERVICE_OK;
    }

    if (to_load != NULL)
    {
        /* 存在其他切屏动画在途（如 Lock -> Main 0..900 ms 解锁延迟/淡出）：
         * LVGL 8.3 重入 lv_scr_load_anim 会误清 scr_to_load 触发空指针崩溃，返回 BUSY 由上层重试。 */
        return SERVICE_BUSY;
    }

    if (lv_scr_act() == view->lock)
    {
        return SERVICE_OK;
    }

    lv_scr_load_anim(
        view->lock,
        LV_SCR_LOAD_ANIM_FADE_OUT,
        SERVICE_GUI_LOCK_FADE_MS,
        0U,
        false);
    return SERVICE_OK;
}
