/**
  ******************************************************************************
  * @file    gui_settings.h
  * @brief   设置应用的 GUI 分区：处理 Settings 页点按输入、外观即时切换与音量调节。
  *
  * @details
  *          由 GUI Task 经应用注册表调用 gui_settings_init() / gui_settings_step()；
  *          不阻塞、不碰文件接口、不使用 LVGL。模拟器键盘 T 键经
  *          gui_settings_toggle_appearance() 复用同一份外观真值。
  ******************************************************************************
  */

#ifndef GUI_SETTINGS_H
#define GUI_SETTINGS_H

#include "Service/gui/gui_service.h"

void gui_settings_init(void);
void gui_settings_step(const Service_GUI_InputTypeDef *input);
Service_StatusTypeDef gui_settings_toggle_appearance(void);

#endif /* GUI_SETTINGS_H */
