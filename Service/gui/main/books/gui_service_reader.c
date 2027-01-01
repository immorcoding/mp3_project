/**
 * @file gui_service_reader.c
 * @brief GUI 任务内的正文显示与阅读输入，不访问文件。
 */
#include "Service/gui/main/books/gui_service_books.h"
#include "Service/gui/font/gui_service_font.h"
#include "Service/gui/gui_service_config.h"
#include "Service/gui/gui_service_input.h"
#include "Service/gui/view/gui_service_view.h"
#include "Service/gui/theme/gui_service_theme_style.h"

static uint8_t reader_pixels;
static Service_GUI_ReaderNavigationTypeDef navigation;
static int32_t list_offset;
static lv_obj_t *pressed;

/**
 * @brief 保持对象原位，只调整可见性。
 * @param[in] obj 常驻阅读控件。
 * @param[in] show 是否显示。
 */
static void reader_show(lv_obj_t *obj, bool show)
{
    if (show)
    {
        lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

/**
 * @brief 计算垂直滚动上界。长目录使用 32 位逻辑坐标，LVGL 仅接收屏内坐标。
 * @return 最末项底边恰好可见时的滚动距离。
 */
static int32_t list_end(void)
{
    return LV_MAX(0, (int32_t)navigation.Count - SERVICE_GUI_READER_LIST_ROWS) * SERVICE_GUI_READER_LIST_ROW;
}

/**
 * @brief 复用可见目录行，拖动中也只替换窗口内的标题。
 * @param[in] position 相对整份目录的纵向像素位置。
 */
static void reader_list(int32_t position)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    const int row = SERVICE_GUI_READER_LIST_ROW;
    int32_t end = list_end();
    int32_t offset = LV_CLAMP(0, position, end);
    bool update = offset / row != list_offset / row || list_offset < 0;
    list_offset = offset;
    for (int i = 0; i <= SERVICE_GUI_READER_LIST_ROWS; ++i)
    {
        lv_obj_t *item = reader->items[i];
        uint16_t chapter = offset / row + i + 1;
        if (update)
        {
            reader_show(item, chapter <= navigation.Count);
            if (chapter <= navigation.Count)
            {
                lv_label_set_text(item, navigation.Title(chapter));
                if (chapter == navigation.Current)
                {
                    lv_obj_add_state(item, LV_STATE_CHECKED);
                }
                else
                {
                    lv_obj_clear_state(item, LV_STATE_CHECKED);
                }
            }
        }
        lv_obj_set_y(item, i * row - offset % row);
    }
    reader_show(reader->thumb, end > 0);
    if (end)
    {
        int travel = row * SERVICE_GUI_READER_LIST_ROWS - 24;
        lv_obj_set_y(reader->thumb, offset * travel / end);
    }
}

/**
 * @brief 拖动时预览目标章，松手才提交。切换目录或字体不保留正文解码区引用。
 * @param[in] i 零为菜单，一为无章目录。
 * @param[in] progress 全书千分比。
 * @param[in] current 当前或预览的章号。
 */
static void reader_preview(unsigned i, uint16_t progress, uint16_t current)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    const char *title = current ? navigation.Title(current) : navigation.Status ? navigation.Status : "Preface";
    lv_label_set_text(reader->chapter[i], title);
    if (navigation.Single)
    {
        lv_label_set_text(reader->progress[i], "One page");
    }
    else
    {
        lv_label_set_text_fmt(reader->progress[i], "%u.%u%%", progress / 10U, progress % 10U);
    }
}

/**
 * @brief 只有正在显示的工具才更新标签，未松开的滑块不被异步结果复位。
 */
static void reader_refresh(void)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    unsigned i = !lv_obj_has_flag(reader->directory, LV_OBJ_FLAG_HIDDEN);
    if (!i && lv_obj_has_flag(reader->menu, LV_OBJ_FLAG_HIDDEN))
    {
        return;
    }
    /* 仍由按钮吸收触摸。LV_STATE_DISABLED 会使面板收到点按而意外关闭菜单。 */
    bool before = navigation.Current > 1 || (navigation.Current && navigation.Preface);
    bool after = navigation.Current < navigation.Count;
    lv_obj_t *buttons[] = {reader->previous[i], reader->next[i]};
    for (unsigned j = 0; j < 2; ++j)
    {
        if (j ? after : before)
        {
            lv_obj_clear_state(buttons[j], LV_STATE_USER_1);
        }
        else
        {
            lv_obj_add_state(buttons[j], LV_STATE_USER_1);
        }
    }
    bool start = navigation.Current == 1 && navigation.Preface;
    lv_label_set_text(reader->previous[i], start ? LV_SYMBOL_LEFT " Start" : LV_SYMBOL_LEFT " Prev chapter");
    lv_label_set_text_fmt(reader->percent, "%u.%u%%", navigation.Progress / 10U, navigation.Progress % 10U);
    if (i)
    {
        bool show = navigation.Count != 0;
        reader_show(reader->list, show);
        reader_show(reader->empty, !show);
        reader_show(reader->total, show);
        reader_show(reader->chapter[i], !show);
        reader_show(reader->progress[i], !show);
        if (show)
        {
            reader_show(reader->slider[i], false);
            lv_label_set_text_fmt(reader->total, "%u", (unsigned)navigation.Count);
            list_offset = -1;
            reader_list(((int32_t)navigation.Current - 3) * SERVICE_GUI_READER_LIST_ROW);
            return;
        }
        lv_label_set_text(reader->empty, navigation.Single ? "Fits on one page" : "Drag the slider to jump");
    }
    reader_show(reader->slider[i], !navigation.Single);
    if (pressed != reader->slider[i])
    {
        lv_slider_set_value(reader->slider[i], navigation.Progress, LV_ANIM_OFF);
        reader_preview(i, navigation.Progress, navigation.Current);
    }
}

/**
 * @brief GUI 任务提交当前页的目录与进度。只复制回调和数值，回调在阅读层关闭时撤销。
 * @param[in] state 本次可见页的只读快照，标题由标签立即复制。
 * @return 非法目录或进度返回参数错误，正常更新返回成功。
 */
Service_StatusTypeDef Service_GUI_ReaderNavigation(const Service_GUI_ReaderNavigationTypeDef *state)
{
    if (!state || !state->At || !state->Title || (!state->Count && !state->Status) ||
        state->Current > state->Count || state->Progress > SERVICE_GUI_SEEK_SCALE)
    {
        return SERVICE_INVALID_PARAM;
    }
    navigation = *state;
    reader_refresh();
    return SERVICE_OK;
}


/**
 * @brief 展开或收起工具行上方的字号选项，只改变底部菜单的高度。
 * @param[in] show 展开时为真。
 */
static void reader_picker(bool show)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    if (show)
    {
        lv_obj_clear_flag(reader->picker, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        lv_obj_add_flag(reader->picker, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_height(reader->menu, SERVICE_GUI_READER_MENU_HEIGHT + (show ? SERVICE_GUI_READER_ROW_HEIGHT : 0));
}

/**
 * @brief 同时开合阅读工具与导航，不改变正文尺寸、排版或位置。
 * @param[in] show 仅在可读正文上打开工具。
 */
static void reader_tools(bool show)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    lv_obj_add_flag(reader->directory, LV_OBJ_FLAG_HIDDEN);
    if (show)
    {
        reader_picker(false);
        lv_obj_clear_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(reader->menu, LV_OBJ_FLAG_HIDDEN);
        reader_refresh();
    }
    else
    {
        lv_obj_add_flag(reader->navigation, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(reader->menu, LV_OBJ_FLAG_HIDDEN);
    }
}

/**
 * @brief 已拦截拖动后才处理菜单短按。字号选择保留菜单，允许继续比较。
 * @param[in] target 本次按下并松开的目标。
 */
static void reader_menu_tap(lv_obj_t *target)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    if (target == reader->chapters)
    {
        reader_tools(false);
        lv_obj_clear_flag(reader->directory, LV_OBJ_FLAG_HIDDEN);
        reader_refresh();
        return;
    }
    unsigned panel = !lv_obj_has_flag(reader->directory, LV_OBJ_FLAG_HIDDEN);
    if ((target == reader->previous[panel]) || (target == reader->next[panel]))
    {
        if (!lv_obj_has_state(target, LV_STATE_USER_1))
        {
            int delta = target == reader->previous[panel] ? -1 : 1;
            service_gui_input_post(SERVICE_GUI_INPUT_BOOK_CHAPTER, navigation.Current + delta);
            reader_tools(false);
        }
        return;
    }
    if (panel)
    {
        if (target == reader->return_reader)
        {
            reader_tools(false);
        }
        return;
    }
    if (target == reader->night)
    {
        service_gui_input_post(SERVICE_GUI_INPUT_BOOK_NIGHT, !service_gui_theme_reader_is_night());
        return;
    }
    if (target == reader->font)
    {
        reader_picker(lv_obj_has_flag(reader->picker, LV_OBJ_FLAG_HIDDEN));
        return;
    }
    for (unsigned i = 0; i < SERVICE_GUI_READER_SIZE_COUNT; ++i)
    {
        if (target == reader->sizes[i])
        {
            service_gui_input_post(SERVICE_GUI_INPUT_BOOK_SIZE, Service_GUI_ReaderPixels(i));
            return;
        }
    }
    reader_tools(false);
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
    static int32_t origin;
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    lv_event_code_t code = lv_event_get_code(event);
    lv_obj_t *target = lv_event_get_target(event);
    if ((target == reader->slider[0]) || (target == reader->slider[1]))
    {
        unsigned i = target == reader->slider[1];
        if (code == LV_EVENT_PRESSED)
        {
            pressed = target;
            service_gui_input_post(SERVICE_GUI_INPUT_BOOK_SEEK_PRESS, 0);
        }
        if (pressed != target || !navigation.At)
        {
            return;
        }
        if (code == LV_EVENT_PRESS_LOST)
        {
            pressed = NULL;
            reader_refresh();
        }
        else if (code == LV_EVENT_PRESSED || code == LV_EVENT_VALUE_CHANGED || code == LV_EVENT_RELEASED)
        {
            uint16_t value = lv_slider_get_value(target);
            if (code == LV_EVENT_RELEASED)
            {
                pressed = NULL;
                service_gui_input_post(SERVICE_GUI_INPUT_BOOK_SEEK, value);
                reader_tools(false);
            }
            else
            {
                reader_preview(i, value, navigation.At(value));
            }
        }
        return;
    }
    if (code == LV_EVENT_PRESSED)
    {
        pressed = target;
        origin = list_offset;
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
        if (target == reader->list)
        {
            int y = start.y - lv_obj_get_y(reader->list) - (SERVICE_GUI_HEIGHT - SERVICE_GUI_READER_HEIGHT);
            if (start.x >= 216 && list_end())
            {
                int height = SERVICE_GUI_READER_LIST_ROW * SERVICE_GUI_READER_LIST_ROWS;
                reader_list(LV_CLAMP(0, y + dy - 12, height - 24) * list_end() / (height - 24));
            }
            else if (moved)
            {
                reader_list(origin - dy);
            }
            else if (!held && code == LV_EVENT_RELEASED)
            {
                uint16_t chapter = (origin + y) / SERVICE_GUI_READER_LIST_ROW + 1;
                if (chapter <= navigation.Count)
                {
                    service_gui_input_post(SERVICE_GUI_INPUT_BOOK_CHAPTER, chapter);
                    reader_tools(false);
                }
            }
            if (code == LV_EVENT_RELEASED)
            {
                pressed = NULL;
            }
            return;
        }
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
            if (!lv_obj_has_flag(reader->menu, LV_OBJ_FLAG_HIDDEN) ||
                !lv_obj_has_flag(reader->directory, LV_OBJ_FLAG_HIDDEN))
            {
                reader_menu_tap(target);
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
 * @brief 四档行距依次为 4、5、6、7 像素，绘制和测量共享实际档位。
 * @return 已选阅读字体的行间距。
 */
static int reader_gap(void)
{
    return reader_pixels / 2 - 3;
}

/**
 * @brief 用与标签相同的行距只计完整行。
 * @param[in] font 当前字体。
 * @return 一屏可容纳的行数。
 */
static uint16_t reader_rows(const lv_font_t *font)
{
    return (SERVICE_GUI_READER_HEIGHT - 2 * SERVICE_GUI_READER_PADDING + reader_gap()) /
           (font->line_height + reader_gap());
}

/**
 * @brief 复用解码区前先同步解绑全部引用，构建完成或失败后按实际结果复原。
 * @param[in] font 独立常驻的曲名字体或完整阅读字体。
 * @param[in,out] context 正文标签，章名与正文共用字库。
 */
static void reader_bind(const lv_font_t *font, void *context)
{
    lv_obj_set_style_text_font(service_gui_view_get()->reader.heading, font, LV_PART_MAIN);
    lv_obj_set_style_text_font(context, font, LV_PART_MAIN);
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
 * @param[in,out] pixels 请求的字号，成功时返回实际可用字号，可能发生回退。
 * @param[out] metrics 当前阅读字体的可用像素、行数与量宽函数，失败不可用。
 * @return 成功、参数错误、控件或可选字体不可用。
 */
Service_StatusTypeDef Service_GUI_ReaderMeasure(uint8_t *pixels, Service_GUI_ReaderMetricsTypeDef *metrics)
{
    const Service_GUI_ViewReaderTypeDef *reader = &service_gui_view_get()->reader;
    if (!metrics || !pixels || !Service_GUI_ReaderSizeValid(*pixels))
    {
        return SERVICE_INVALID_PARAM;
    }
    if (!reader->body)
    {
        return SERVICE_NOT_READY;
    }
    uint8_t actual = service_gui_font_reader_select(*pixels, reader_bind, reader->body);
    if (!actual)
    {
        return SERVICE_NOT_READY;
    }
    if (actual != reader_pixels)
    {
        /* 新原文块可能跨帧才能到达。不要拿新字形绘制尚未重新断行的旧页。 */
        reader_pixels = actual;
        lv_obj_add_flag(reader->body, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(reader->heading, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(reader->body, SERVICE_GUI_READER_PADDING);
        lv_obj_set_style_text_line_space(reader->body, reader_gap(), LV_PART_MAIN);
        lv_obj_set_style_text_line_space(reader->heading, reader_gap(), LV_PART_MAIN);
        const lv_font_t *font = service_gui_font_reader();
        lv_obj_set_height(reader->body, reader_rows(font) * (font->line_height + reader_gap()) - reader_gap());
        lv_label_set_text_fmt(reader->font, "Font %u", (unsigned)actual);
        for (unsigned i = 0; i < SERVICE_GUI_READER_SIZE_COUNT; ++i)
        {
            if (actual == Service_GUI_ReaderPixels(i))
            {
                lv_obj_add_state(reader->sizes[i], LV_STATE_CHECKED);
            }
            else
            {
                lv_obj_clear_state(reader->sizes[i], LV_STATE_CHECKED);
            }
        }
    }
    *pixels = actual;
    metrics->Width = SERVICE_GUI_READER_WIDTH;
    metrics->Rows = reader_rows(service_gui_font_reader());
    metrics->Advance = reader_advance;
    return SERVICE_OK;
}

/**
 * @brief 仅 GUI 任务同步切换阅读配色，保留系统外观及当前排版。
 * @param[in] night 夜间为真，菜单显示下次点按的动作。
 * @return 控件未创建时返回未就绪。
 */
Service_StatusTypeDef Service_GUI_ReaderNight(bool night)
{
    const Service_GUI_ViewTypeDef *view = service_gui_view_get();
    if (!view->reader.night)
    {
        return SERVICE_NOT_READY;
    }
    if (night != service_gui_theme_reader_is_night())
    {
        service_gui_theme_reader_night(night);
        lv_label_set_text(view->reader.night, night ? "Day" : "Night");
        service_gui_theme_style_apply(view);
    }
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
    if (state != SERVICE_GUI_READER_TEXT)
    {
        pressed = NULL;
        navigation = (Service_GUI_ReaderNavigationTypeDef){0};
        reader_tools(false);
        reader_show(reader->chapters, false);
        reader_show(reader->percent, false);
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
        reader_show(reader->chapters, true);
        reader_show(reader->percent, true);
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
        int offset = rows * (font->line_height + reader_gap());
        lv_label_set_text(reader->heading, title);
        lv_obj_set_height(reader->heading, offset - reader_gap());
        lv_obj_clear_flag(reader->heading, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(reader->body, SERVICE_GUI_READER_PADDING + offset);
    }
    return status;
}
