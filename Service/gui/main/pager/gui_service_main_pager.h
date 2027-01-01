/**
  ******************************************************************************
  * @file    gui_service_main_pager.h
  * @brief   Main Screen 私有循环分页 Interface。
  ******************************************************************************
  */

#ifndef GUI_SERVICE_MAIN_PAGER_H
#define GUI_SERVICE_MAIN_PAGER_H

#include <stdbool.h>

#include "Service/service.h"

Service_StatusTypeDef service_gui_main_pager_prepare(void);
bool service_gui_main_pager_is_settings_active(void);

#endif /* GUI_SERVICE_MAIN_PAGER_H */
