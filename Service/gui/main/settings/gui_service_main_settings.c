/**
  ******************************************************************************
  * @file    gui_service_main_settings.c
  * @brief   Settings 页运行时行为：点按输入投递与 A 版分组卡片视觉状态刷新。
  *
  * @details
  *          本子模块只经 Service_GUI_ViewSettingsTypeDef 句柄操作 view/ 创建的
  *          对象（GUI-1），不包含任何 APP 头或系统设置枚举；点按 Appearance 与
  *          Volume 控件只把输入投递进 gui_service_input 单槽，由 APP 设置分区
  *          统一归约、切换外观并经 Service_GUI_SettingsApply() 回写显示状态。
  ******************************************************************************
  */

#include "Service/gui/main/settings/gui_service_main_settings.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "Service/gui/gui_service_input.h"
#include "Service/gui/theme/gui_service_theme_style.h"
#include "Service/gui/view/gui_service_view.h"
#include "lvgl.h"

#define SERVICE_GUI_SETTINGS_PILL_ACTIVE_BG_OPA      (64U)   /* 选中胶囊 Accent 背景不透明度。 */
#define SERVICE_GUI_SETTINGS_PILL_ACTIVE_BORDER_OPA  (196U)  /* 选中胶囊 Accent 边框不透明度。 */
#define SERVICE_GUI_SETTINGS_PILL_INACTIVE_TEXT_OPA  (184U)  /* 未选胶囊 Ink 文字不透明度。 */
#define SERVICE_GUI_SETTINGS_VOL_BAR_UNLIT_OPA       (140U)  /* 未点亮音量格 Muted 不透明度。 */
#define SERVICE_GUI_SETTINGS_KEY_ACTION_COUNT        (7U)    /* 按键动作文案表长度。 */

/** @brief Settings 页句柄，prepare 时取得。 */
static const Service_GUI_ViewSettingsTypeDef *service_gui_main_settings_view;

/** @brief About 卡片 Internal Flash 右值当前是否处于 Accent 强调色状态。 */
static bool service_gui_main_settings_flash_accent;

/**
 * @brief 仅在文本变化时写入 Label，避免无谓重绘。
 * @param[in,out] label 目标 Label。
 * @param[in] text 新文本。
 */
static void service_gui_main_settings_set_label_text(lv_obj_t *label, const char *text)
{
    if ((label == NULL) || (text == NULL))
    {
        return;
    }

    if (strcmp(lv_label_get_text(label), text) == 0)
    {
        return;
    }

    lv_label_set_text(label, text);
}

/**
 * @brief 设置分段胶囊按钮的选中/未选中视觉样式（颜色已由 view 绑定角色）。
 * @param[in,out] btn 选项按钮对象。
 * @param[in,out] label 选项文字对象。
 * @param[in] active 为真显示 Accent 选中底边与亮字，为假透明无边并弱化文字。
 */
static void service_gui_main_settings_style_pill(lv_obj_t *btn, lv_obj_t *label, bool active)
{
    if ((btn == NULL) || (label == NULL))
    {
        return;
    }

    lv_obj_set_style_bg_opa(
        btn,
        active ? SERVICE_GUI_SETTINGS_PILL_ACTIVE_BG_OPA : LV_OPA_TRANSP,
        LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_opa(
        btn,
        active ? SERVICE_GUI_SETTINGS_PILL_ACTIVE_BORDER_OPA : LV_OPA_TRANSP,
        LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(
        label,
        active ? LV_OPA_COVER : SERVICE_GUI_SETTINGS_PILL_INACTIVE_TEXT_OPA,
        LV_PART_MAIN | LV_STATE_DEFAULT);
}

/**
 * @brief 按当前音量百分比计算 10 格分段柱应点亮的格数（0% 全灭，非 0 至少 1 格）。
 * @param[in] volume_percent 0..100 的音量百分比。
 * @return 点亮格数 0..SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS。
 */
static uint32_t service_gui_main_settings_volume_lit_count(uint8_t volume_percent)
{
    if (volume_percent == 0U)
    {
        return 0U;
    }

    if (volume_percent >= 100U)
    {
        return SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS;
    }

    return ((uint32_t)volume_percent + 9U) / 10U;
}

/**
 * @brief Settings 页按钮点按回调：把 Appearance、Volume、Auto-Lock 与 Custom Keys 点按投递到输入单槽。
 * @param[in] e LVGL 点按事件。
 */
static void service_gui_main_settings_on_clicked(lv_event_t *e)
{
    lv_obj_t *target;
    uint32_t i;

    if ((e == NULL) || (lv_event_get_code(e) != LV_EVENT_CLICKED) ||
        (service_gui_main_settings_view == NULL))
    {
        return;
    }

    target = lv_event_get_current_target(e);
    if (target == service_gui_main_settings_view->appearance_solid_btn)
    {
        service_gui_input_post(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, 0U);
        return;
    }

    if (target == service_gui_main_settings_view->appearance_default_btn)
    {
        service_gui_input_post(SERVICE_GUI_INPUT_SETTINGS_APPEARANCE, 1U);
        return;
    }

    if (target == service_gui_main_settings_view->volume_down_btn)
    {
        service_gui_input_post(SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN, 0U);
        return;
    }

    if (target == service_gui_main_settings_view->volume_up_btn)
    {
        service_gui_input_post(SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP, 0U);
        return;
    }

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS; i++)
    {
        if (target == service_gui_main_settings_view->volume_seg_btns[i])
        {
            service_gui_input_post(SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT, (uint16_t)i);
            return;
        }
    }

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS; i++)
    {
        if (target == service_gui_main_settings_view->autolock_btns[i])
        {
            service_gui_input_post(SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK, (uint16_t)i);
            return;
        }
    }

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS; i++)
    {
        if (target == service_gui_main_settings_view->key_prev_btns[i])
        {
            service_gui_input_post(SERVICE_GUI_INPUT_SETTINGS_KEY_PREV, (uint16_t)i);
            return;
        }

        if ((target == service_gui_main_settings_view->key_next_btns[i]) ||
            (target == service_gui_main_settings_view->key_action_btns[i]))
        {
            service_gui_input_post(SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT, (uint16_t)i);
            return;
        }
    }
}

/**
 * @brief 校验 Settings 视图核心句柄是否已全部创建。
 * @param[in] settings 句柄集合。
 * @return 全部核心句柄非空返回 true。
 */
static bool service_gui_main_settings_handles_ready(const Service_GUI_ViewSettingsTypeDef *settings)
{
    uint32_t i;

    if ((settings == NULL) ||
        (settings->scroll_container == NULL) ||
        (settings->session_only_badge == NULL) ||
        (settings->appearance_value == NULL) ||
        (settings->appearance_solid_btn == NULL) ||
        (settings->appearance_solid_label == NULL) ||
        (settings->appearance_default_btn == NULL) ||
        (settings->appearance_default_label == NULL) ||
        (settings->volume_value == NULL) ||
        (settings->volume_down_btn == NULL) ||
        (settings->volume_up_btn == NULL) ||
        (settings->autolock_value == NULL))
    {
        return false;
    }

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS; i++)
    {
        if ((settings->volume_seg_btns[i] == NULL) || (settings->volume_seg_bars[i] == NULL))
        {
            return false;
        }
    }

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS; i++)
    {
        if ((settings->autolock_btns[i] == NULL) || (settings->autolock_labels[i] == NULL))
        {
            return false;
        }
    }

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS; i++)
    {
        if ((settings->key_prev_btns[i] == NULL) ||
            (settings->key_action_btns[i] == NULL) ||
            (settings->key_action_labels[i] == NULL) ||
            (settings->key_next_btns[i] == NULL))
        {
            return false;
        }
    }

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_ABOUT_ROWS; i++)
    {
        if (settings->about_values[i] == NULL)
        {
            return false;
        }
    }

    return true;
}

/**
 * @brief 绑定 Settings 页交互事件并写入初始显示状态与 About 占位文本。
 * @retval SERVICE_OK 已绑定并写入初值。
 * @retval SERVICE_NOT_READY Settings 视图对象尚未创建。
 */
Service_StatusTypeDef service_gui_main_settings_prepare(void)
{
    static const Service_GUI_SettingsStateTypeDef initial_state = {
        false,
        60U,
        0U,
        {0U, 1U, 2U},
        false
    };
    const Service_GUI_ViewSettingsTypeDef *settings = &service_gui_view_get()->settings;
    uint32_t i;

    if (!service_gui_main_settings_handles_ready(settings))
    {
        return SERVICE_NOT_READY;
    }

    service_gui_main_settings_view = settings;
    service_gui_main_settings_flash_accent = false;

    lv_obj_add_event_cb(settings->appearance_solid_btn, service_gui_main_settings_on_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(settings->appearance_default_btn, service_gui_main_settings_on_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(settings->volume_down_btn, service_gui_main_settings_on_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(settings->volume_up_btn, service_gui_main_settings_on_clicked, LV_EVENT_CLICKED, NULL);
    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS; i++)
    {
        lv_obj_add_event_cb(settings->volume_seg_btns[i], service_gui_main_settings_on_clicked, LV_EVENT_CLICKED, NULL);
    }
    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS; i++)
    {
        lv_obj_add_event_cb(settings->autolock_btns[i], service_gui_main_settings_on_clicked, LV_EVENT_CLICKED, NULL);
    }
    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS; i++)
    {
        lv_obj_add_event_cb(settings->key_prev_btns[i], service_gui_main_settings_on_clicked, LV_EVENT_CLICKED, NULL);
        lv_obj_add_event_cb(settings->key_action_btns[i], service_gui_main_settings_on_clicked, LV_EVENT_CLICKED, NULL);
        lv_obj_add_event_cb(settings->key_next_btns[i], service_gui_main_settings_on_clicked, LV_EVENT_CLICKED, NULL);
    }

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_ABOUT_ROWS; i++)
    {
        service_gui_main_settings_set_label_text(settings->about_values[i], "--");
    }

    return service_gui_main_settings_apply(&initial_state);
}

/**
 * @brief 按调用方给定的纯显示参数刷新 Settings 页胶囊高亮、音量柱、按键动作名与页头徽标。
 * @param[in] state 纯显示参数（外观、音量百分比、自动锁屏下标、三键动作下标与 Session only 标志）。
 * @retval SERVICE_OK 已刷新显示。
 * @retval SERVICE_INVALID_PARAM state 为空。
 * @retval SERVICE_NOT_READY Settings 视图尚未 prepare。
 */
Service_StatusTypeDef service_gui_main_settings_apply(
    const Service_GUI_SettingsStateTypeDef *state)
{
    static const char *const autolock_full_names[SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS] = {
        "Off", "1 min", "3 min", "5 min"
    };
    static const char *const key_action_names[SERVICE_GUI_SETTINGS_KEY_ACTION_COUNT] = {
        "Lock Screen",
        "Play / Pause",
        "Next Track",
        "Previous Track",
        "Volume +",
        "Volume -",
        "None"
    };
    const Service_GUI_ViewSettingsTypeDef *settings = service_gui_main_settings_view;
    uint8_t volume;
    uint32_t lit_count;
    uint8_t autolock_idx;
    char volume_text[8];
    uint32_t i;

    if (state == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }

    if (!service_gui_main_settings_handles_ready(settings))
    {
        return SERVICE_NOT_READY;
    }

    if (state->session_only)
    {
        lv_obj_clear_flag(settings->session_only_badge, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
        lv_obj_add_flag(settings->session_only_badge, LV_OBJ_FLAG_HIDDEN);
    }

    service_gui_main_settings_set_label_text(
        settings->appearance_value,
        state->appearance_default ? "Default" : "Solid");
    service_gui_main_settings_style_pill(
        settings->appearance_solid_btn,
        settings->appearance_solid_label,
        !state->appearance_default);
    service_gui_main_settings_style_pill(
        settings->appearance_default_btn,
        settings->appearance_default_label,
        state->appearance_default);

    volume = (state->volume_percent > 100U) ? 100U : state->volume_percent;
    (void)snprintf(volume_text, sizeof(volume_text), "%u%%", (unsigned)volume);
    service_gui_main_settings_set_label_text(settings->volume_value, volume_text);

    lit_count = service_gui_main_settings_volume_lit_count(volume);
    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS; i++)
    {
        const bool lit = (i < lit_count);

        service_gui_theme_style_replace(
            settings->volume_seg_bars[i],
            SERVICE_GUI_THEME_BG,
            lit ? SERVICE_GUI_THEME_ACCENT : SERVICE_GUI_THEME_MUTED,
            LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(
            settings->volume_seg_bars[i],
            lit ? LV_OPA_COVER : SERVICE_GUI_SETTINGS_VOL_BAR_UNLIT_OPA,
            LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    autolock_idx = (state->autolock_index < SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS)
                       ? state->autolock_index
                       : 0U;
    service_gui_main_settings_set_label_text(settings->autolock_value, autolock_full_names[autolock_idx]);
    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS; i++)
    {
        service_gui_main_settings_style_pill(
            settings->autolock_btns[i],
            settings->autolock_labels[i],
            (i == (uint32_t)autolock_idx));
    }

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS; i++)
    {
        const uint8_t action = (state->key_actions[i] < SERVICE_GUI_SETTINGS_KEY_ACTION_COUNT)
                                   ? state->key_actions[i]
                                   : (SERVICE_GUI_SETTINGS_KEY_ACTION_COUNT - 1U);

        service_gui_main_settings_set_label_text(settings->key_action_labels[i], key_action_names[action]);
    }

    return SERVICE_OK;
}

/**
 * @brief 按纯显示参数刷新 About 卡片 5 行只读文本及 Internal Flash 强调色。
 * @param[in] about About 5 行纯显示文本与 Internal Flash 强调色标志。
 * @retval SERVICE_OK 已刷新显示。
 * @retval SERVICE_INVALID_PARAM about 为空。
 * @retval SERVICE_NOT_READY Settings 视图尚未 prepare。
 */
Service_StatusTypeDef service_gui_main_settings_apply_about(
    const Service_GUI_SettingsAboutTypeDef *about)
{
    const Service_GUI_ViewSettingsTypeDef *settings = service_gui_main_settings_view;

    if (about == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }

    if (!service_gui_main_settings_handles_ready(settings))
    {
        return SERVICE_NOT_READY;
    }

    service_gui_main_settings_set_label_text(settings->about_values[0], about->firmware);
    service_gui_main_settings_set_label_text(settings->about_values[1], about->sd_card);
    service_gui_main_settings_set_label_text(settings->about_values[2], about->internal_flash);
    service_gui_main_settings_set_label_text(settings->about_values[3], about->mcu_temp);
    service_gui_main_settings_set_label_text(settings->about_values[4], about->touch_font);

    if (about->internal_flash_accent != service_gui_main_settings_flash_accent)
    {
        service_gui_main_settings_flash_accent = about->internal_flash_accent;
        service_gui_theme_style_replace(
            settings->about_values[2],
            SERVICE_GUI_THEME_TEXT,
            about->internal_flash_accent ? SERVICE_GUI_THEME_ACCENT : SERVICE_GUI_THEME_INK,
            LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    return SERVICE_OK;
}
