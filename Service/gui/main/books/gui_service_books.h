/**
 * @file gui_service_books.h
 * @brief Books 控件交互，仅在 GUI 任务内向输入单槽投递选书。
 */
#ifndef GUI_SERVICE_BOOKS_H
#define GUI_SERVICE_BOOKS_H

#include "lvgl.h"

void service_gui_books_click(lv_event_t *event);

#endif /* GUI_SERVICE_BOOKS_H */
