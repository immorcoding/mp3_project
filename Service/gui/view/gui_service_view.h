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

#include "Service/gui/gui_service.h"
#include "Service/gui/gui_service_config.h"
#include "lvgl.h"

/** @brief Boot Screen 句柄；Boot 切走后被删除，句柄回到 NULL。 */
typedef struct
{
    lv_obj_t *screen;      /**< Boot Screen 根对象。 */
    lv_obj_t *orbit_ring;  /**< 启动环 Arc。 */
} Service_GUI_ViewBootTypeDef;

/** @brief 共用状态栏；USER_1 使用阅读纸色，离开时恢复系统主题。 */
typedef struct
{
    lv_obj_t *bar;
    lv_obj_t *time;
    lv_obj_t *date;
    lv_obj_t *battery;
    lv_obj_t *charge;
} Service_GUI_ViewStatusTypeDef;

/** @brief Main Screen 外壳句柄。 */
typedef struct
{
    lv_obj_t *screen;          /**< Main Screen 根对象。 */
    Service_GUI_ViewStatusTypeDef status;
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

/** @brief 书架固定标题与纵向滚动区，控件按架内零基下标复用。 */
typedef struct
{
    lv_obj_t *summary;
    lv_obj_t *message;
    lv_obj_t *grid;
    lv_obj_t *card;          /**< 与网格第一本共用同一个选择下标。 */
    lv_obj_t *mini;
    lv_obj_t *mini_title;
    lv_obj_t *card_title;
    lv_obj_t *chapter;
    lv_obj_t *percent;
    lv_obj_t *progress;
    lv_obj_t *save_tip[2];    /**< 同步显示在书架和阅读层的非阻塞提示。 */
    lv_obj_t *name_tip;       /**< 长按时临时显示全名，独立于滚动内容。 */
    lv_obj_t *cover[SERVICE_GUI_BOOKS_MAX];
    lv_obj_t *title[SERVICE_GUI_BOOKS_MAX];
    lv_obj_t *caption[SERVICE_GUI_BOOKS_MAX];
} Service_GUI_ViewBooksTypeDef;

/** @brief Main 内的阅读层，覆盖内容页与圆点，不遮挡状态栏。 */
typedef struct
{
    lv_obj_t *surface;
    lv_obj_t *body;
    lv_obj_t *heading;
    lv_obj_t *notice;
    lv_obj_t *navigation;
    lv_obj_t *back;
    lv_obj_t *menu;
    lv_obj_t *book_title;
    lv_obj_t *chapters;
    lv_obj_t *percent;
    lv_obj_t *directory;
    lv_obj_t *return_reader;
    lv_obj_t *total;
    lv_obj_t *list;
    lv_obj_t *items[SERVICE_GUI_READER_LIST_ROWS + 1];
    lv_obj_t *thumb;
    lv_obj_t *empty;
    lv_obj_t *previous[2];   /**< 下标零是阅读菜单，一是目录。 */
    lv_obj_t *next[2];
    lv_obj_t *chapter[2];
    lv_obj_t *progress[2];
    lv_obj_t *slider[2];
    lv_obj_t *font;
    lv_obj_t *night;
    lv_obj_t *picker;
    lv_obj_t *sizes[SERVICE_GUI_READER_SIZE_COUNT];
    lv_obj_t *done;
} Service_GUI_ViewReaderTypeDef;

/** @brief 全部 Screen 的句柄集合。 */
typedef struct
{
    Service_GUI_ViewBootTypeDef boot;
    lv_obj_t *boot_reveal;               /**< 清晰壁纸过渡 Screen。 */
    lv_obj_t *lock;                      /**< 锁屏 Screen。 */
    Service_GUI_ViewMainTypeDef main;
    Service_GUI_ViewMusicTypeDef music;
    Service_GUI_ViewBooksTypeDef books;
    Service_GUI_ViewReaderTypeDef reader;
} Service_GUI_ViewTypeDef;

Service_StatusTypeDef service_gui_view_create(void);
const Service_GUI_ViewTypeDef *service_gui_view_get(void);
const lv_img_dsc_t *service_gui_view_wallpaper(void);

#endif /* GUI_SERVICE_VIEW_H */
