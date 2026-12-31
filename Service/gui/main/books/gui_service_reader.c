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
 * @brief 非滚动层也可能收到拖动后的 SHORT_CLICKED，拖动超过门限后忽略本次短按。
 * @param[in] event 阅读层或返回按钮事件。
 */
void service_gui_reader_event(lv_event_t *event)
{
    static lv_point_t start;
    static bool moved;
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED)
    {
        lv_indev_get_point(lv_event_get_indev(event), &start);
        moved = false;
    }
    else if (code == LV_EVENT_PRESSING)
    {
        lv_point_t point;
        lv_indev_get_point(lv_event_get_indev(event), &point);
        moved |= (LV_ABS(point.x - start.x) >= LV_INDEV_DEF_SCROLL_LIMIT) ||
                 (LV_ABS(point.y - start.y) >= LV_INDEV_DEF_SCROLL_LIMIT);
    }
    else if ((code == LV_EVENT_SHORT_CLICKED) && !moved)
    {
        if (lv_event_get_target(event) == reader->back)
        {
            service_gui_input_post(SERVICE_GUI_INPUT_BOOK_BACK, 0U);
        }
        else if (lv_obj_has_flag(reader->notice, LV_OBJ_FLAG_HIDDEN))
        {
            if (!lv_obj_has_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN))
            {
                lv_obj_add_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN);
            }
            else if ((start.x >= (int)SERVICE_GUI_WIDTH * 3 / 10) && (start.x < (int)SERVICE_GUI_WIDTH * 7 / 10))
            {
                lv_obj_clear_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
}

/**
 * @brief 在复用字体解码区前解绑，构建后再绑。限定正文高度以免显示不完整的末行。
 * @param[in] font 当前可用的常驻字体或刚解码好的阅读字体。
 * @param[in,out] context 唯一的正文标签。
 */
static void reader_bind(const lv_font_t *font, void *context)
{
    lv_obj_t *body = context;
    int pitch = font->line_height + SERVICE_GUI_READER_LINE_GAP;
    int rows = (SERVICE_GUI_READER_HEIGHT - 2 * SERVICE_GUI_READER_PADDING + SERVICE_GUI_READER_LINE_GAP) / pitch;
    lv_obj_set_style_text_font(body, font, LV_PART_MAIN);
    lv_obj_set_height(body, rows * pitch - SERVICE_GUI_READER_LINE_GAP);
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
 * @param[in] body 正文为完整 UTF-8 串，LVGL 复制。其他状态允许 NULL。
 * @return 控件未就绪或参数非法时返回对应错误。缺字体时正常显示可退出提示。
 */
Service_StatusTypeDef Service_GUI_ReaderApply(Service_GUI_ReaderStateTypeDef state, const char *body)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    if (reader->surface == NULL)
    {
        return SERVICE_NOT_READY;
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
            notice = "Opening...";
            break;
        case SERVICE_GUI_READER_EMPTY:
            notice = "This book is empty";
            break;
        case SERVICE_GUI_READER_ERROR:
            notice = "Can't read this book";
            break;
        case SERVICE_GUI_READER_TEXT:
            if (body == NULL)
            {
                return SERVICE_INVALID_PARAM;
            }
            notice = service_gui_font_reader_select(SERVICE_GUI_READER_DEFAULT, reader_bind, reader->body) == 0U ?
                "Reading font unavailable" : NULL;
            break;
        default:
            return SERVICE_INVALID_PARAM;
    }
    if (notice != NULL)
    {
        lv_obj_add_flag(reader->body, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(reader->notice, notice);
        lv_obj_clear_flag(reader->notice, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        lv_obj_add_flag(reader->notice, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(reader->body, body);
        lv_obj_clear_flag(reader->body, LV_OBJ_FLAG_HIDDEN);
    }
    reader_status(true);
    lv_obj_clear_flag(reader->surface, LV_OBJ_FLAG_HIDDEN);
    return SERVICE_OK;
}
