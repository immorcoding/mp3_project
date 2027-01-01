/**
 * @file books_app.h
 * @brief Books 应用私有步骤、书架快照与阅读需求和结果。
 */
#ifndef BOOKS_APP_H
#define BOOKS_APP_H

#include "APP/apps/books/books_config.h"
#include "APP/ui_cell/ui_cell.h"
#include "Service/filesystem/filesystem_types.h"

/** @brief 只有 READY 允许选书，数量为零表示目录为空。 */
typedef enum
{
    BOOKS_NO_CARD = 0,
    BOOKS_SCANNING,
    BOOKS_MISSING,
    BOOKS_READ_ERROR,
    BOOKS_READY
} Books_StateTypeDef;

/** @brief 由后台独写，GUI 整份读取。路径包含 Books/ 和扩展名，同名时仍能独立选择。 */
typedef struct
{
    Books_StateTypeDef State;
    uint32_t VolumeSequence;
    uint16_t Count;
    bool Overflow;
    char Paths[BOOKS_MAX_COUNT][SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U];
} Books_ShelfTypeDef;

/** @brief GUI 写最新选书需求，序号由 GUI 递增，卷序号和完整路径取自同一份书架。 */
typedef struct
{
    uint32_t VolumeSequence;
    uint32_t Serial;         /**< 选书会话，换书递增。 */
    uint32_t Revision;       /**< 会话内每次请求原文块递增，重排时不接收旧块。 */
    bool Identify;           /**< 空闲时复核首尾，实际翻页需求可覆盖。 */
    bool Short;              /**< 离架后只为待保存页临时取样，本步关闭 SD。 */
    bool IndexOnly;          /**< 解锁后恢复预取，无需再读已显示的正文块。 */
    bool OnShelf;            /**< 书架上发起的复核也要取消旧书预取，防止覆盖尚未处理的关闭需求。 */
    uint64_t Offset;         /**< 本次请求的原文字节起点。 */
    char Path[SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U];
} Books_SelectionTypeDef;

/** @brief 前台读到的原文块，只对同卷同序号的选书生效。 */
typedef struct
{
    uint32_t VolumeSequence;
    uint32_t Serial;         /**< 选书会话，换书递增。 */
    uint32_t Revision;       /**< 会话内每次请求原文块递增，重排时不接收旧块。 */
    bool Identify;
    uint32_t HeadCrc;
    uint32_t TailCrc;
    bool Available;           /**< 成功时 Length 可以为零，失败时不展示任何字节。 */
    bool Utf8Bom;             /**< 书首含 UTF-8 BOM，前导空行裁去后也保留标志。 */
    uint64_t Size;            /**< 原文件总字节数。 */
    uint64_t Offset;          /**< 当前块首字节在原文中的位置，含跳过的书首空行。 */
    uint32_t Length;          /**< Bytes 的有效字节数，含可能的 BOM 或半个字符。 */
    uint8_t Bytes[BOOKS_BLOCK_BYTES];
} Books_ResultTypeDef;

extern UiCellTypeDef books_shelf_cell;
extern UiCellTypeDef books_selection_cell;
extern UiCellTypeDef books_result_cell;
uint32_t books_foreground_step(void);
void books_foreground_init(void);
void books_boot_init(void);
void books_background_init(void);
uint32_t books_background_step(void);

#endif /* BOOKS_APP_H */
