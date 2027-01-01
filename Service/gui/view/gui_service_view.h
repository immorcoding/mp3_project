/**
  ******************************************************************************
  * @file    gui_service_view.h
  * @brief   GUI Service 私有界面层：创建全部 Screen 并发布对象句柄。
  *
  * @details
  *          本 Module 只负责构建对象树与静态样式；交互、动画与离屏效果由
  *          boot/、main/、theme/ 等行为 Module 通过本头文件的句柄访问对象。
  *          APP、其他 Service 不得包含本头文件。
  ******************************************************************************
  */

#ifndef GUI_SERVICE_VIEW_H
#define GUI_SERVICE_VIEW_H

#include "Service/service.h"
#include "lvgl.h"

/** @brief Boot Screen 句柄；Boot 切走后被删除，句柄回到 NULL。 */
typedef struct
{
    lv_obj_t *screen;      /**< Boot Screen 根对象。 */
    lv_obj_t *orbit_ring;  /**< 启动环 Arc。 */
} Service_GUI_ViewBootTypeDef;

/** @brief Main Screen 外壳句柄。 */
typedef struct
{
    lv_obj_t *screen;          /**< Main Screen 根对象。 */
    lv_obj_t *page_container;  /**< 横向循环分页视口。 */
    lv_obj_t *settings_page;   /**< 设置页，初始位于左槽。 */
    lv_obj_t *music_page;      /**< 音乐页，初始位于中槽。 */
    lv_obj_t *books_page;      /**< 阅读页，初始位于右槽。 */
    lv_obj_t *dot_settings;    /**< 设置页分页圆点。 */
    lv_obj_t *dot_music;       /**< 音乐页分页圆点（初始为活动胶囊）。 */
    lv_obj_t *dot_books;       /**< 阅读页分页圆点。 */
} Service_GUI_ViewMainTypeDef;

/** @brief Music 页句柄。 */
typedef struct
{
    lv_obj_t *tabs;               /**< Playing / Queue / Library 标签视图。 */
    lv_obj_t *queue_tab;          /**< Queue 竖向滚动列表容器。 */
    lv_obj_t *vinyl_image;        /**< Now Playing 唱盘 Image。 */
    lv_obj_t *title_label;        /**< 曲名 Label（唱盘与歌手之间）；文本与长文本模式由 main/title 写入。 */
    lv_obj_t *artist_label;       /**< 歌手 Label（曲名与进度条之间）；文本由 main/title 与曲名同次写入。 */
    lv_obj_t *time_label;         /**< 时间 Label（“已解码/总时长”）；文本由 main/transport 写入。 */
    lv_obj_t *slider;             /**< 播放进度条。 */
    lv_obj_t *previous_button;    /**< 上一首。 */
    lv_obj_t *play_pause_button;  /**< 播放/暂停。 */
    lv_obj_t *play_pause_icon;    /**< 播放/暂停符号 Label。 */
    lv_obj_t *next_button;        /**< 下一首。 */
} Service_GUI_ViewMusicTypeDef;

/** @brief Settings 页静态元素数量上限（与 view/ 和 main/settings 共用）。 */
#define SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS   (10U)
#define SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS  (4U)
#define SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS       (3U)
#define SERVICE_GUI_VIEW_SETTINGS_ABOUT_ROWS        (5U)

/** @brief Settings 页句柄（A 版分组直达卡片）。 */
typedef struct
{
    lv_obj_t *scroll_container;                                           /**< 单一纵向滚动容器（横向滚动链冒泡至 pager）。 */
    lv_obj_t *session_only_badge;                                         /**< 页头 Session only 胶囊；正常隐藏。 */
    lv_obj_t *appearance_value;                                           /**< Appearance 当前值回显 Label。 */
    lv_obj_t *appearance_solid_btn;                                       /**< Solid 分段按钮。 */
    lv_obj_t *appearance_solid_label;                                     /**< Solid 按钮文字 Label。 */
    lv_obj_t *appearance_default_btn;                                     /**< Default 分段按钮。 */
    lv_obj_t *appearance_default_label;                                   /**< Default 按钮文字 Label。 */
    lv_obj_t *volume_value;                                               /**< Volume 百分比回显 Label。 */
    lv_obj_t *volume_down_btn;                                            /**< Volume `-` 步进按钮。 */
    lv_obj_t *volume_up_btn;                                              /**< Volume `+` 步进按钮。 */
    lv_obj_t *volume_seg_btns[SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS]; /**< 10 格分段音量柱点击热区。 */
    lv_obj_t *volume_seg_bars[SERVICE_GUI_VIEW_SETTINGS_VOLUME_SEGMENTS]; /**< 10 格分段音量柱视觉色条。 */
    lv_obj_t *autolock_value;                                             /**< Auto-Lock 当前档位回显 Label。 */
    lv_obj_t *autolock_btns[SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS];  /**< Auto-Lock 四联按钮。 */
    lv_obj_t *autolock_labels[SERVICE_GUI_VIEW_SETTINGS_AUTOLOCK_OPTIONS];/**< Auto-Lock 四联按钮文字 Label。 */
    lv_obj_t *key_prev_btns[SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS];       /**< Key 1..3 向前切换按钮。 */
    lv_obj_t *key_action_btns[SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS];     /**< Key 1..3 中间动作按钮。 */
    lv_obj_t *key_action_labels[SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS];   /**< Key 1..3 动作名称 Label。 */
    lv_obj_t *key_next_btns[SERVICE_GUI_VIEW_SETTINGS_CUSTOM_KEYS];       /**< Key 1..3 向后切换按钮。 */
    lv_obj_t *about_values[SERVICE_GUI_VIEW_SETTINGS_ABOUT_ROWS];         /**< About 5 行只读右值 Label。 */
} Service_GUI_ViewSettingsTypeDef;

/** @brief 全部 Screen 的句柄集合。 */
typedef struct
{
    Service_GUI_ViewBootTypeDef boot;
    lv_obj_t *boot_reveal;               /**< 清晰壁纸过渡 Screen。 */
    lv_obj_t *lock;                      /**< 锁屏 Screen。 */
    Service_GUI_ViewMainTypeDef main;
    Service_GUI_ViewMusicTypeDef music;
    Service_GUI_ViewSettingsTypeDef settings;
} Service_GUI_ViewTypeDef;

Service_StatusTypeDef service_gui_view_create(void);
const Service_GUI_ViewTypeDef *service_gui_view_get(void);
const lv_img_dsc_t *service_gui_view_wallpaper(void);

#endif /* GUI_SERVICE_VIEW_H */
