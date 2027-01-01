/**
 * @file gui_books.c
 * @brief 从同一份书架生成显示与选书路径。GUI 只读无锁卷状态，不访问文件，不等待格子。
 */
#include "APP/apps/books/gui/gui_books.h"
#include "APP/apps/books/books_app.h"
#include "APP/apps/books/gui/gui_reader.h"
#include "APP/apps/books/gui/gui_resume.h"
#include "APP/tasks/volume/volume_event.h"

#include <stdio.h>
#include <string.h>

_Static_assert(BOOKS_MAX_COUNT <= SERVICE_GUI_BOOKS_MAX, "GUI cannot display the entire bookshelf");

/** @brief 书架原始路径保留给选书，展示副本拆成标题与父目录。 */
typedef struct
{
    Books_ShelfTypeDef Shelf;
    Service_GUI_BookTypeDef Items[BOOKS_MAX_COUNT];
    char Labels[BOOKS_MAX_COUNT][SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U];
    const char *Titles[BOOKS_MAX_COUNT];
    uint64_t Order[BOOKS_MAX_COUNT];
    uint32_t ShelfSeen;
} GuiBooks_StateTypeDef;

static GuiBooks_StateTypeDef gui __attribute__((section(BOOKS_DATA_SECTION)));

/**
 * @brief GUI 任务首次绘制前完整初始化 NOLOAD 副本。
 */
void gui_books_init(void)
{
    memset(&gui, 0, sizeof(gui));
    gui_reader_init();
    gui_resume_init(&gui.Shelf);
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
        gui.Titles[i] = name;
        char *parent = strrchr(folder, '/');
        /* 只移动显示项，路径、身份和恢复位置始终按原始下标对应。相同顺序保持文件名排序。 */
        uint16_t at = i;
        while (at && (gui.Order[gui.Items[at - 1U].Index] < gui.Order[i]))
        {
            gui.Items[at] = gui.Items[at - 1U];
            --at;
        }
        const Books_PositionTypeDef *saved = gui_resume_saved(i);
        gui.Items[at] = (Service_GUI_BookTypeDef){
            .Title = name, .Folder = (parent == NULL) ? NULL : parent + 1, .Index = i,
            .Chapter = saved ? (saved->Preview.Chapter[0] ? saved->Preview.Chapter : "Chapter pending") : NULL,
            .Progress = saved ? saved->Preview.Progress : 0U
        };
    }
    (void)Service_GUI_BooksApply(gui.Items, count, summary, message);
}

/**
 * @brief 后台可能还在等卷闸，或者刚交出旧卷结果。用无锁状态立即撤架，不等待下一次发布。
 * @param[in] changed 是否取到了新的后台快照。
 * @return 已更换书架时为真，本圈不得再解释旧点击。
 */
static bool gui_books_refresh(bool changed)
{
    Volume_StatusTypeDef sd = volume_status(VOLUME_ID_SD);
    if (gui.Shelf.VolumeSequence != sd.Sequence)
    {
        gui.Shelf.VolumeSequence = sd.Sequence;
        gui.Shelf.State = sd.Mounted ? BOOKS_SCANNING : BOOKS_NO_CARD;
        gui.Shelf.Count = 0U;
        changed = true;
    }
    if (changed)
    {
        gui_reader_close();
        gui_resume_reset();
        memset(gui.Order, 0, sizeof(gui.Order));
        gui_books_show();
    }
    return changed;
}

/**
 * @brief 新架使旧点击和选书结果失效。需求格正忙时下一帧重投，期间可用新选择覆盖。
 * @param[in] input 本圈 GUI 命令，可为空。
 */
void gui_books_step(const Service_GUI_InputTypeDef *input)
{
    bool changed = ui_cell_read_if_changed(&books_shelf_cell, &gui.Shelf, &gui.ShelfSeen);
    if (gui_books_refresh(changed))
    {
        input = NULL;
    }
    else if (ui_cell_changed(&books_shelf_cell, gui.ShelfSeen))
    {
        /* 新卷快照尚未读到，本圈不能用旧架解释点击或接收旧结果。 */
        return;
    }
    else if ((input != NULL) && (input->command == SERVICE_GUI_INPUT_BOOK_BACK))
    {
        gui_resume_exit();
        gui_reader_close();
    }
    else if ((input != NULL) && (input->command == SERVICE_GUI_INPUT_BOOK_SELECT) &&
             (input->param < gui.Shelf.Count))
    {
        gui_resume_select(input->param);
        gui_reader_open(gui.Shelf.VolumeSequence, gui.Shelf.Paths[input->param], gui.Titles[input->param]);
    }
    bool updated = gui_resume_step();
    bool reorder = false;
    for (uint16_t i = 0U; updated && i < gui.Shelf.Count; ++i)
    {
        const Books_PositionTypeDef *saved = gui_resume_saved(i);
        uint64_t order = saved ? saved->Order : 0;
        if (gui.Order[i] != order)
        {
            gui.Order[i] = order;
            reorder = true;
        }
    }
    if (reorder)
    {
        gui_books_show();
    }
    gui_reader_step(input);
    /* 首屏解码字体与排版期间卷任务也可能抢占，交回 LVGL 绘制前再核一次。 */
    if (gui_books_refresh(false))
    {
        gui_reader_step(NULL);
    }
}
