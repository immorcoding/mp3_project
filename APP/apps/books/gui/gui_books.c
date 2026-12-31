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
    Books_ResultTypeDef Result;
    char Text[BOOKS_BLOCK_BYTES + 1U];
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
 * @brief 取消时本圈先撤下正文，清理需求可在下一圈重投或被新书直接覆盖。
 */
static void gui_books_close(void)
{
    if (gui.Selection.Path[0] != 0)
    {
        gui.Selection.Path[0] = 0;
        gui.Pending = true;
        (void)Service_GUI_ReaderApply(SERVICE_GUI_READER_CLOSED, NULL);
    }
}

/**
 * @brief 首块只在文件开头去掉 BOM。填入已接收的完整 UTF-8 字符，未到文件尾的残字留给下块。
 * @param[in] result 当前书籍的原文块。
 */
static void gui_books_text(const Books_ResultTypeDef *result)
{
    const uint8_t *src = result->Bytes;
    uint32_t start = (result->Offset == 0U && result->Length >= 3U && memcmp(src, "\xef\xbb\xbf", 3U) == 0) ? 3U : 0U;
    uint32_t pos = start;
    while (pos < result->Length)
    {
        uint8_t lead = src[pos];
        uint32_t width = lead < 0x80U ? 1U : (lead < 0xE0U ? 2U : (lead < 0xF0U ? 3U : 4U));
        bool valid = (lead != 0U) && ((lead < 0x80U) || ((lead >= 0xC2U) && (lead <= 0xF4U)));
        if (valid && (pos + width > result->Length))
        {
            if (result->Offset + result->Length < result->Size)
            {
                break;
            }
            valid = false;
        }
        for (uint32_t i = 1U; valid && (i < width); ++i)
        {
            uint8_t b = src[pos + i];
            valid = ((b & 0xC0U) == 0x80U) && ((i != 1U) ||
                (((lead != 0xE0U) || (b >= 0xA0U)) && ((lead != 0xEDU) || (b < 0xA0U)) &&
                 ((lead != 0xF0U) || (b >= 0x90U)) && ((lead != 0xF4U) || (b < 0x90U))));
        }
        if (valid)
        {
            memcpy(gui.Text + pos - start, src + pos, width);
            pos += width;
        }
        else
        {
            gui.Text[pos - start] = '?';
            ++pos;
        }
    }
    gui.Text[pos - start] = 0;
    (void)Service_GUI_ReaderApply(pos == start ? SERVICE_GUI_READER_EMPTY : SERVICE_GUI_READER_TEXT, gui.Text);
}

/**
 * @brief 新架使旧点击和选书结果失效。需求格正忙时下一帧重投，期间可用新选择覆盖。
 * @param[in] input 本圈 GUI 命令，可为空。
 */
void gui_books_step(const Service_GUI_InputTypeDef *input)
{
    if (ui_cell_read_if_changed(&books_shelf_cell, &gui.Shelf, &gui.ShelfSeen))
    {
        gui_books_close();
        gui_books_show();
    }
    else if (ui_cell_changed(&books_shelf_cell, gui.ShelfSeen))
    {
        /* 新卷快照尚未读到，本圈不能用旧架解释点击或接收旧结果。 */
        return;
    }
    else if ((input != NULL) && (input->command == SERVICE_GUI_INPUT_BOOK_BACK))
    {
        gui_books_close();
    }
    else if ((input != NULL) && (input->command == SERVICE_GUI_INPUT_BOOK_SELECT) &&
             (input->param < gui.Shelf.Count))
    {
        gui.Selection.Serial++;
        gui.Selection.VolumeSequence = gui.Shelf.VolumeSequence;
        strcpy(gui.Selection.Path, gui.Shelf.Paths[input->param]);
        gui.Pending = true;
        (void)Service_GUI_ReaderApply(SERVICE_GUI_READER_OPENING, NULL);
    }
    if (gui.Pending && ui_cell_try_write(&books_selection_cell, &gui.Selection))
    {
        gui.Pending = false;
    }
    if (ui_cell_read_if_changed(&books_result_cell, &gui.Result, &gui.ResultSeen) &&
        (gui.Selection.Path[0] != 0) && (gui.Result.VolumeSequence == gui.Shelf.VolumeSequence) &&
        (gui.Result.Serial == gui.Selection.Serial))
    {
        if (gui.Result.Available)
        {
            gui_books_text(&gui.Result);
        }
        else
        {
            (void)Service_GUI_ReaderApply(SERVICE_GUI_READER_ERROR, NULL);
        }
    }
}
