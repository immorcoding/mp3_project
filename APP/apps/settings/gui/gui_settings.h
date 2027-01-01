/**
  ******************************************************************************
  * @file    gui_settings.h
  * @brief   设置应用的 GUI 分区：Settings 页交互、持久化异步追平、自动锁屏、三键分发与 About 同步。
  *
  * @details
  *          由 GUI Task 经应用注册表调用 gui_settings_init() / gui_settings_step()；
  *          不阻塞、不碰文件接口、不使用 LVGL。负责外观即时切换与 Boot 忙重试、
  *          音量/自动锁屏/三键绑定停稳合并日志与离页冲刷、切屏忙挂起回锁重试、
  *          锁屏盲操分发及 About 卡片状态同步；模拟器键盘 T 键经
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
