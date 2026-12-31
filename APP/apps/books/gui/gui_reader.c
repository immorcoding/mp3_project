/**
 * @file gui_reader.c
 * @brief GUI 任务持有阅读位置。向前台提交绝对字节位置，每圈至多排一页。
 */
#include "APP/apps/books/gui/gui_reader.h"
#include "APP/apps/books/gui/gui_resume.h"
#include "APP/apps/books/books_app.h"
#include "APP/apps/books/books_page.h"

#include <string.h>

_Static_assert((BOOKS_LINE_GLYPHS + 1U) * 4U <= BOOKS_BLOCK_BYTES, "incomplete line exceeds carry space");

typedef struct
{
    uint64_t Start;
    uint64_t End;
} GuiReader_RangeTypeDef;

typedef struct
{
    Books_SelectionTypeDef Request;
    Books_ResultTypeDef Result;
    uint32_t Seen;
    bool Pending;
    bool Waiting;
    Service_GUI_ReaderMetricsTypeDef Metrics;
    uint8_t Window[2U * BOOKS_BLOCK_BYTES];
    uint64_t Offset;
    uint32_t Length;
    uint64_t Size;
    uint64_t First;
    uint64_t Anchor;
    uint64_t Stride;
    GuiReader_RangeTypeDef Current;
    GuiReader_RangeTypeDef Recent[BOOKS_RECENT_PAGES];
    uint32_t Cursor;
    Books_PageTypeDef Page;
    uint64_t Stop;  /**< 逆翻需找出恰好排到原页首的上一页。 */
    bool Active;
    bool Turns[BOOKS_PENDING_TURNS];
    uint32_t Head;
    uint32_t Count;
} GuiReader_StateTypeDef;

static GuiReader_StateTypeDef session __attribute__((section(BOOKS_DATA_SECTION)));
static uint64_t previous[BOOKS_CHECKPOINTS] __attribute__((section(BOOKS_DATA_SECTION)));

/**
 * @brief GUI 初次运行时整块初始化 NOLOAD。换书后只查新会话实际走过的桶。
 */
void gui_reader_init(void)
{
    memset(&session, 0, sizeof(session));
    memset(previous, 0, sizeof(previous));
}

/**
 * @brief 选书时舍弃旧页和手势，先显示可取消的打开提示。
 * @param[in] volume 当前书架卷号。
 * @param[in] path 同一份快照中的完整卷内路径。
 * @param[in] title 菜单中显示的原文书名。
 */
void gui_reader_open(uint32_t volume, const char *path, const char *title)
{
    uint32_t serial = session.Request.Serial + 1U;
    uint32_t seen = session.Seen;
    memset(&session, 0, sizeof(session));
    session.Seen = seen;
    session.Request.Serial = serial;
    session.Request.VolumeSequence = volume;
    strcpy(session.Request.Path, path);
    session.Pending = true;
    session.Waiting = true;
    (void)Service_GUI_ReaderApply(SERVICE_GUI_READER_OPENING, title);
}

/**
 * @brief 取消时本圈撤下正文，空路径释放前台令牌，需求格忙可重投。
 */
void gui_reader_close(void)
{
    if (session.Request.Path[0] != 0)
    {
        session.Request.Path[0] = 0;
        session.Waiting = false;
        session.Active = false;
        session.Count = 0U;
        session.Pending = true;
        (void)Service_GUI_ReaderApply(SERVICE_GUI_READER_CLOSED, NULL);
    }
}

/**
 * @brief 准备从一个已知页首向前排版，保留窗口内已有的数据。
 * @param[in] start 真实原文偏移。
 */
static void begin_page(uint64_t start)
{
    memset(&session.Page, 0, sizeof(session.Page));
    session.Page.Start = start;
    session.Page.End = start;
    session.Active = true;
    if ((start < session.Offset) || (start >= session.Offset + session.Length))
    {
        session.Offset = start;
        session.Length = 0U;
    }
}

/**
 * @brief 故障或空书时保留可见提示与返回路径，撤销等待中的翻页。
 * @param[in] state 要显示的提示类型。
 */
static void notice(Service_GUI_ReaderStateTypeDef state)
{
    session.Active = false;
    session.Count = 0U;
    session.Current = (GuiReader_RangeTypeDef){0};
    (void)Service_GUI_ReaderApply(state, NULL);
}

/**
 * @brief 仅用与最新需求匹配的回复扩充窗口。书首处理 BOM，后续块保留全部原文。
 */
static void receive_block(void)
{
    const Books_ResultTypeDef *result = &session.Result;
    const Books_SelectionTypeDef *request = &session.Request;
    if (!ui_cell_read_if_changed(&books_result_cell, &session.Result, &session.Seen) || result->Identify ||
        (result->VolumeSequence != request->VolumeSequence) || (result->Serial != request->Serial) ||
        (result->Revision != request->Revision))
    {
        return;
    }
    session.Waiting = false;
    if (!result->Available)
    {
        notice(SERVICE_GUI_READER_ERROR);
        return;
    }
    if (request->Revision == 0U)
    {
        session.Size = result->Size;
        session.Stride = result->Size / BOOKS_CHECKPOINTS + 1U;
        session.Offset = result->Offset;
        session.First = result->Offset;
        if ((result->Offset == 0U) && (result->Length >= 3U) && (memcmp(result->Bytes, "\xef\xbb\xbf", 3U) == 0))
        {
            session.First = 3U;
        }
        if (session.First == session.Size)
        {
            notice(SERVICE_GUI_READER_EMPTY);
            return;
        }
        if (Service_GUI_ReaderMeasure(&session.Metrics) != SERVICE_OK)
        {
            notice(SERVICE_GUI_READER_NO_FONT);
            return;
        }
    }
    if ((result->Size != session.Size) || (result->Offset != session.Offset + session.Length) ||
        (result->Length == 0U) || (result->Length > sizeof(session.Window) - session.Length))
    {
        notice(SERVICE_GUI_READER_ERROR);
        return;
    }
    memcpy(session.Window + session.Length, result->Bytes, result->Length);
    session.Length += result->Length;
    if (request->Revision == 0U)
    {
        /* 书架已核验时第一帧直接排已保存位置，不短暂绘制书首。 */
        uint64_t anchor;
        if (gui_resume_anchor(session.Size, &anchor) && (anchor > session.First) && (anchor < session.Size))
        {
            session.Anchor = anchor;
        }
        begin_page(session.Anchor ? session.Anchor : session.First);
    }
}

/**
 * @brief 逆翻先查近期完整页，再从所在桶首个页界的前一页顺排，绝不猜测字符边界。
 * @param[in] start 当前可见页首，严格大于书首。
 * @return 可信页首。第一桶或首个正文所在桶回到正文起点。
 */
static uint64_t previous_start(uint64_t start)
{
    for (uint32_t i = 0U; i < BOOKS_RECENT_PAGES; ++i)
    {
        if (session.Recent[i].End == start)
        {
            return session.Recent[i].Start;
        }
    }
    if ((session.Anchor != 0) && (start <= session.Anchor))
    {
        /* 尚未访问的前缀没有本会话检查点，只能从可信起点重排。 */
        return session.First;
    }
    uint32_t bucket = (uint32_t)(start / session.Stride);
    if ((session.Anchor != 0) && (bucket == session.Anchor / session.Stride))
    {
        return session.Anchor;
    }
    return bucket == session.First / session.Stride ? session.First : previous[bucket];
}

/**
 * @brief 依次处理已经松手的输入。抵达首末页时只消耗这一次，不环绕。
 */
static void start_turn(void)
{
    bool next = session.Turns[session.Head];
    session.Head = (session.Head + 1U) % BOOKS_PENDING_TURNS;
    --session.Count;
    if (next && (session.Current.End < session.Size))
    {
        session.Stop = 0U;
        begin_page(session.Current.End);
    }
    else if (!next && (session.Current.Start > session.First))
    {
        session.Stop = session.Current.Start;
        begin_page(previous_start(session.Stop));
    }
}

/**
 * @brief 一圈至多排一页或申请一块。中间重放页只登记页界，不提交给显示。
 */
static void layout_step(void)
{
    Books_PageTypeDef *page = &session.Page;
    uint32_t used = (uint32_t)(page->End - session.Offset);
    bool eof = session.Offset + session.Length == session.Size;
    uint32_t available = session.Length - used;
    if ((page->End < session.Anchor) && (session.Anchor <= session.Offset + session.Length))
    {
        available = (uint32_t)(session.Anchor - page->End);
        eof = true;
    }
    if (!books_page_feed(page, &session.Metrics, session.Window + used, available, eof))
    {
        /* 窗尾一块含未完成的行、跨块 CR 或半个字符，也允许立即逆翻而不再寻址。 */
        if (session.Length > BOOKS_BLOCK_BYTES)
        {
            uint32_t discard = session.Length - BOOKS_BLOCK_BYTES;
            session.Length = BOOKS_BLOCK_BYTES;
            memmove(session.Window, session.Window + discard, session.Length);
            session.Offset += discard;
        }
        session.Request.Offset = session.Offset + session.Length;
        ++session.Request.Revision;
        session.Pending = true;
        session.Waiting = true;
        return;
    }
    if ((page->End <= page->Start) || ((session.Stop != 0U) && (page->End > session.Stop)))
    {
        notice(SERVICE_GUI_READER_ERROR);
        return;
    }
    if (page->Length == 0U)
    {
        /* 仅余空行，末页仍是此前可见的一页。 */
        session.Active = false;
        session.Current.End = session.Size;
        return;
    }
    GuiReader_RangeTypeDef range = {page->Start, page->End};
    session.Recent[session.Cursor++ % BOOKS_RECENT_PAGES] = range;
    if ((page->End < session.Size) && (page->Start / session.Stride != page->End / session.Stride))
    {
        previous[page->End / session.Stride] = page->Start;
    }
    if (page->End < session.Stop)
    {
        begin_page(page->End);
        return;
    }
    session.Active = false;
    session.Current = range;
    gui_resume_visible(range.Start, session.Size);
    (void)Service_GUI_ReaderApply(SERVICE_GUI_READER_TEXT, page->Text);
}

/**
 * @brief 先收本圈输入，再采收原文、推进排版并重投暂忙的格子，GUI 从不等待。
 * @param[in] input 本圈触摸命令，可为空。
 */
void gui_reader_step(const Service_GUI_InputTypeDef *input)
{
    if ((input != NULL) && (session.Current.End != 0U) && (session.Request.Path[0] != 0) &&
        ((input->command == SERVICE_GUI_INPUT_BOOK_PREVIOUS) || (input->command == SERVICE_GUI_INPUT_BOOK_NEXT)) &&
        (session.Count < BOOKS_PENDING_TURNS))
    {
        gui_resume_moved();
        session.Turns[(session.Head + session.Count) % BOOKS_PENDING_TURNS] = input->command == SERVICE_GUI_INPUT_BOOK_NEXT;
        ++session.Count;
    }
    if (session.Waiting && !session.Pending)
    {
        receive_block();
    }
    uint64_t anchor;
    if (!session.Waiting && !session.Active && (session.Current.End != 0) && (session.Request.Path[0] != 0) &&
        gui_resume_anchor(session.Size, &anchor) && (anchor > session.First) && (anchor < session.Size))
    {
        session.Anchor = anchor;
        memset(session.Recent, 0, sizeof(session.Recent));
        session.Stop = 0;
        begin_page(anchor);
    }
    if (!session.Active && (session.Count != 0U))
    {
        start_turn();
    }
    if (session.Active && !session.Waiting)
    {
        layout_step();
    }
    if (session.Pending && ui_cell_try_write(&books_selection_cell, &session.Request))
    {
        session.Pending = false;
        gui_resume_interrupt();
    }
    else if (!session.Pending && !session.Waiting && !session.Active)
    {
        gui_resume_idle();
    }
}
