/**
  ******************************************************************************
  * @file    gui_service_main_settings.h
  * @brief   Settings 页私有行为子模块：事件绑定与控件状态刷新（Service/gui 内部使用）。
  ******************************************************************************
  */

#ifndef GUI_SERVICE_MAIN_SETTINGS_H
#define GUI_SERVICE_MAIN_SETTINGS_H

#include "Service/gui/gui_service.h"

Service_StatusTypeDef service_gui_main_settings_prepare(void);
Service_StatusTypeDef service_gui_main_settings_apply(
    const Service_GUI_SettingsStateTypeDef *state);
Service_StatusTypeDef service_gui_main_settings_apply_about(
    const Service_GUI_SettingsAboutTypeDef *about);

#endif /* GUI_SERVICE_MAIN_SETTINGS_H */
