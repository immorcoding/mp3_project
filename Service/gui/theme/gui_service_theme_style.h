/**
  ******************************************************************************
  * @file    gui_service_theme_style.h
  * @brief   GUI 调色板的共享 LVGL style 与 Screen 外观副作用。
  *
  * @details
  *          每个系统颜色属性与角色共享一个单色样式。另有固定的插画纸面与文字样式。
  *          view/ 与 main/queue 用本头把角色挂到对象上；Opa 等其他属性仍写在对象上。
  *          切外观时只刷新这些 style 的颜色并通知 LVGL，不扫对象改 style。
  *          APP 不得包含本文件。
  ******************************************************************************
  */

#ifndef GUI_SERVICE_THEME_STYLE_H
#define GUI_SERVICE_THEME_STYLE_H

#include "Service/gui/theme/gui_service_theme.h"
#include "Service/gui/view/gui_service_view.h"

#include "lvgl.h"

/** @brief 共享 style 承载的颜色属性。 */
typedef enum
{
    SERVICE_GUI_THEME_TEXT = 0U,  /**< text_color。 */
    SERVICE_GUI_THEME_BG,         /**< bg_color。 */
    SERVICE_GUI_THEME_BORDER,     /**< border_color。 */
    SERVICE_GUI_THEME_OUTLINE,    /**< outline_color。 */
    SERVICE_GUI_THEME_ARC,        /**< arc_color。 */
    SERVICE_GUI_THEME_PROP_COUNT  /**< 属性数量，不是属性。 */
} Service_GUI_ThemePropTypeDef;

/** @brief 图书封面是固定配色的内容图，纸色与书名由封面对象共享并向子标签继承。 */
typedef struct
{
    lv_style_t style;
    lv_color_t paper;
    lv_color_t ink;
    lv_color_t sun;
    lv_color_t mid;
    lv_color_t deep;
} Service_GUI_ThemeCoverTypeDef;

Service_GUI_ThemeCoverTypeDef *service_gui_theme_cover(uint32_t seed);

void service_gui_theme_style_init(void);
void service_gui_theme_style_add(lv_obj_t *obj,
                                 Service_GUI_ThemePropTypeDef prop,
                                 Service_GUI_ThemeRoleTypeDef role,
                                 lv_style_selector_t selector);
void service_gui_theme_style_replace(lv_obj_t *obj,
                                     Service_GUI_ThemePropTypeDef prop,
                                     Service_GUI_ThemeRoleTypeDef role,
                                     lv_style_selector_t selector);
void service_gui_theme_style_apply(const Service_GUI_ViewTypeDef *view);

#endif /* GUI_SERVICE_THEME_STYLE_H */
