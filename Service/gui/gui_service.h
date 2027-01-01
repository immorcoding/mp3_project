/**
  ******************************************************************************
  * @file    gui_service.h
  * @brief   GUI Service 公共 Interface。
  ******************************************************************************
  */

#ifndef GUI_SERVICE_H
#define GUI_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

#include "Service/service.h"
#include "Service/gui/gui_service_config.h"
#include "Platform/platform.h"
#include "Platform/lcd/platform_lcd.h"

#define SERVICE_GUI_QUEUE_NO_CURRENT  0xFFFFU  /* 无有效播放游标时 QueueApply 的 current_index。 */

#define SERVICE_GUI_THEME_DEFAULT   0U  /* 原外观：青蓝强调色，开壁纸、开 Music 毛玻璃。 */
#define SERVICE_GUI_THEME_SOLID     1U  /* 近黑纯色：关壁纸、关 Music 毛玻璃。 */
#define SERVICE_GUI_THEME_STARTUP   SERVICE_GUI_THEME_SOLID  /* 上电采用的外观。 */

#define SERVICE_GUI_WIDTH           PLATFORM_LCD_WIDTH  /* 当前产品 LCD 可见宽度，单位为像素。 */
#define SERVICE_GUI_HEIGHT          PLATFORM_LCD_HEIGHT  /* 当前产品 LCD 可见高度，单位为像素。 */

#define SERVICE_GUI_SEEK_SCALE      1000U  /* 进度条手势事件 param 的满量程（千分比）。 */

#define SERVICE_GUI_MUSIC_VINYL_DIAMETER   144U  /* 须与 MusicPlayerVinylImage 宽高一致，单位为像素。 */

typedef enum
{
    SERVICE_GUI_INPUT_NONE = 0U,                 /**< 本圈没有待处理点击。 */
    SERVICE_GUI_INPUT_MUSIC_QUEUE_SELECT,        /**< Queue 行点按；param 有效。 */
    SERVICE_GUI_INPUT_MUSIC_PREVIOUS,            /**< Now Playing 上一首。 */
    SERVICE_GUI_INPUT_MUSIC_PLAY_PAUSE,          /**< Now Playing 播放/暂停。 */
    SERVICE_GUI_INPUT_MUSIC_NEXT,                /**< Now Playing 下一首。 */
    SERVICE_GUI_INPUT_MUSIC_SEEK_PRESS,          /**< 进度条按下；param 为 0..SERVICE_GUI_SEEK_SCALE 千分比。 */
    SERVICE_GUI_INPUT_MUSIC_SEEK_DRAG,           /**< 进度条拖动中；param 为千分比。 */
    SERVICE_GUI_INPUT_MUSIC_SEEK_RELEASE,        /**< 进度条松手；param 为千分比。 */
    SERVICE_GUI_INPUT_MUSIC_SEEK_CANCEL,         /**< 进度条触摸丢失；param 为 0。 */
    SERVICE_GUI_INPUT_SETTINGS_APPEARANCE,       /**< Settings 外观选项点按；param 为 0(Solid) / 1(Default)。 */
    SERVICE_GUI_INPUT_SETTINGS_VOLUME_DOWN,      /**< Settings 音量减步进点按；param 为 0。 */
    SERVICE_GUI_INPUT_SETTINGS_VOLUME_UP,        /**< Settings 音量加步进点按；param 为 0。 */
    SERVICE_GUI_INPUT_SETTINGS_VOLUME_SEGMENT,   /**< Settings 音量分段柱点按；param 为 0..9（对应 10%..100%）。 */
    SERVICE_GUI_INPUT_SETTINGS_AUTOLOCK,         /**< Settings 自动锁屏四联胶囊点按；param 为 0..3（Off/1m/3m/5m）。 */
    SERVICE_GUI_INPUT_SETTINGS_KEY_PREV,         /**< Settings 自定义按键左箭头点按；param 为键槽下标 0..2（Key 1..3）。 */
    SERVICE_GUI_INPUT_SETTINGS_KEY_NEXT          /**< Settings 自定义按键右箭头或动作名点按；param 为键槽下标 0..2（Key 1..3）。 */
} Service_GUI_InputCommandTypeDef;

typedef struct
{
    Service_GUI_InputCommandTypeDef command; /**< 本圈命令；无点击为 NONE。 */
    uint16_t param;                    /**< QUEUE_SELECT：播放列表下标。SEEK_PRESS/DRAG/RELEASE：0..SERVICE_GUI_SEEK_SCALE 千分比。 */
} Service_GUI_InputTypeDef;

Service_StatusTypeDef Service_GUI_Init(uint32_t notify_index);
Service_StatusTypeDef Service_GUI_ThemeApply(uint8_t id);
uint32_t Service_GUI_Process(void);
uint16_t Service_GUI_QueueScrollLead(void);
Service_StatusTypeDef Service_GUI_ConsumeInput(Service_GUI_InputTypeDef *input);
Service_StatusTypeDef Service_GUI_TransportApply(bool playing);
Service_StatusTypeDef Service_GUI_ProgressApply(uint8_t percent);
Service_StatusTypeDef Service_GUI_SeekEnable(bool enabled);
Service_StatusTypeDef Service_GUI_SeekCancel(void);
Service_StatusTypeDef Service_GUI_TimeApply(uint32_t position_ms, uint32_t duration_ms);
Service_StatusTypeDef Service_GUI_StatusApply(const char *text);
Service_StatusTypeDef Service_GUI_SkipNoticeApply(uint32_t added);
Service_StatusTypeDef Service_GUI_StatusFlash(void);
Service_StatusTypeDef Service_GUI_TitleApply(const char *text, const char *artist);
Service_StatusTypeDef Service_GUI_VinylApply(bool playing, bool reset_angle);
Service_StatusTypeDef Service_GUI_QueueApply(
    const char **titles,
    const char **artists,
    uint16_t length,
    uint16_t window_index,
    uint16_t current_index);

/** @brief Settings 页外观与控件的纯显示参数（Service 层不依赖 APP 枚举）。 */
typedef struct
{
    bool appearance_default;                                   /**< false 表示 Solid，true 表示 Default。 */
    uint8_t volume_percent;                                    /**< 0..100 的系统音量百分比。 */
    uint8_t autolock_index;                                    /**< 0..3 对应 Off / 1m / 3m / 5m。 */
    uint8_t key_actions[SERVICE_GUI_SETTINGS_CUSTOM_KEYS];     /**< 3 个自定义按键动作下标 0..6。 */
    bool session_only;                                         /**< true 显示页头 Session only 胶囊，false 隐藏。 */
} Service_GUI_SettingsStateTypeDef;

Service_StatusTypeDef Service_GUI_SettingsApply(
    const Service_GUI_SettingsStateTypeDef *state);
bool Service_GUI_IsSettingsVisible(void);

/** @brief Settings 页 About 卡片 5 行只读状态的纯显示参数。 */
typedef struct
{
    char firmware[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES];       /**< Firmware 右值（提交号与构建类型）。 */
    char sd_card[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES];        /**< SD Card 右值（Ready / <容量> 或 No Card）。 */
    char internal_flash[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES]; /**< Internal Flash 右值（Ready 或 Unavailable）。 */
    bool internal_flash_accent;                                 /**< true 时 Internal Flash 右值用 Accent 强调色，否则 Ink。 */
    char mcu_temp[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES];       /**< MCU Temp 右值（如 41.8 C 或 --）。 */
    char touch_font[SERVICE_GUI_SETTINGS_ABOUT_TEXT_BYTES];     /**< Touch / Font 右值（如 OK / CJK 12px）。 */
} Service_GUI_SettingsAboutTypeDef;

Service_StatusTypeDef Service_GUI_SettingsAboutApply(
    const Service_GUI_SettingsAboutTypeDef *about);
bool Service_GUI_IsTouchAvailable(void);
bool Service_GUI_IsTrackFontCjkReady(void);

/** @brief GUI Service 当前顶层活动屏幕阶段。 */
typedef enum
{
    SERVICE_GUI_SCREEN_BOOT = 0U, /**< 未就绪或仍处于 Boot / BootReveal 启动视觉序列。 */
    SERVICE_GUI_SCREEN_LOCK,      /**< 当前处于 Lock 待机锁屏页。 */
    SERVICE_GUI_SCREEN_MAIN       /**< 当前处于 Main 主界面。 */
} Service_GUI_ScreenStateTypeDef;

Service_GUI_ScreenStateTypeDef Service_GUI_GetScreenState(void);
uint32_t Service_GUI_TouchActivityCount(void);
Service_StatusTypeDef Service_GUI_LockScreen(void);

#endif /* GUI_SERVICE_H */
