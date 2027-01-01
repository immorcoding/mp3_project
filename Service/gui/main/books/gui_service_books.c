/**
 * @file gui_service_books.c
 * @brief Books 页的显示、输入和长按提示，仅由 GUI 任务访问。
 */
#include "Service/gui/main/books/gui_service_books.h"
#include "Service/gui/gui_service_input.h"
#include "Service/gui/gui_service_config.h"
#include "Service/gui/font/gui_service_font.h"
#include "Service/gui/view/gui_service_view.h"

#include <string.h>

static uint16_t visible_count;
static lv_point_t press_origin;
static bool dragged;

/**
 * @brief 短按向应用交付书架下标。长按借用同一个提示框，松手或手势取消时收起。
 * @param[in] event 封面事件，用户数据为书架内下标。
 */
void service_gui_books_event(lv_event_t *event)
{
    uint16_t index = (uint16_t)(uintptr_t)lv_event_get_user_data(event);
    if (index >= visible_count)
    {
        return;
    }
    const Service_GUI_ViewBooksTypeDef *books = &service_gui_view_get()->books;
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_DRAW_MAIN)
    {
        service_gui_book_cover_draw(event, index);
    }
    else if (code == LV_EVENT_PRESSED)
    {
        lv_indev_get_point(lv_event_get_indev(event), &press_origin);
        dragged = false;
    }
    else if ((code == LV_EVENT_PRESSING) && !dragged)
    {
        /* 不满一屏时没有可滚动对象，纵向拖动仍可能收到 LVGL 的 SHORT_CLICKED。 */
        lv_point_t point;
        lv_indev_get_point(lv_event_get_indev(event), &point);
        dragged = (LV_ABS(point.x - press_origin.x) >= LV_INDEV_DEF_SCROLL_LIMIT) ||
                  (LV_ABS(point.y - press_origin.y) >= LV_INDEV_DEF_SCROLL_LIMIT);
        if (dragged)
        {
            lv_obj_add_flag(books->name_tip, LV_OBJ_FLAG_HIDDEN);
        }
    }
    else if ((code == LV_EVENT_SHORT_CLICKED) && !dragged)
    {
        service_gui_input_post(SERVICE_GUI_INPUT_BOOK_SELECT, index);
    }
    else if ((code == LV_EVENT_LONG_PRESSED) && !dragged)
    {
        /* DOT 会在原字符串中写入省略号，换模式让 LVGL 先还原，再拷贝全名。 */
        lv_obj_t *title = books->title[index];
        lv_label_set_long_mode(title, LV_LABEL_LONG_CLIP);
        lv_label_set_text(books->name_tip, lv_label_get_text(title));
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);

        lv_area_t bounds;
        lv_obj_get_coords(books->cover[index], &bounds);
        bool above = lv_area_get_height(&bounds) / 2 + bounds.y1 > (int)SERVICE_GUI_HEIGHT / 2;
        lv_obj_t *tip = books->name_tip;
        lv_obj_clear_flag(tip, LV_OBJ_FLAG_HIDDEN);
        lv_obj_update_layout(tip);
        /* 短提示放在手指对侧，接近路径长度上限时允许借用标题区域。 */
        if (lv_obj_get_height(tip) > lv_obj_get_height(books->grid) - 12)
        {
            lv_obj_center(tip);
        }
        else
        {
            lv_obj_align(tip, above ? LV_ALIGN_TOP_MID : LV_ALIGN_BOTTOM_MID, 0, above ? 38 : -8);
        }
    }
    else if ((code == LV_EVENT_RELEASED) || (code == LV_EVENT_PRESS_LOST))
    {
        lv_obj_add_flag(books->name_tip, LV_OBJ_FLAG_HIDDEN);
    }
}

/**
 * @brief 短标题单行居中，刚过一行的书名适当收窄，避免五字中文只剩一字另起一行。
 * @param[in,out] title 封面标题标签。
 * @param[in] text 未截短的文件主名。
 */
static void books_set_title(lv_obj_t *title, const char *text)
{
    const lv_font_t *font = lv_obj_get_style_text_font(title, LV_PART_MAIN);
    lv_coord_t width = lv_txt_get_width(text, strlen(text), font, 0, LV_TEXT_FLAG_NONE);
    lv_coord_t wrap = SERVICE_GUI_BOOKS_TITLE_WIDTH;
    if ((width > wrap) && (width <= SERVICE_GUI_BOOKS_WIDTH))
    {
        lv_point_t size;
        lv_txt_get_size(&size, text, font, 0, 0, 40, LV_TEXT_FLAG_NONE);
        if (size.y <= 2 * lv_font_get_line_height(font))
        {
            wrap = 40;
        }
    }
    lv_obj_set_width(title, wrap);
    lv_obj_set_y(title, (width <= wrap) ? 11 : 3);
    lv_label_set_text(title, text);
}

/**
 * @brief 同步应用整架显示数据。换卡取消原有命中，滚回顶部，LVGL 拷贝文字。
 * @param[in] items 显示项，空架可为 NULL。
 * @param[in] count 书籍数量。
 * @param[in] summary 标题行右侧计数或超额提示。
 * @param[in] message 空状态、错误或扫描中提示，有书时传空字符串。
 * @return OK、控件未创建或输入无效。
 */
Service_StatusTypeDef Service_GUI_BooksApply(const Service_GUI_BookTypeDef *items,
                                            uint16_t count, const char *summary, const char *message)
{
    const Service_GUI_ViewBooksTypeDef *books = &service_gui_view_get()->books;
    if (books->grid == NULL)
    {
        return SERVICE_NOT_READY;
    }
    if ((summary == NULL) || (message == NULL) || (count > SERVICE_GUI_BOOKS_MAX) ||
        ((count != 0U) && (items == NULL)))
    {
        return SERVICE_INVALID_PARAM;
    }
    for (uint16_t i = 0U; i < count; ++i)
    {
        if ((items[i].Title == NULL) || (items[i].Folder == NULL))
        {
            return SERVICE_INVALID_PARAM;
        }
    }
    lv_obj_add_flag(books->name_tip, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(books->summary, summary);
    lv_label_set_text(books->message, message);
    for (uint16_t i = 0U; (i < visible_count) || (i < count); ++i)
    {
        if (lv_obj_has_state(books->cover[i], LV_STATE_PRESSED))
        {
            /* 仅重置命中会让仍按着的手指在下次采样时重新按下新封面。 */
            lv_indev_t *indev = NULL;
            while ((indev = lv_indev_get_next(indev)) != NULL)
            {
                if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER)
                {
                    lv_indev_wait_release(indev);
                }
            }
        }
        lv_obj_clear_state(books->cover[i], LV_STATE_CHECKED | LV_STATE_PRESSED);
        lv_obj_clear_state(books->caption[i], LV_STATE_CHECKED);
        if (i < count)
        {
            service_gui_book_cover_apply(books->cover[i], i, items[i].Title);
            books_set_title(books->title[i], items[i].Title);
            lv_label_set_text(books->caption[i], items[i].Folder);
            lv_obj_clear_flag(books->cover[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(books->caption[i], LV_OBJ_FLAG_HIDDEN);
        }
        else
        {
            lv_obj_add_flag(books->cover[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(books->caption[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    visible_count = count;
    lv_obj_scroll_to_y(books->grid, 0, LV_ANIM_OFF);
    return SERVICE_OK;
}

/**
 * @brief GUI 同步复制保存提示；切换书架和阅读层不会丢掉刚刚出现的错误。
 * @param[in] message 英文短提示，传空指针收起。
 * @return 界面尚未建立时返回未就绪。
 */
Service_StatusTypeDef Service_GUI_ReadingNotice(const char *message)
{
    const Service_GUI_ViewBooksTypeDef *books = &service_gui_view_get()->books;
    for (unsigned i = 0; i < 2; ++i)
    {
        lv_obj_t *tip = books->save_tip[i];
        if (tip == NULL)
        {
            return SERVICE_NOT_READY;
        }
        if (message == NULL)
        {
            lv_obj_add_flag(tip, LV_OBJ_FLAG_HIDDEN);
        }
        else
        {
            lv_label_set_text(tip, message);
            lv_obj_clear_flag(tip, LV_OBJ_FLAG_HIDDEN);
        }
    }
    return SERVICE_OK;
}
