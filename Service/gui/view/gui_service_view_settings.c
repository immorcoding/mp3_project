/**
  ******************************************************************************
  * @file    gui_service_view_settings.c
  * @brief   Settings 页手写界面（A 版分组直达卡片）：页头与 Display & Audio、Custom Keys、About 三卡。
  *
  * @details
  *          所有颜色经 theme/ 的 5×5 共享调色板角色绑定（GUI-2、GUI-5），不为 Settings
  *          建立离屏毛玻璃缓冲；仅使用已启用的内建 Montserrat 10/12/14/16 与 ASCII /
  *          LV_SYMBOL_* 字符，在缺少可选中文字库时零缺字。页面主体为单一纵向滚动容器，
  *          横向滚动链冒泡给 Main 分页视口，页内全部为点按控件，消除横滑手势竞争。
  *          动态回显文本与选中高亮由 main/settings 在 prepare 及 SettingsApply 时写入（GUI-1）。
  ******************************************************************************
  */

#include "Service/gui/view/gui_service_view_screens.h"

#include <stddef.h>
#include <stdint.h>

#include "Service/gui/theme/gui_service_theme_style.h"

#define SERVICE_GUI_VIEW_SETTINGS_CARD_BG_OPA       (30U)   /* 分组卡片 Wash 背景不透明度。 */
#define SERVICE_GUI_VIEW_SETTINGS_CARD_BORDER_OPA   (58U)   /* 分组卡片 Wash 边框不透明度。 */
#define SERVICE_GUI_VIEW_SETTINGS_TRACK_BG_OPA      (136U)  /* 分段槽与步进器 Ground 暗底不透明度。 */
#define SERVICE_GUI_VIEW_SETTINGS_TRACK_BORDER_OPA  (52U)   /* 分段槽与步进器 Wash 边框不透明度。 */
#define SERVICE_GUI_VIEW_SETTINGS_DIVIDER_OPA       (36U)   /* 卡片内部行分隔线 Wash 不透明度。 */
#define SERVICE_GUI_VIEW_SETTINGS_SUBTEXT_OPA       (212U)  /* 分组小标题与次级键名 Ink 不透明度。 */
#define SERVICE_GUI_VIEW_SETTINGS_PRESSED_OPA       (80U)   /* 点按反馈 Wash 不透明度。 */

/**
 * @brief 创建去除 basic theme 默认样式、不可点不可滚的透明布局容器。
 * @param[in] parent 父对象。
 * @param[in] width 宽度。
 * @param[in] height 高度。
 * @return 创建后的容器对象。
 */
static lv_obj_t *service_gui_view_settings_create_box(lv_obj_t *parent, lv_coord_t width, lv_coord_t height)
{
    lv_obj_t *box = lv_obj_create(parent);

    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, width, height);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return box;
}

/**
 * @brief 创建使用共享调色板角色的单行文字 Label。
 * @param[in] parent 父对象。
 * @param[in] text 静态文本；动态文本传空串由行为模块写入。
 * @param[in] font 字体指针（仅内建 Montserrat）。
 * @param[in] role 文字颜色角色。
 * @param[in] opa 文字不透明度。
 * @return 创建后的 Label 对象。
 */
static lv_obj_t *service_gui_view_settings_create_label(
    lv_obj_t *parent,
    const char *text,
    const lv_font_t *font,
    Service_GUI_ThemeRoleTypeDef role,
    lv_opa_t opa)
{
    lv_obj_t *label = lv_label_create(parent);

    lv_obj_set_size(label, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_clear_flag(label, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(label, SERVICE_GUI_THEME_TEXT, role, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_opa(label, opa, LV_PART_MAIN | LV_STATE_DEFAULT);
    return label;
}

/**
 * @brief 创建去除主题默认样式、保留横向与纵向滚动冒泡的点按按钮。
 * @param[in] parent 父对象。
 * @param[in] width 宽度。
 * @param[in] height 高度。
 * @param[in] radius 圆角半径。
 * @return 创建后的按钮对象。
 */
static lv_obj_t *service_gui_view_settings_create_button(
    lv_obj_t *parent,
    lv_coord_t width,
    lv_coord_t height,
    lv_coord_t radius)
{
    lv_obj_t *btn = lv_btn_create(parent);

    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, width, height);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(btn, radius, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(btn, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_WASH, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btn, SERVICE_GUI_VIEW_SETTINGS_PRESSED_OPA, LV_PART_MAIN | LV_STATE_PRESSED);
    return btn;
}

/**
 * @brief 创建一张 Wash 半透明圆角分组卡片及其大写分组标题。
 * @param[in] parent 纵向滚动容器。
 * @param[in] title 分组小标题（全大写英文）。
 * @param[in] pad_row 卡片内各子项行距。
 * @return 创建后的卡片容器对象。
 */
static lv_obj_t *service_gui_view_settings_create_card(lv_obj_t *parent, const char *title, lv_coord_t pad_row)
{
    lv_obj_t *card = service_gui_view_settings_create_box(parent, lv_pct(100), LV_SIZE_CONTENT);

    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_radius(card, 9, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(card, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(card, pad_row, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(card, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_WASH, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(card, SERVICE_GUI_VIEW_SETTINGS_CARD_BG_OPA, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(card, SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_WASH, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(card, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_opa(card, SERVICE_GUI_VIEW_SETTINGS_CARD_BORDER_OPA, LV_PART_MAIN | LV_STATE_DEFAULT);

    (void)service_gui_view_settings_create_label(
        card, title, &lv_font_montserrat_10, SERVICE_GUI_THEME_INK, SERVICE_GUI_VIEW_SETTINGS_SUBTEXT_OPA);
    return card;
}

/**
 * @brief 创建带左右两端对齐字段名与当前值回显的字段容器。
 * @param[in] card 所属分组卡片。
 * @param[in] name 左侧字段名。
 * @param[out] value_label 输出右侧动态回显 Label 句柄。
 * @return 字段纵向容器，调用方继续在下方放置控件。
 */
static lv_obj_t *service_gui_view_settings_create_field(
    lv_obj_t *card,
    const char *name,
    lv_obj_t **value_label)
{
    lv_obj_t *field = service_gui_view_settings_create_box(card, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_t *row;

    lv_obj_set_flex_flow(field, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(field, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(field, 5, LV_PART_MAIN | LV_STATE_DEFAULT);

    row = service_gui_view_settings_create_box(field, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    (void)service_gui_view_settings_create_label(
        row, name, &lv_font_montserrat_12, SERVICE_GUI_THEME_INK, LV_OPA_COVER);
    *value_label = service_gui_view_settings_create_label(
        row, "", &lv_font_montserrat_12, SERVICE_GUI_THEME_ACCENT, LV_OPA_COVER);

    return field;
}

/**
 * @brief 创建分段胶囊外槽（Ground 暗底 + Wash 细边）。
 * @param[in] parent 字段容器。
 * @param[in] pad_col 选项按钮水平间距。
 * @return 分段槽对象。
 */
static lv_obj_t *service_gui_view_settings_create_segment_track(lv_obj_t *parent, lv_coord_t pad_col)
{
    lv_obj_t *track = service_gui_view_settings_create_box(parent, lv_pct(100), 28);

    lv_obj_set_flex_flow(track, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(track, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_radius(track, 7, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(track, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(track, pad_col, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(track, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_GROUND, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(track, SERVICE_GUI_VIEW_SETTINGS_TRACK_BG_OPA, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(track, SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_WASH, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(track, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_opa(track, SERVICE_GUI_VIEW_SETTINGS_TRACK_BORDER_OPA, LV_PART_MAIN | LV_STATE_DEFAULT);
    return track;
}

/**
 * @brief 在分段槽内创建等宽选项按钮（选中样式由 main/settings 运行时切换）。
 * @param[in] track 分段槽容器。
 * @param[in] text 按钮标题。
 * @param[in] font 字体指针。
 * @param[out] out_label 输出内部文字 Label 句柄。
 * @return 创建后的选项按钮对象。
 */
static lv_obj_t *service_gui_view_settings_create_segment_pill(
    lv_obj_t *track,
    const char *text,
    const lv_font_t *font,
    lv_obj_t **out_label)
{
    lv_obj_t *btn = service_gui_view_settings_create_button(track, 0, 22, 5);
    lv_obj_t *label;

    lv_obj_set_flex_grow(btn, 1);
    service_gui_theme_style_add(btn, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_ACCENT, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(btn, SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_ACCENT, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(btn, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_opa(btn, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);

    label = service_gui_view_settings_create_label(
        btn, text, font, SERVICE_GUI_THEME_INK, SERVICE_GUI_VIEW_SETTINGS_SUBTEXT_OPA);
    lv_obj_set_align(label, LV_ALIGN_CENTER);
    *out_label = label;
    return btn;
}

/**
 * @brief 创建页头：左侧 Settings 标题与右侧默认隐藏的 Session only 胶囊。
 * @param[out] settings Settings 句柄集合。
 * @param[in] scroll 纵向滚动容器。
 */
static void service_gui_view_settings_create_header(Service_GUI_ViewSettingsTypeDef *settings, lv_obj_t *scroll)
{
    lv_obj_t *head = service_gui_view_settings_create_box(scroll, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_t *title;
    lv_obj_t *badge;

    lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(head, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_top(head, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_column(head, 6, LV_PART_MAIN | LV_STATE_DEFAULT);

    /* 标题占满剩余宽度并左对齐，保证右侧 Session only 隐藏或显示时 Settings 始终贴左。 */
    title = service_gui_view_settings_create_label(
        head, "Settings", &lv_font_montserrat_16, SERVICE_GUI_THEME_INK, LV_OPA_COVER);
    lv_obj_set_flex_grow(title, 1);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_LEFT, LV_PART_MAIN | LV_STATE_DEFAULT);

    badge = service_gui_view_settings_create_box(head, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(badge, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_hor(badge, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_ver(badge, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(badge, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_ACCENT, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(badge, 56, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(badge, SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_ACCENT, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(badge, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_opa(badge, 200, LV_PART_MAIN | LV_STATE_DEFAULT);
    (void)service_gui_view_settings_create_label(
        badge, "Session only", &lv_font_montserrat_10, SERVICE_GUI_THEME_INK, LV_OPA_COVER);
    lv_obj_add_flag(badge, LV_OBJ_FLAG_HIDDEN);

    settings->session_only_badge = badge;
}

/**
 * @brief 创建音量 `-` / `+` 步进按钮。
 * @param[in] parent 音量控制行容器。
 * @param[in] text 按钮字符（"-" 或 "+"）。
 * @return 创建后的步进按钮对象。
 */
static lv_obj_t *service_gui_view_settings_create_volume_step_btn(lv_obj_t *parent, const char *text)
{
    lv_obj_t *btn = service_gui_view_settings_create_button(parent, 28, 26, 6);
    lv_obj_t *label;

    service_gui_theme_style_add(btn, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_WASH, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(btn, 44, LV_PART_MAIN | LV_STATE_DEFAULT);
    service_gui_theme_style_add(btn, SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_WASH, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(btn, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_opa(btn, 60, LV_PART_MAIN | LV_STATE_DEFAULT);

    label = service_gui_view_settings_create_label(
        btn, text, &lv_font_montserrat_14, SERVICE_GUI_THEME_INK, LV_OPA_COVER);
    lv_obj_set_align(label, LV_ALIGN_CENTER);
    return btn;
}

/**
 * @brief 创建 Display & Audio 分组卡：Appearance、Volume（-/+ 与 10 格分段柱）、Auto-Lock。
 * @param[out] settings Settings 句柄集合。
 * @param[in] scroll 纵向滚动容器。
 */
static void service_gui_view_settings_create_display_card(
    Service_GUI_ViewSettingsTypeDef *settings,
    lv_obj_t *scroll)
{
    static const char *const autolock_texts[SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS] = {
        "Off", "1m", "3m", "5m"
    };
    lv_obj_t *card = service_gui_view_settings_create_card(scroll, "DISPLAY & AUDIO", 8);
    lv_obj_t *field;
    lv_obj_t *track;
    lv_obj_t *vol_row;
    lv_obj_t *seg_box;
    uint32_t i;

    /* Appearance 双联分段胶囊。 */
    field = service_gui_view_settings_create_field(card, "Appearance", &settings->appearance_value);
    track = service_gui_view_settings_create_segment_track(field, 4);
    settings->appearance_solid_btn = service_gui_view_settings_create_segment_pill(
        track, "Solid", &lv_font_montserrat_12, &settings->appearance_solid_label);
    settings->appearance_default_btn = service_gui_view_settings_create_segment_pill(
        track, "Default", &lv_font_montserrat_12, &settings->appearance_default_label);

    /* Volume：左 -、中 10 格点按分段柱、右 +。 */
    field = service_gui_view_settings_create_field(card, "Volume", &settings->volume_value);
    vol_row = service_gui_view_settings_create_box(field, lv_pct(100), 26);
    lv_obj_set_flex_flow(vol_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vol_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(vol_row, 5, LV_PART_MAIN | LV_STATE_DEFAULT);

    settings->volume_down_btn = service_gui_view_settings_create_volume_step_btn(vol_row, "-");

    seg_box = service_gui_view_settings_create_box(vol_row, 0, 26);
    lv_obj_set_flex_grow(seg_box, 1);
    lv_obj_set_flex_flow(seg_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(seg_box, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(seg_box, 3, LV_PART_MAIN | LV_STATE_DEFAULT);

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS; i++)
    {
        lv_obj_t *hit = service_gui_view_settings_create_button(seg_box, 0, 26, 2);
        lv_obj_t *bar;

        lv_obj_set_flex_grow(hit, 1);
        lv_obj_set_style_bg_opa(hit, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);

        bar = service_gui_view_settings_create_box(hit, lv_pct(100), 14);
        lv_obj_set_align(bar, LV_ALIGN_CENTER);
        lv_obj_set_style_radius(bar, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
        service_gui_theme_style_add(bar, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_MUTED, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(bar, 140, LV_PART_MAIN | LV_STATE_DEFAULT);

        settings->volume_seg_btns[i] = hit;
        settings->volume_seg_bars[i] = bar;
    }

    settings->volume_up_btn = service_gui_view_settings_create_volume_step_btn(vol_row, "+");

    /* Auto-Lock 四联分段胶囊。 */
    field = service_gui_view_settings_create_field(card, "Auto-Lock", &settings->autolock_value);
    track = service_gui_view_settings_create_segment_track(field, 3);
    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS; i++)
    {
        settings->autolock_btns[i] = service_gui_view_settings_create_segment_pill(
            track, autolock_texts[i], &lv_font_montserrat_10, &settings->autolock_labels[i]);
    }
}

/**
 * @brief 创建 Custom Keys 分组卡：Key 1..3 行内左右箭头步进器。
 * @param[out] settings Settings 句柄集合。
 * @param[in] scroll 纵向滚动容器。
 */
static void service_gui_view_settings_create_keys_card(
    Service_GUI_ViewSettingsTypeDef *settings,
    lv_obj_t *scroll)
{
    static const char *const key_names[SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS] = {
        "Key 1", "Key 2", "Key 3"
    };
    lv_obj_t *card = service_gui_view_settings_create_card(scroll, "CUSTOM KEYS", 6);
    uint32_t i;

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS; i++)
    {
        lv_obj_t *row = service_gui_view_settings_create_box(card, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_t *name_label;
        lv_obj_t *stepper;
        lv_obj_t *btn;
        lv_obj_t *label;

        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
        if (i > 0U)
        {
            lv_obj_set_style_pad_top(row, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
            service_gui_theme_style_add(row, SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_WASH, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_border_width(row, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_border_opa(row, SERVICE_GUI_VIEW_SETTINGS_DIVIDER_OPA, LV_PART_MAIN | LV_STATE_DEFAULT);
        }

        name_label = service_gui_view_settings_create_label(
            row, key_names[i], &lv_font_montserrat_12, SERVICE_GUI_THEME_INK, LV_OPA_COVER);
        lv_obj_set_width(name_label, 40);

        stepper = service_gui_view_settings_create_box(row, 0, 26);
        lv_obj_set_flex_grow(stepper, 1);
        lv_obj_set_flex_flow(stepper, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(stepper, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_radius(stepper, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_pad_all(stepper, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
        service_gui_theme_style_add(stepper, SERVICE_GUI_THEME_BG, SERVICE_GUI_THEME_GROUND, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(stepper, SERVICE_GUI_VIEW_SETTINGS_TRACK_BG_OPA, LV_PART_MAIN | LV_STATE_DEFAULT);
        service_gui_theme_style_add(stepper, SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_WASH, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(stepper, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_opa(stepper, SERVICE_GUI_VIEW_SETTINGS_TRACK_BORDER_OPA, LV_PART_MAIN | LV_STATE_DEFAULT);

        btn = service_gui_view_settings_create_button(stepper, 24, 22, 4);
        label = service_gui_view_settings_create_label(
            btn, LV_SYMBOL_LEFT, &lv_font_montserrat_10, SERVICE_GUI_THEME_INK, 200);
        lv_obj_set_align(label, LV_ALIGN_CENTER);
        settings->key_prev_btns[i] = btn;

        btn = service_gui_view_settings_create_button(stepper, 0, 22, 4);
        lv_obj_set_flex_grow(btn, 1);
        label = service_gui_view_settings_create_label(
            btn, "", &lv_font_montserrat_10, SERVICE_GUI_THEME_ACCENT, LV_OPA_COVER);
        lv_obj_set_width(label, lv_pct(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_align(label, LV_ALIGN_CENTER);
        settings->key_action_btns[i] = btn;
        settings->key_action_labels[i] = label;

        btn = service_gui_view_settings_create_button(stepper, 24, 22, 4);
        label = service_gui_view_settings_create_label(
            btn, LV_SYMBOL_RIGHT, &lv_font_montserrat_10, SERVICE_GUI_THEME_INK, 200);
        lv_obj_set_align(label, LV_ALIGN_CENTER);
        settings->key_next_btns[i] = btn;
    }
}

/**
 * @brief 创建 About 分组卡：5 行只读键值行。
 * @param[out] settings Settings 句柄集合。
 * @param[in] scroll 纵向滚动容器。
 */
static void service_gui_view_settings_create_about_card(
    Service_GUI_ViewSettingsTypeDef *settings,
    lv_obj_t *scroll)
{
    static const char *const about_keys[SERVICE_GUI_VIEW_SETTINGS_ABOUT_ROWS] = {
        "Firmware", "SD Card", "Internal Flash", "MCU Temp", "Touch / Font"
    };
    lv_obj_t *card = service_gui_view_settings_create_card(scroll, "ABOUT", 5);
    uint32_t i;

    for (i = 0U; i < SERVICE_GUI_VIEW_SETTINGS_ABOUT_ROWS; i++)
    {
        lv_obj_t *row = service_gui_view_settings_create_box(card, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_t *value_label;

        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
        if (i > 0U)
        {
            lv_obj_set_style_pad_top(row, 4, LV_PART_MAIN | LV_STATE_DEFAULT);
            service_gui_theme_style_add(row, SERVICE_GUI_THEME_BORDER, SERVICE_GUI_THEME_WASH, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_border_width(row, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
            lv_obj_set_style_border_opa(row, SERVICE_GUI_VIEW_SETTINGS_DIVIDER_OPA, LV_PART_MAIN | LV_STATE_DEFAULT);
        }

        (void)service_gui_view_settings_create_label(
            row, about_keys[i], &lv_font_montserrat_10, SERVICE_GUI_THEME_INK, SERVICE_GUI_VIEW_SETTINGS_SUBTEXT_OPA);
        value_label = service_gui_view_settings_create_label(
            row, "", &lv_font_montserrat_10, SERVICE_GUI_THEME_INK, LV_OPA_COVER);
        lv_obj_set_flex_grow(value_label, 1);
        lv_obj_set_height(value_label, lv_font_get_line_height(&lv_font_montserrat_10));
        lv_label_set_long_mode(value_label, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(value_label, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN | LV_STATE_DEFAULT);
        settings->about_values[i] = value_label;
    }
}

/**
 * @brief 在 Settings 内容页内构建完整 A 版分组直达卡片视图，并填写 Settings 句柄。
 * @param[out] view 句柄集合。
 * @param[in] page Main Screen 的 Settings 内容页容器。
 */
void service_gui_view_settings_create(Service_GUI_ViewTypeDef *view, lv_obj_t *page)
{
    Service_GUI_ViewSettingsTypeDef *settings = &view->settings;
    lv_obj_t *scroll;

    scroll = lv_obj_create(page);
    lv_obj_remove_style_all(scroll);
    lv_obj_set_size(scroll, lv_pct(100), lv_pct(100));
    lv_obj_set_align(scroll, LV_ALIGN_TOP_MID);
    lv_obj_add_flag(scroll,
                    LV_OBJ_FLAG_CLICKABLE |
                    LV_OBJ_FLAG_SCROLLABLE |
                    LV_OBJ_FLAG_SCROLL_ELASTIC |
                    LV_OBJ_FLAG_SCROLL_MOMENTUM |
                    LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    lv_obj_clear_flag(scroll, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scroll, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_left(scroll, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_right(scroll, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_top(scroll, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_bottom(scroll, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_row(scroll, 8, LV_PART_MAIN | LV_STATE_DEFAULT);

    settings->scroll_container = scroll;

    service_gui_view_settings_create_header(settings, scroll);
    service_gui_view_settings_create_display_card(settings, scroll);
    service_gui_view_settings_create_keys_card(settings, scroll);
    service_gui_view_settings_create_about_card(settings, scroll);
}
