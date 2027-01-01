/**
 * @file books_app.c
 * @brief 在启动任务创建应用格子与扫描上下文。
 */
#include "APP/apps/books/books_app.h"
#include "APP/apps/books/books_index.h"

#include "APP/tasks/foreground/foreground_task.h"

#include <string.h>

_Static_assert(sizeof(Books_ShelfTypeDef) <= 8192U, "bookshelf exceeds ui_cell copy budget");
_Static_assert(sizeof(Books_ResultTypeDef) <= 8192U, "reader exceeds ui_cell copy budget");

UiCellTypeDef books_shelf_cell;
UiCellTypeDef books_selection_cell;
UiCellTypeDef books_result_cell;
static Books_SelectionTypeDef selection_storage __attribute__((section(BOOKS_DATA_SECTION)));
static Books_ResultTypeDef result_storage __attribute__((section(BOOKS_DATA_SECTION)));
static Books_ShelfTypeDef shelf_storage __attribute__((section(BOOKS_DATA_SECTION)));

/**
 * @brief Boot 单线程完成 NOLOAD 初始化，卷任务尚未挂载时显示无卡。不调用文件接口。
 */
void books_boot_init(void)
{
    memset(&shelf_storage, 0, sizeof(shelf_storage));
    ui_cell_init(&books_shelf_cell, &shelf_storage, sizeof(shelf_storage), NULL);
    memset(&selection_storage, 0, sizeof(selection_storage));
    memset(&result_storage, 0, sizeof(result_storage));
    ui_cell_init(&books_selection_cell, &selection_storage, sizeof(selection_storage), foreground_task_wake);
    ui_cell_init(&books_result_cell, &result_storage, sizeof(result_storage), NULL);
    books_index_boot();
    books_background_init();
    books_foreground_init();
}
