/**
  ******************************************************************************
  * @file    gui_service_config.h
  * @brief   GUI Service 的固定资源、音乐排版与 Settings 页配置。
  ******************************************************************************
  */

#ifndef GUI_SERVICE_CONFIG_H
#define GUI_SERVICE_CONFIG_H

/* gui_service.c */
#define SERVICE_GUI_DRAW_BUFFER_LINES                (320U)   /* 单个 LVGL 绘制缓冲包含的屏幕行数。当前为完整 320 行，两块 RGB565 缓冲均位于 SDRAM。 */
#define SERVICE_GUI_LOCK_FADE_MS                     (300U)   /* 从 Main 平滑淡出切回 Lock Screen 的动画时长，单位为毫秒。 */

/* gui_service.c、gui_service_sleep.c */
#define SERVICE_GUI_SLEEP_MIN_MS                     (1U)     /* GUI Task 每圈结束后至少睡的毫秒数；只睡到下一个 tick（实际 0 到 1 ms），保证每圈至少让出一次（GUI-28）。 */
#define SERVICE_GUI_SLEEP_MAX_MS                     (16U)    /* GUI Task 每圈结束后最多睡的毫秒数，等于 LV_DISP_DEF_REFR_PERIOD（lv_conf.h），gui_service.c 用 _Static_assert 守住。 */

/* main/transport/gui_service_main_transport.c */
#define SERVICE_GUI_MUSIC_SKIP_NOTICE_MS             (2000U)  /* 状态行 `Skipped k file(s)` 提示的保持时长；期间再跳过则累加并重新计时（GUI-19）。按 LVGL tick 计时。 */
#define SERVICE_GUI_MUSIC_STATUS_FLASH_MS            (300U)   /* 状态行闪一次（text_opa 淡出再淡回）的总时长（GUI-19）。按 LVGL tick 计时。 */

/* view/gui_service_view_music.c、main/title/gui_service_main_title.c */
#define SERVICE_GUI_MUSIC_TITLE_WIDTH                (192)    /* Now Playing 曲名与歌手可见窗口宽度，像素；曲名更宽时循环滚动，歌手更宽时截断加省略号（GUI-26）。 */
#define SERVICE_GUI_MUSIC_TITLE_SPEED                (24)     /* 曲名循环滚动速度，像素每秒。 */
#define SERVICE_GUI_MUSIC_ARTIST_OPA                 (180)    /* 歌手文字 Opa（Ink），比曲名弱一级；与 Queue 歌手同值。 */

/* view/gui_service_view_music.c：Now Playing 纵向四组排布（GUI-27）。各元素 Y、唱盘直径与组间距 S 由下列值与 Playing 内容区高度推出。 */
#define SERVICE_GUI_MUSIC_LAYOUT_GRID                (4)      /* 间距网格，像素；S 按它递减。 */
#define SERVICE_GUI_MUSIC_LAYOUT_GAP_MAX             (12)     /* 组间距 S 的首选上限：标签栏→唱盘、唱盘→曲名、时间→三键、三键→页底。 */
#define SERVICE_GUI_MUSIC_LAYOUT_GAP_MIN             (4)      /* 组间距 S 的下限。 */
#define SERVICE_GUI_MUSIC_LAYOUT_DISC_MIN            (112)    /* 唱盘可见直径下限；推出的直径不足时先缩小 S。 */
#define SERVICE_GUI_MUSIC_LAYOUT_TEXT_GAP            (4)      /* 曲名字形下沿 → 歌手字形上沿。 */
#define SERVICE_GUI_MUSIC_LAYOUT_TEXT_PROGRESS       (4)      /* 歌手字形下沿 → 进度条上沿；独立于 S，曲名、歌手、进度条读作一组。 */
#define SERVICE_GUI_MUSIC_LAYOUT_PROGRESS_GAP        (4)      /* 进度条下沿 → 时间字形上沿。 */
#define SERVICE_GUI_MUSIC_LAYOUT_SLIDER_HEIGHT       (4)      /* 进度条高（含 1 px 边）；取 4 使唱盘直径为偶数，奇数余量加给进度条。 */
#define SERVICE_GUI_MUSIC_LAYOUT_COLUMN_WIDTH        (192)    /* 横向内容列宽：进度条两端与两侧键外沿；曲名、歌手窗口在列内居中。 */
#define SERVICE_GUI_MUSIC_LAYOUT_SIDE_BUTTON         (36)     /* 上一首、下一首直径；外沿对齐内容列两端。 */
#define SERVICE_GUI_MUSIC_LAYOUT_MAIN_BUTTON         (44)     /* 播放/暂停直径；三键共用水平中线。 */
#define SERVICE_GUI_MUSIC_LAYOUT_TEXT_INK_REF        "Hdg"    /* 曲名、歌手完整字形的参考字符（大写、上伸部、下伸部），取最高上沿与最低下沿；Noto 12 推出 Label 内第 3–15 行（d 比 H 高 1 行）。 */
#define SERVICE_GUI_MUSIC_LAYOUT_TIME_INK_REF        "0123456789:/-"  /* 时间文本可能出现的全部字符；Montserrat 10 推出 Label 内第 1–9 行。 */

/* view/gui_service_view_music.c、main/transport/gui_service_main_transport.c */
#define SERVICE_GUI_MUSIC_PLAY_ICON_SHIFT_X          (1)      /* 播放三角形质心偏左约 1.5 px，右移 1 px 光学居中；暂停与两侧键图标不移。 */

/* gui_service.h、view/gui_service_view.h、view/gui_service_view_settings.c、main/settings/gui_service_main_settings.c */
#define SERVICE_GUI_SETTINGS_VOLUME_SEGMENTS         (10U)    /* Settings 页音量分段柱格数（第 1..10 格对应 10%..100%）。 */
#define SERVICE_GUI_SETTINGS_AUTOLOCK_OPTIONS        (4U)     /* Settings 页自动锁屏四联档位数（Off / 1m / 3m / 5m）。 */
#define SERVICE_GUI_SETTINGS_CUSTOM_KEYS             (3U)     /* Settings 页自定义物理按键通道数（Key 1..3）。 */
#define SERVICE_GUI_SETTINGS_KEY_ACTION_COUNT        (7U)     /* Settings 页自定义按键动作文案表长度。 */
#define SERVICE_GUI_SETTINGS_ABOUT_ROWS              (5U)     /* Settings 页 About 卡片只读信息行数。 */
#define SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES        (40U)    /* About 每行只读右值最大文本字节数（含结尾 NUL）。 */

/* view/gui_service_view_settings.c、main/settings/gui_service_main_settings.c */
#define SERVICE_GUI_SETTINGS_VOL_BAR_UNLIT_OPA       (140U)   /* Settings 页未点亮音量分段柱 Muted 不透明度。 */

/* view/gui_service_view_settings.c */
#define SERVICE_GUI_SETTINGS_CARD_BG_OPA             (30U)    /* 分组卡片 Wash 背景不透明度。 */
#define SERVICE_GUI_SETTINGS_CARD_BORDER_OPA         (58U)    /* 分组卡片 Wash 边框不透明度。 */
#define SERVICE_GUI_SETTINGS_TRACK_BG_OPA            (136U)   /* 分段槽与步进器 Ground 暗底不透明度。 */
#define SERVICE_GUI_SETTINGS_TRACK_BORDER_OPA        (52U)    /* 分段槽与步进器 Wash 边框不透明度。 */
#define SERVICE_GUI_SETTINGS_DIVIDER_OPA             (36U)    /* 卡片内部行分隔线 Wash 不透明度。 */
#define SERVICE_GUI_SETTINGS_SUBTEXT_OPA             (212U)   /* 分组小标题与次级键名 Ink 不透明度。 */
#define SERVICE_GUI_SETTINGS_PRESSED_OPA             (80U)    /* 点按反馈 Wash 不透明度。 */
#define SERVICE_GUI_SETTINGS_BADGE_BG_OPA            (56U)    /* 页头 Session only 胶囊 Accent 背景不透明度。 */
#define SERVICE_GUI_SETTINGS_BADGE_BORDER_OPA        (200U)   /* 页头 Session only 胶囊 Accent 边框不透明度。 */
#define SERVICE_GUI_SETTINGS_STEP_BTN_BG_OPA         (44U)    /* 音量 -/+ 步进按钮 Wash 背景不透明度。 */
#define SERVICE_GUI_SETTINGS_STEP_BTN_BORDER_OPA     (60U)    /* 音量 -/+ 步进按钮 Wash 边框不透明度。 */
#define SERVICE_GUI_SETTINGS_ARROW_OPA               (200U)   /* 自定义按键左右箭头 Ink 不透明度。 */

/* main/settings/gui_service_main_settings.c */
#define SERVICE_GUI_SETTINGS_PILL_ACTIVE_BG_OPA      (64U)    /* 选中胶囊 Accent 背景不透明度。 */
#define SERVICE_GUI_SETTINGS_PILL_ACTIVE_BORDER_OPA  (196U)   /* 选中胶囊 Accent 边框不透明度。 */
#define SERVICE_GUI_SETTINGS_PILL_INACTIVE_TEXT_OPA  (184U)   /* 未选胶囊 Ink 文字不透明度。 */

#endif /* GUI_SERVICE_CONFIG_H */
