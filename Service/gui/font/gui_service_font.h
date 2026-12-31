/**
  ******************************************************************************
  * @file    gui_service_font.h
  * @brief   GUI Service 私有的曲目与阅读字体子模块：启动时解码可选 FONT 资源，否则回退 Montserrat。
  *          唱盘页曲名与 Queue 曲名、歌手都取 service_gui_font_track_text()（GUI-24）。
  ******************************************************************************
  */

#ifndef GUI_SERVICE_FONT_H
#define GUI_SERVICE_FONT_H

#include "lvgl.h"

void service_gui_font_init(void);
const lv_font_t *service_gui_font_track_text(void);

/** @brief 同步换绑所有正文控件；不得在回调中重入选择函数。 */
typedef void (*Service_GUI_FontBind_Callback_t)(const lv_font_t *font, void *context);

uint8_t service_gui_font_reader_select(uint8_t pixels, Service_GUI_FontBind_Callback_t bind, void *context);
const lv_font_t *service_gui_font_reader(void);

#endif /* GUI_SERVICE_FONT_H */
