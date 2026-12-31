/**
 * @file gui_books.c
 * @brief 从同一份书架生成显示与选书路径。GUI 不访问卷或文件，不等待格子。
 */
#include "APP/apps/books/gui/gui_books.h"
#include "APP/apps/books/books_app.h"

#include <stdio.h>
#include <string.h>

_Static_assert(BOOKS_MAX_COUNT <= SERVICE_GUI_BOOKS_MAX, "GUI cannot display the entire bookshelf");

/** @brief 书架原始路径保留给选书，展示副本拆成标题与父目录。 */
typedef struct
{
    Books_ShelfTypeDef Shelf;
    Books_SelectionTypeDef Selection;
    Service_GUI_BookTypeDef Items[BOOKS_MAX_COUNT];
    char Labels[BOOKS_MAX_COUNT][SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U];
    uint32_t ShelfSeen;
    uint32_t ResultSeen;
    uint16_t Index;
    bool Pending;
} GuiBooks_StateTypeDef;

static GuiBooks_StateTypeDef gui __attribute__((section(BOOKS_DATA_SECTION)));

/**
 * @brief GUI 任务首次绘制前完整初始化 NOLOAD 副本。
 */
void gui_books_init(void)
{
    memset(&gui, 0, sizeof(gui));
}

/**
 * @brief 书架更换时重建显示文本，书名去掉末尾扩展名，根目录不重复展示 Books。
 */
static void gui_books_show(void)
{
    char summary[32] = "";
    const char *message = "";
    uint16_t count = gui.Shelf.Count;
    switch (gui.Shelf.State)
    {
        case BOOKS_NO_CARD:
            message = "No SD card\nInsert a card to continue";
            break;
        case BOOKS_SCANNING:
            message = "Scanning Books...";
            break;
        case BOOKS_MISSING:
            message = "Books folder not found\nCreate it on your SD card";
            break;
        case BOOKS_READ_ERROR:
            message = "Can't read Books\nCheck your SD card";
            break;
        case BOOKS_READY:
            (void)snprintf(summary, sizeof(summary), gui.Shelf.Overflow ? "Showing first %u" :
                           ((count == 1U) ? "%u book" : "%u books"), (unsigned)count);
            if (count == 0U)
            {
                message = "No books yet\nAdd TXT files to Books";
            }
            break;
    }
    for (uint16_t i = 0U; i < count; i++)
    {
        char *folder = strcpy(gui.Labels[i], gui.Shelf.Paths[i]);
        char *name = strrchr(folder, '/');
        *name++ = 0;
        char *ext = strrchr(name, '.');
        if ((ext != NULL) && (ext != name))
        {
            *ext = 0;
        }
        char *parent = strrchr(folder, '/');
        gui.Items[i].Title = name;
        gui.Items[i].Folder = (parent == NULL) ? "Unread" : parent + 1;
    }
    (void)Service_GUI_BooksApply(gui.Items, count, summary, message);
}

/**
 * @brief 新架使旧点击和选书结果失效。需求格正忙时下一帧重投，期间可用新选择覆盖。
 * @param[in] input 本圈 GUI 命令，可为空。
 */
void gui_books_step(const Service_GUI_InputTypeDef *input)
{
    if (ui_cell_read_if_changed(&books_shelf_cell, &gui.Shelf, &gui.ShelfSeen))
    {
        gui.Pending = false;
        gui.Selection.Path[0] = 0;
        gui_books_show();
    }
    else if ((input != NULL) && (input->command == SERVICE_GUI_INPUT_BOOK_SELECT) &&
             (input->param < gui.Shelf.Count))
    {
        gui.Index = input->param;
        gui.Selection.Serial++;
        gui.Selection.VolumeSequence = gui.Shelf.VolumeSequence;
        strcpy(gui.Selection.Path, gui.Shelf.Paths[gui.Index]);
        gui.Pending = true;
    }
    if (gui.Pending && ui_cell_try_write(&books_selection_cell, &gui.Selection))
    {
        gui.Pending = false;
    }
    Books_ResultTypeDef result;
    if (ui_cell_read_if_changed(&books_result_cell, &result, &gui.ResultSeen) &&
        (gui.Selection.Path[0] != 0) && (result.VolumeSequence == gui.Shelf.VolumeSequence) &&
        (result.Serial == gui.Selection.Serial))
    {
        (void)Service_GUI_BookSelect(gui.Index, result.Available, gui.Items[gui.Index].Folder);
    }
}
