/**
 * @file gui_service_books.h
 * @brief Books 控件交互，仅在 GUI 任务内向输入单槽投递选书。
 */
#ifndef GUI_SERVICE_BOOKS_H
#define GUI_SERVICE_BOOKS_H

#include "lvgl.h"

void service_gui_books_event(lv_event_t *event);
void service_gui_book_cover_apply(lv_obj_t *cover, uint16_t index, const char *title);
void service_gui_book_cover_draw(lv_event_t *event, uint16_t index);

#endif /* GUI_SERVICE_BOOKS_H */
