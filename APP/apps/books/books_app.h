/**
 * @file books_app.h
 * @brief Books 应用私有步骤与面向 GUI 的整架快照。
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
    uint32_t Serial;
    char Path[SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U];
} Books_SelectionTypeDef;

/** @brief 前台核对结果，只对同卷同序号的选书生效。 */
typedef struct
{
    uint32_t VolumeSequence;
    uint32_t Serial;
    bool Available;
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
