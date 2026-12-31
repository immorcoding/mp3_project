/**
 * @file gui_service_reader.c
 * @brief GUI 任务内的正文显示与阅读输入，不访问文件。
 */
#include "Service/gui/main/books/gui_service_books.h"
#include "Service/gui/font/gui_service_font.h"
#include "Service/gui/gui_service_config.h"
#include "Service/gui/gui_service_input.h"
#include "Service/gui/view/gui_service_view.h"

/**
 * @brief 同时开合阅读工具与导航，不改变正文尺寸、排版或位置。
 * @param[in] show 仅在可读正文上打开工具。
 */
static void reader_tools(bool show)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    if (show)
    {
        lv_obj_clear_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(reader->menu, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        lv_obj_add_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(reader->menu, LV_OBJ_FLAG_HIDDEN);
    }
}

/**
 * @brief 同一次触摸只在 RELEASED 判定一次，忽略 LVGL 额外产生的 GESTURE 和 SHORT_CLICKED。
 * @param[in] event 由按下时命中的阅读层、菜单或按钮接收。
 */
void service_gui_reader_event(lv_event_t *event)
{
    static lv_point_t start;
    static bool moved;
    static bool held;
    static lv_obj_t *pressed;
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    lv_event_code_t code = lv_event_get_code(event);
    lv_obj_t *target = lv_event_get_target(event);
    if (code == LV_EVENT_PRESSED)
    {
        pressed = target;
        lv_indev_get_point(lv_event_get_indev(event), &start);
        moved = false;
        held = false;
    }
    else if (code == LV_EVENT_PRESS_LOST)
    {
        pressed = NULL;
    }
    else if (code == LV_EVENT_LONG_PRESSED)
    {
        held = true;
    }
    else if (((code == LV_EVENT_PRESSING) || (code == LV_EVENT_RELEASED)) && (pressed == target))
    {
        lv_point_t point;
        lv_indev_get_point(lv_event_get_indev(event), &point);
        int dx = point.x - start.x;
        int dy = point.y - start.y;
        moved |= (LV_ABS(dx) >= LV_INDEV_DEF_SCROLL_LIMIT) || (LV_ABS(dy) >= LV_INDEV_DEF_SCROLL_LIMIT);
        if (code != LV_EVENT_RELEASED)
        {
            return;
        }
        pressed = NULL;
        if (moved)
        {
            if ((target == reader->surface) && lv_obj_has_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN) &&
                (LV_ABS(dx) >= LV_INDEV_DEF_GESTURE_LIMIT) && (LV_ABS(dx) > LV_ABS(dy)))
            {
                service_gui_input_post(dx < 0 ? SERVICE_GUI_INPUT_BOOK_NEXT : SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0U);
            }
        }
        else if (!held && (target == reader->back))
        {
            service_gui_input_post(SERVICE_GUI_INPUT_BOOK_BACK, 0U);
        }
        else if (!held && lv_obj_has_flag(reader->notice, LV_OBJ_FLAG_HIDDEN))
        {
            if (!lv_obj_has_flag(reader->menu, LV_OBJ_FLAG_HIDDEN))
            {
                reader_tools(false);
            }
            else if (target == reader->surface)
            {
                if (start.x < (int)SERVICE_GUI_WIDTH * 3 / 10)
                {
                    service_gui_input_post(SERVICE_GUI_INPUT_BOOK_PREVIOUS, 0U);
                }
                else if (start.x >= (int)SERVICE_GUI_WIDTH * 7 / 10)
                {
                    service_gui_input_post(SERVICE_GUI_INPUT_BOOK_NEXT, 0U);
                }
                else
                {
                    reader_tools(true);
                }
            }
        }
    }
}

/**
 * @brief 用与标签相同的行距只计完整行。
 * @param[in] font 当前字体。
 * @return 一屏可容纳的行数。
 */
static uint16_t reader_rows(const lv_font_t *font)
{
    int pitch = font->line_height + SERVICE_GUI_READER_LINE_GAP;
    return (SERVICE_GUI_READER_HEIGHT - 2 * SERVICE_GUI_READER_PADDING + SERVICE_GUI_READER_LINE_GAP) / pitch;
}

/**
 * @brief 在复用字体解码区前解绑，构建后再绑。限定正文高度以免显示不完整的末行。
 * @param[in] font 当前可用的常驻字体或刚解码好的阅读字体。
 * @param[in,out] context 正文标签。章名同步切换，避免复用后留有旧字库引用。
 */
static void reader_bind(const lv_font_t *font, void *context)
{
    lv_obj_t *body = context;
    int pitch = font->line_height + SERVICE_GUI_READER_LINE_GAP;
    int rows = reader_rows(font);
    lv_obj_set_style_text_font(service_gui_view_get()->reader.heading, font, LV_PART_MAIN);
    lv_obj_set_style_text_font(body, font, LV_PART_MAIN);
    lv_obj_set_height(body, rows * pitch - SERVICE_GUI_READER_LINE_GAP);
}

/**
 * @brief 仅在 GUI 排版期间按标签实际字体度量，含字偶距和缺字占位。
 * @param[in] cp 要画的字符。
 * @param[in] next 下一字符或行尾零值。
 * @return 对应像素前进量。
 */
static uint16_t reader_advance(uint32_t cp, uint32_t next)
{
    return lv_font_get_glyph_width(service_gui_font_reader(), cp, next);
}

/**
 * @brief 选取并绑定可用字号，只在 GUI 任务调用，不访问外部存储。
 * @param[out] metrics 当前阅读字体的可用像素、行数与量宽函数，失败不可用。
 * @return 成功、参数错误、控件或可选字体不可用。
 */
Service_StatusTypeDef Service_GUI_ReaderMeasure(Service_GUI_ReaderMetricsTypeDef *metrics)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    if (metrics == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }
    if ((reader->body == NULL) || (service_gui_font_reader_select(SERVICE_GUI_READER_DEFAULT,
        reader_bind, reader->body) == 0U))
    {
        return SERVICE_NOT_READY;
    }
    metrics->Width = SERVICE_GUI_READER_WIDTH;
    metrics->Rows = reader_rows(service_gui_font_reader());
    metrics->Advance = reader_advance;
    return SERVICE_OK;
}

/**
 * @brief 使用原状态栏，颜色由共享样式给出，保留时间和电量的更新路径。
 * @param[in] reading 阅读时用纸色和墨色，回书架恢复原外观。
 */
static void reader_status(bool reading)
{
    const Service_GUI_ViewStatusTypeDef *status = &service_gui_view_get()->main.status;
    lv_obj_t *objects[] = {status->bar, status->time, status->date, status->battery, status->charge};
    for (size_t i = 0U; i < sizeof(objects) / sizeof(objects[0]); ++i)
    {
        if (reading)
        {
            lv_obj_add_state(objects[i], LV_STATE_USER_1);
        }
        else
        {
            lv_obj_clear_state(objects[i], LV_STATE_USER_1);
        }
    }
}

/**
 * @brief GUI 任务同步切换阅读状态，提示和返回按钮不依赖正文字体。只从 SDRAM 选择字体。
 * @param[in] state 当前阅读状态。
 * @param[in] body 打开时为菜单书名，正文为已断行的完整 UTF-8 串，LVGL 复制。其他状态允许 NULL。
 * @return 控件未就绪或参数非法时返回对应错误。缺字体时正常显示可退出提示。
 */
Service_StatusTypeDef Service_GUI_ReaderApply(Service_GUI_ReaderStateTypeDef state, const char *body)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    if (reader->surface == NULL)
    {
        return SERVICE_NOT_READY;
    }
    if (!lv_obj_has_flag(reader->heading, LV_OBJ_FLAG_HIDDEN))
    {
        lv_obj_add_flag(reader->heading, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(reader->body, SERVICE_GUI_READER_PADDING);
    }
    const char *notice;
    switch (state)
    {
        case SERVICE_GUI_READER_CLOSED:
            reader_status(false);
            lv_obj_add_flag(reader->surface, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(reader->body, "");
            return SERVICE_OK;
        case SERVICE_GUI_READER_OPENING:
            lv_label_set_text(reader->book_title, body == NULL ? "" : body);
            notice = "Opening...";
            break;
        case SERVICE_GUI_READER_EMPTY:
            notice = "This book is empty";
            break;
        case SERVICE_GUI_READER_NO_FONT:
            notice = "Reading font unavailable";
            break;
        case SERVICE_GUI_READER_ERROR:
            notice = "Can't read this book";
            break;
        case SERVICE_GUI_READER_TEXT:
            if (body == NULL)
            {
                return SERVICE_INVALID_PARAM;
            }
            notice = service_gui_font_reader() == NULL ? "Reading font unavailable" : NULL;
            break;
        default:
            return SERVICE_INVALID_PARAM;
    }
    if (notice != NULL)
    {
        lv_obj_add_flag(reader->menu, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(reader->body, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(reader->notice, notice);
        lv_obj_clear_flag(reader->notice, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        if (!lv_obj_has_flag(reader->notice, LV_OBJ_FLAG_HIDDEN))
        {
            lv_obj_add_flag(reader->notice, LV_OBJ_FLAG_HIDDEN);
            reader_tools(false);
        }
        lv_label_set_text(reader->body, body);
        lv_obj_clear_flag(reader->body, LV_OBJ_FLAG_HIDDEN);
    }
    reader_status(true);
    lv_obj_clear_flag(reader->surface, LV_OBJ_FLAG_HIDDEN);
    return SERVICE_OK;
}

/**
 * @brief 仅 GUI 任务调用。章名与正文同步完成，正文下移完整标题的行距，二者均由 LVGL 复制。
 * @param[in] title 已按正文度量显式断行的 UTF-8 标题。
 * @param[in] rows 标题实际行数，至少留一行排正文。
 * @param[in] body 标题下的已排正文，可为空串。
 * @return 参数无效、字体未就绪或画面已提交。
 */
Service_StatusTypeDef Service_GUI_ReaderOpening(const char *title, uint16_t rows, const char *body)
{
    const lv_font_t *font = service_gui_font_reader();
    if (font == NULL)
    {
        return SERVICE_NOT_READY;
    }
    if ((title == NULL) || (rows == 0U) || (rows >= reader_rows(font)))
    {
        return SERVICE_INVALID_PARAM;
    }
    Service_StatusTypeDef status = Service_GUI_ReaderApply(SERVICE_GUI_READER_TEXT, body);
    if (status == SERVICE_OK)
    {
        const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
        int offset = rows * (font->line_height + SERVICE_GUI_READER_LINE_GAP);
        lv_label_set_text(reader->heading, title);
        lv_obj_set_height(reader->heading, offset - SERVICE_GUI_READER_LINE_GAP);
        lv_obj_clear_flag(reader->heading, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(reader->body, SERVICE_GUI_READER_PADDING + offset);
    }
    return status;
}
