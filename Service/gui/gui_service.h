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
    SERVICE_GUI_INPUT_BOOK_SELECT,               /**< 选书；param 为当前书架中的零基下标。 */
    SERVICE_GUI_INPUT_BOOK_BACK,                 /**< 离开阅读，返回书架。 */
    SERVICE_GUI_INPUT_BOOK_PREVIOUS,             /**< 正文上一页。 */
    SERVICE_GUI_INPUT_BOOK_NEXT,                 /**< 正文下一页。 */
    SERVICE_GUI_INPUT_BOOK_SIZE,                 /**< 选择阅读字号，param 为像素。 */
    SERVICE_GUI_INPUT_BOOK_SEEK_PRESS,          /**< 开始拖动，撤销尚未显示的旧跳转。 */
    SERVICE_GUI_INPUT_BOOK_SEEK,                /**< 松手后的全书进度，单位千分比。 */
    SERVICE_GUI_INPUT_BOOK_CHAPTER,             /**< 目录章号从一开始，零表示前言。 */
    SERVICE_GUI_INPUT_BOOK_NIGHT                 /**< 选择阅读主题，param 为 1 表示夜间，0 表示日间。 */
} Service_GUI_InputCommandTypeDef;

typedef struct
{
    Service_GUI_InputCommandTypeDef command; /**< 本圈命令；无点击为 NONE。 */
    uint16_t param;                    /**< BOOK_SELECT：书架下标。BOOK_CHAPTER：章号。BOOK_SEEK：千分比。BOOK_SIZE：像素。BOOK_NIGHT：夜间开关。QUEUE_SELECT：播放列表下标。SEEK_PRESS/DRAG/RELEASE：0..SERVICE_GUI_SEEK_SCALE 千分比。 */
} Service_GUI_InputTypeDef;

/** @brief 书架显示数据，调用时拷贝文字。书名与父目录均为 UTF-8。 */
typedef struct
{
    const char *Title;
    const char *Folder;  /**< Books 根目录的书传空指针。 */
    const char *Chapter; /**< 无记录时为空指针，否则为单行章名或状态。 */
    uint16_t Progress;   /**< 全书千分比，末页为满量程。 */
    uint16_t Index; /**< 原始架内下标，重排后仍以此值发 BOOK_SELECT。 */
} Service_GUI_BookTypeDef;

#define SERVICE_GUI_BOOKS_MAX 30U  /* 书架最多保留的控件组。 */

#define SERVICE_GUI_READER_SIZE_COUNT 4U

/**
 * @brief 将阅读菜单从零开始的档位换算为像素，供绘制和命令共用。
 * @param[in] index 选择的档位。
 * @return 有效像素数，超出菜单返回零。
 */
static inline uint16_t Service_GUI_ReaderPixels(unsigned index)
{
    return index < SERVICE_GUI_READER_SIZE_COUNT ? 14U + 2U * index : 0U;
}

/**
 * @brief 校验命令和持久化偏好是否属于当前菜单档位。
 * @param[in] pixels 需要校验的像素数。
 * @return 与某一可选档位相同时为真。
 */
static inline bool Service_GUI_ReaderSizeValid(uint16_t pixels)
{
    for (unsigned i = 0; i < SERVICE_GUI_READER_SIZE_COUNT; ++i)
    {
        if (pixels == Service_GUI_ReaderPixels(i))
        {
            return true;
        }
    }
    return false;
}

bool Service_GUI_BooksVisible(void);
Service_StatusTypeDef Service_GUI_ReadingNotice(const char *message);
Service_StatusTypeDef Service_GUI_BooksApply(const Service_GUI_BookTypeDef *items,
                                            uint16_t count, const char *summary, const char *message);
/** @brief 仅在 GUI 任务更新阅读层，TEXT 同步接收显式断行正文，OPENING 接收菜单书名。 */
typedef enum
{
    SERVICE_GUI_READER_CLOSED,
    SERVICE_GUI_READER_OPENING,
    SERVICE_GUI_READER_TEXT,
    SERVICE_GUI_READER_EMPTY,
    SERVICE_GUI_READER_ERROR,
    SERVICE_GUI_READER_NO_FONT
} Service_GUI_ReaderStateTypeDef;

/** @brief 只供 GUI 任务借用到下次切换阅读字号。码点对包含字偶距，行末后继为零。 */
typedef struct
{
    uint16_t Width;
    uint16_t Rows;
    uint16_t (*Advance)(uint32_t cp, uint32_t next);
} Service_GUI_ReaderMetricsTypeDef;

/** @brief GUI 任务独占的只读目录。标题回调仅可在本次阅读层关闭前按 1..Count 取用。 */
typedef struct
{
    uint16_t Count;
    uint16_t Current;     /**< 章号从一开始，零表示前言或无章。 */
    bool Preface;
    bool Single;
    uint16_t Progress;   /**< 页首在全书中的千分比，末页为满量程。 */
    const char *Status;  /**< 正在索引、无章或失败时的英文提示，有目录时为空指针。 */
    uint16_t (*At)(uint16_t progress);
    const char *(*Title)(uint16_t chapter);
} Service_GUI_ReaderNavigationTypeDef;

Service_StatusTypeDef Service_GUI_ReaderNavigation(const Service_GUI_ReaderNavigationTypeDef *state);
Service_StatusTypeDef Service_GUI_ReaderNight(bool night);
Service_StatusTypeDef Service_GUI_ReaderMeasure(uint8_t *pixels, Service_GUI_ReaderMetricsTypeDef *metrics);
Service_StatusTypeDef Service_GUI_ReaderOpening(const char *title, uint16_t rows, const char *body);
Service_StatusTypeDef Service_GUI_ReaderApply(Service_GUI_ReaderStateTypeDef state, const char *body);

Service_StatusTypeDef Service_GUI_Init(uint32_t notify_index);
Service_StatusTypeDef Service_GUI_ThemeApply(uint8_t id);
uint32_t Service_GUI_Process(void);
uint32_t Service_GUI_GetHeapPeak(void);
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

#endif /* GUI_SERVICE_H */
