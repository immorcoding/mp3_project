/**
  ******************************************************************************
  * @file    gui_service_theme_style.c
  * @brief   共享颜色 style 与 Screen 壁纸/Ground 外观。
  *
  * @details
  *          系统外观共 5 × 9 个只含一项颜色的 lv_style_t。对象按角色引用它们，因此切外观只需
  *          改这些 style 的颜色并调用 lv_obj_report_style_change()。Screen 根对象始终
  *          挂 Ground 背景色；有壁纸的外观把背景色打透明并显示壁纸，Solid 反之。
  ******************************************************************************
  */

#include "Service/gui/theme/gui_service_theme_style.h"

#include <stdbool.h>

static lv_style_t service_gui_theme_styles[SERVICE_GUI_THEME_PROP_COUNT][SERVICE_GUI_THEME_ROLE_COUNT];
static bool service_gui_theme_styles_ready;

/* 封面内容配色与系统外观无关，列依次为纸面、文字、日轮、中景、剪影。 */
static const uint32_t cover_colors[][5] = {
    {0x9CE0D8, 0x12384C, 0xFFE4A1, 0x438899, 0x144669},
    {0xF3B492, 0x582636, 0xFFF2CC, 0xBC6160, 0x66324C},
    {0xBFB5DF, 0x2F2459, 0xFFE3AE, 0x786AA6, 0x453871},
    {0xF1D5A6, 0x49311C, 0xEF8054, 0xB26D43, 0x613B35},
    {0x2E436A, 0xF8EDD1, 0xFFC478, 0x8DACC9, 0x152746},
    {0xAACBB1, 0x163C3A, 0xFFE399, 0x588679, 0x224745},
    {0xB5D7E9, 0x18304F, 0xFFF6DE, 0x5989AE, 0x214873},
    {0x34305E, 0xF5E3CF, 0xF29C82, 0x816BA1, 0x17183A},
    {0xDDAFAD, 0x41243E, 0xFFF0CE, 0xAD6578, 0x5D304C},
    {0xEFDCAC, 0x273E35, 0xF58C54, 0x6A9175, 0x294F45},
    {0xEFD8BA, 0x642E1B, 0xE85E36, 0xC67C52, 0x823B2D},
    {0xEDDFB3, 0x28392B, 0xEF8F4D, 0x7D9B72, 0x2E584A},
};
static Service_GUI_ThemeCoverTypeDef cover_styles[(sizeof(cover_colors) / sizeof(cover_colors[0]))];

/**
 * @brief 取出书名选定的封面调色板。只由 GUI 任务访问。
 * @param[in] seed 规范化文件名的散列。
 * @return 终生有效的共享样式与绘图颜色。
 */
Service_GUI_ThemeCoverTypeDef *service_gui_theme_cover(uint32_t seed)
{
    return &cover_styles[(seed >> 3) % (sizeof(cover_styles) / sizeof(cover_styles[0]))];
}

/**
 * @brief 按当前调色板写入一个共享 style 的颜色。
 * @param[in] prop 颜色属性。
 * @param[in] role 调色板角色。
 */
static void service_gui_theme_style_write(Service_GUI_ThemePropTypeDef prop, Service_GUI_ThemeRoleTypeDef role)
{
    lv_style_t *style = &service_gui_theme_styles[prop][role];
    const lv_color_t color = lv_color_hex(service_gui_theme_role_color(role));

    switch (prop)
    {
    case SERVICE_GUI_THEME_TEXT:
        lv_style_set_text_color(style, color);
        break;
    case SERVICE_GUI_THEME_BG:
        lv_style_set_bg_color(style, color);
        break;
    case SERVICE_GUI_THEME_BORDER:
        lv_style_set_border_color(style, color);
        break;
    case SERVICE_GUI_THEME_OUTLINE:
        lv_style_set_outline_color(style, color);
        break;
    case SERVICE_GUI_THEME_ARC:
        lv_style_set_arc_color(style, color);
        break;
    default:
        break;
    }
}

/**
 * @brief 按当前调色板写入全部共享 style 的颜色。
 */
static void service_gui_theme_style_write_all(void)
{
    uint32_t prop;
    uint32_t role;

    for (prop = 0U; prop < (uint32_t)SERVICE_GUI_THEME_PROP_COUNT; prop++)
    {
        for (role = 0U; role < (uint32_t)SERVICE_GUI_THEME_ROLE_COUNT; role++)
        {
            service_gui_theme_style_write((Service_GUI_ThemePropTypeDef)prop,
                                          (Service_GUI_ThemeRoleTypeDef)role);
        }
    }
}

/**
 * @brief 以当前外观初始化共享 style。
 * @note 必须在 view/ 创建对象之前由 GUI Task 调用；重复调用无副作用。
 */
void service_gui_theme_style_init(void)
{
    uint32_t prop;
    uint32_t role;

    if (service_gui_theme_styles_ready)
    {
        return;
    }

    for (prop = 0U; prop < (uint32_t)SERVICE_GUI_THEME_PROP_COUNT; prop++)
    {
        for (role = 0U; role < (uint32_t)SERVICE_GUI_THEME_ROLE_COUNT; role++)
        {
            lv_style_init(&service_gui_theme_styles[prop][role]);
        }
    }

    for (uint32_t i = 0U; i < (sizeof(cover_styles) / sizeof(cover_styles[0])); i++)
    {
        Service_GUI_ThemeCoverTypeDef *cover = &cover_styles[i];
        cover->paper = lv_color_hex(cover_colors[i][0]);
        cover->ink = lv_color_hex(cover_colors[i][1]);
        cover->sun = lv_color_hex(cover_colors[i][2]);
        cover->mid = lv_color_hex(cover_colors[i][3]);
        cover->deep = lv_color_hex(cover_colors[i][4]);
        lv_style_init(&cover->style);
        lv_style_set_bg_color(&cover->style, cover->paper);
        lv_style_set_text_color(&cover->style, cover->ink);
    }
    service_gui_theme_style_write_all();
    service_gui_theme_styles_ready = true;
}

/**
 * @brief 给对象的指定 part/state 挂上某角色的颜色。
 * @param[in,out] obj 目标对象。
 * @param[in] prop 颜色属性。
 * @param[in] role 调色板角色。
 * @param[in] selector part 与 state。
 */
void service_gui_theme_style_add(lv_obj_t *obj,
                                 Service_GUI_ThemePropTypeDef prop,
                                 Service_GUI_ThemeRoleTypeDef role,
                                 lv_style_selector_t selector)
{
    if ((obj == NULL) || (prop >= SERVICE_GUI_THEME_PROP_COUNT) || (role >= SERVICE_GUI_THEME_ROLE_COUNT))
    {
        return;
    }

    lv_obj_add_style(obj, &service_gui_theme_styles[prop][role], selector);
}

/**
 * @brief 把对象某 part/state 上该属性的角色换成另一个角色。
 * @param[in,out] obj 目标对象。
 * @param[in] prop 颜色属性。
 * @param[in] role 新角色。
 * @param[in] selector part 与 state。
 * @note 用于运行时切换当前/非当前等状态色，例如 Queue 当前行曲名。
 */
void service_gui_theme_style_replace(lv_obj_t *obj,
                                     Service_GUI_ThemePropTypeDef prop,
                                     Service_GUI_ThemeRoleTypeDef role,
                                     lv_style_selector_t selector)
{
    uint32_t other;

    if ((obj == NULL) || (prop >= SERVICE_GUI_THEME_PROP_COUNT) || (role >= SERVICE_GUI_THEME_ROLE_COUNT))
    {
        return;
    }

    for (other = 0U; other < (uint32_t)SERVICE_GUI_THEME_ROLE_COUNT; other++)
    {
        if (other != (uint32_t)role)
        {
            lv_obj_remove_style(obj, &service_gui_theme_styles[prop][other], selector);
        }
    }

    lv_obj_remove_style(obj, &service_gui_theme_styles[prop][role], selector);
    lv_obj_add_style(obj, &service_gui_theme_styles[prop][role], selector);
}

/**
 * @brief 按当前外观设置 Screen 根对象：壁纸或 Ground。
 * @param[in,out] screen Screen；为 NULL（例如 Boot 已删除）时忽略。
 */
static void service_gui_theme_style_apply_screen(lv_obj_t *screen)
{
    if (screen == NULL)
    {
        return;
    }

    if (service_gui_theme_uses_wallpaper())
    {
        lv_obj_set_style_bg_img_opa(screen, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(screen, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
    }
    else
    {
        lv_obj_set_style_bg_img_opa(screen, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    lv_obj_invalidate(screen);
}

/**
 * @brief 把当前外观应用到全部共享 style 与各 Screen 根对象。
 * @param[in] view 界面句柄。
 * @note 只能由 GUI Task 在 service_gui_theme_select() 之后调用。Music Tab 的
 *       毛玻璃/薄层由 main/background 负责。
 */
void service_gui_theme_style_apply(const Service_GUI_ViewTypeDef *view)
{
    if (!service_gui_theme_styles_ready)
    {
        return;
    }

    service_gui_theme_style_write_all();
    lv_obj_report_style_change(NULL);

    service_gui_theme_style_apply_screen(view->boot.screen);
    service_gui_theme_style_apply_screen(view->boot_reveal);
    service_gui_theme_style_apply_screen(view->lock);
    service_gui_theme_style_apply_screen(view->main.screen);
}
