/**
 * @file gui_reader.c
 * @brief GUI 任务持有阅读位置。向前台提交绝对字节位置，每圈至多排一页。
 */
#include "APP/apps/books/gui/gui_reader.h"
#include "APP/apps/books/gui/gui_resume.h"
#include "APP/apps/books/books_app.h"
#include "APP/apps/books/books_index.h"
#include "APP/apps/books/books_page.h"

#include <string.h>

_Static_assert(2U * BOOKS_CHAPTERS < UINT16_MAX, "reader chapter numbers exceed GUI input range");
_Static_assert((BOOKS_LINE_GLYPHS + 1U) * 4U + BOOKS_ENCODING_PROBE_BYTES <= BOOKS_BLOCK_BYTES,
               "incomplete line and encoding probe exceed carry space");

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
    uint8_t ActivePixels; /**< 本书实际使用的字号，临时回退不修改跨书偏好。 */
    Service_GUI_ReaderMetricsTypeDef Metrics;
    uint8_t Window[2U * BOOKS_BLOCK_BYTES];
    uint64_t Offset;
    bool LineStart; /**< 窗口首字节紧跟原文换行。 */
    uint32_t Length;
    uint64_t Size;
    uint64_t First;
    uint64_t BlankTail;   /**< 已证实直到文件末尾都只有空行时的起点。 */
    bool Paused;
    bool IndexStarted;
    Books_IndexTypeDef Index;
    uint32_t IndexSeen;
    Books_EncodingTypeDef Encoding;
    uint64_t Stride;
    uint64_t Limit;       /**< 本页不能越过下一章首或本次重排锚点。 */
    uint64_t Anchor;
    uint64_t Rewind;      /**< 上次会话保留的邻近原文检查点，不假定与本次字号页界相同。 */
    uint8_t Known[BOOKS_CHECKPOINTS / 8U];
    char Heading[5U * BOOKS_TITLE_GLYPHS + 1U];
    uint16_t HeadingRows;
    GuiReader_RangeTypeDef Current;
    GuiReader_RangeTypeDef Recent[BOOKS_RECENT_PAGES];
    uint32_t Cursor;
    Books_PageTypeDef Page;
    uint64_t Seek;  /**< 非零时排到包含目标字节的页面，值为该字节的开后界。 */
    bool Align;     /**< 尚无索引可借用，首个窗口需要确认编码边界。 */
    uint64_t Stop;  /**< 逆翻需找出恰好排到原页首的上一页。 */
    bool Active;
    bool Turns[BOOKS_PENDING_TURNS];
    uint32_t Head;
    uint32_t Count;
} GuiReader_StateTypeDef;

typedef struct
{
    uint8_t Pixels;
    uint8_t Changed;
    bool Restored;
    bool Night;
} GuiReader_PreferencesTypeDef;

static GuiReader_PreferencesTypeDef preferences __attribute__((section(BOOKS_DATA_SECTION)));
static GuiReader_StateTypeDef session __attribute__((section(BOOKS_DATA_SECTION)));
static uint64_t previous[BOOKS_CHECKPOINTS] __attribute__((section(BOOKS_DATA_SECTION)));

/**
 * @brief GUI 初次运行时整块初始化 NOLOAD。换书后只查新会话实际走过的桶。
 */
void gui_reader_init(void)
{
    memset(&session, 0, sizeof(session));
    memset(previous, 0, sizeof(previous));
    preferences = (GuiReader_PreferencesTypeDef){.Pixels = BOOKS_READER_DEFAULT};
    (void)Service_GUI_ReaderNight(false);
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
 * @brief 二分确定给定原文位置之后的第一个章首。序章之前返回零，末章中返回总章数。
 * @param[in] position 原文位置。
 * @return 首个严格晚于该位置的零基目录下标或总章数。
 */
static uint32_t next_chapter(uint64_t position)
{
    uint32_t lo = 0U;
    uint32_t hi = session.Index.Count;
    while (lo < hi)
    {
        uint32_t mid = lo + (hi - lo) / 2U;
        if (session.Index.Entries[mid].Start <= position)
        {
            lo = mid + 1U;
        }
        else
        {
            hi = mid;
        }
    }
    return lo;
}

/**
 * @brief GUI 任务从已完成的只读索引借用单行标题，切书前撤销导航。
 * @param[in] chapter 自一开始的章节号。
 * @return UTF-8 标题，仅本册有效。无效章号返回空串。
 */
static const char *chapter_title(uint16_t chapter)
{
    return chapter && chapter <= session.Index.Count ? session.Index.Entries[chapter - 1U].Title : "";
}

/**
 * @brief 滑块目标以实际原文字节计，百分之百落在最后一个字节。
 * @param[in] progress 千分比，最大 SERVICE_GUI_SEEK_SCALE。
 * @return 包含目标的原文字节位置。
 */
static uint64_t progress_target(uint16_t progress)
{
    uint64_t target = (session.Size - session.First) * progress / SERVICE_GUI_SEEK_SCALE;
    return progress == SERVICE_GUI_SEEK_SCALE ? session.Size - 1U : session.First + target;
}

/**
 * @brief GUI 预览拖动落点，只查只读目录，不发文件需求。
 * @param[in] progress 目标千分比。
 * @return 章节号，前言或无章为零。
 */
static uint16_t chapter_at(uint16_t progress)
{
    return next_chapter(progress_target(progress));
}

static uint64_t rewind_start(uint64_t start);

/**
 * @brief 只发布稳定可见页的导航数据，逆翻和定位过程中的中间页不改变当前章。
 */
static void publish_navigation(void)
{
    Service_GUI_ReaderNavigationTypeDef state = {
        .Count = session.Index.Count,
        .Current = next_chapter(session.Current.Start),
        .Preface = session.Index.Count && (session.Index.Entries[0].Start > session.First),
        .Single = session.Current.Start == session.First && session.Current.End == session.Size,
        .Progress = session.Current.End == session.Size ? SERVICE_GUI_SEEK_SCALE :
            (session.Current.Start - session.First) * SERVICE_GUI_SEEK_SCALE / (session.Size - session.First),
        .Status = session.Index.State == BOOKS_INDEX_PENDING ? "Indexing..." :
                  session.Index.State == BOOKS_INDEX_EMPTY ? "No chapters found" :
                  session.Index.State == BOOKS_INDEX_ERROR ? "Index unavailable" : NULL,
        .At = chapter_at,
        .Title = chapter_title
    };
    (void)Service_GUI_ReaderNavigation(&state);
    const char *chapter = state.Current ? chapter_title(state.Current) :
                          (state.Status ? state.Status : "Preface");
    gui_resume_visible(session.Current.Start, session.Size, session.Encoding, rewind_start(session.Current.Start),
                       state.Progress, session.Index.State == BOOKS_INDEX_PENDING ? "" : chapter);
}

/**
 * @brief 用与正文一致的断行规则试排已转为 UTF-8 的章名。至少保留一行正文，不合适则按原文正常排。
 * @param[in] entry 当前章的原文范围和目录标题。
 */
static void prepare_heading(const Books_ChapterTypeDef *entry)
{
    Books_PageTypeDef *page = &session.Page;
    size_t length = strlen(entry->Title);
    Service_GUI_ReaderMetricsTypeDef metrics = session.Metrics;
    if (metrics.Rows < 2U)
    {
        return;
    }
    --metrics.Rows;
    page->Encoding = BOOKS_ENCODING_UTF8;
    strcpy(session.Heading, entry->Title);
    if (entry->Split)
    {
        session.Heading[entry->Split] = '\n';
    }
    if (books_page_feed(page, &metrics, (const uint8_t *)session.Heading, length, true) &&
        (page->End == page->Start + length) && (page->Length < sizeof(session.Heading)))
    {
        session.HeadingRows = page->Rows;
        strcpy(session.Heading, page->Text);
    }
    memset(page, 0, sizeof(*page));
    page->Start = entry->Start;
    page->End = session.HeadingRows ? entry->Body : entry->Start;
}

/**
 * @brief 找出与已知章首相容的邻近字符起点。必须位于正文起点之后才读取已填写的回退量。
 * @param[in] boundary 原文整块位置。
 * @param[in] first 所在章起点或全书起点。
 * @return 已有可信字符边界时返回该边界，否则返回原始块首，交给首次读取再校正。
 */
static uint64_t aligned_start(uint64_t boundary, uint64_t first)
{
    if (boundary <= first)
    {
        return first;
    }
    uint32_t block = boundary / BOOKS_BLOCK_BYTES;
    if (session.Index.Marks && block < BOOKS_MARKS)
    {
        return boundary - session.Index.Marks[block];
    }
    return boundary;
}

/**
 * @brief 只在深跳锚点以前、未逐页经过的区段插入可重现的回放边界。正反向使用同一组分段。
 * @param[in] position 当前真实页首。
 * @param[in] next 该位置之后的第一章下标。
 * @param[in] forward 正排时找后一个分界，反查时找前一个。
 * @return 与章名和跳转区间相容的边界，零表示仍从章首或原有锚点排版。
 */
static uint64_t replay_boundary(uint64_t position, uint32_t next, bool forward)
{
    uint64_t cutoff = session.Rewind ? session.Rewind : session.Anchor;
    if (!session.Index.Marks || position > cutoff || (forward && position == cutoff))
    {
        return 0;
    }
    uint64_t first = next ? session.Index.Entries[next - 1U].Body : session.First;
    uint64_t end = next < session.Index.Count ? session.Index.Entries[next].Start : session.Size;
    uint64_t step = BOOKS_PREFETCH_BYTES;
    if (end - first <= 2U * step)
    {
        /* 普通短章从章首重排，确保目录直达后逆翻仍与顺读时相同。 */
        return 0;
    }
    uint64_t raw = (position / step + forward) * step;
    if (!raw || raw >= session.Size || raw / BOOKS_BLOCK_BYTES >= BOOKS_MARKS)
    {
        return 0;
    }
    uint64_t mark = aligned_start(raw, first);
    /* 多字节字符可使实际分界略早于整块位置。当前恰在分界时必须越过它。 */
    if (forward && mark <= position)
    {
        raw += step;
    }
    else if (!forward && mark >= position)
    {
        raw -= step;
    }
    if (raw >= session.Size || raw / BOOKS_BLOCK_BYTES >= BOOKS_MARKS)
    {
        return 0;
    }
    mark = aligned_start(raw, first);
    return mark > first && mark < cutoff ? mark : 0U;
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
    uint32_t next = next_chapter(start);
    const Books_ChapterTypeDef *entries = session.Index.Entries;
    session.Limit = next < session.Index.Count ? entries[next].Start : session.Size;
    if ((start < session.Anchor) && (session.Anchor < session.Limit))
    {
        session.Limit = session.Anchor;
    }
    if ((start < session.Rewind) && (session.Rewind < session.Limit))
    {
        session.Limit = session.Rewind;
    }
    if (session.Stop && session.Stop < session.Limit)
    {
        session.Limit = session.Stop;
    }
    uint64_t cut = replay_boundary(start, next, true);
    if (cut > start && cut < session.Limit)
    {
        session.Limit = cut;
    }
    session.HeadingRows = 0U;
    if (next && (entries[next - 1U].Start == start))
    {
        prepare_heading(&entries[next - 1U]);
    }
    if ((session.Page.End < session.Offset) || (session.Page.End > session.Offset + session.Length))
    {
        session.Offset = session.Page.End;
        session.LineStart = session.Page.End == session.First;
        session.Length = 0U;
    }
}

/**
 * @brief 目录补齐时以可见页首为锚点，落在章名内则完整呈现章名。新旧页界不混用。
 * @param[in] anchor 已核实的原文字符边界。
 */
static void reflow(uint64_t anchor)
{
    uint32_t next = next_chapter(anchor);
    if (next && (anchor < session.Index.Entries[next - 1U].Body))
    {
        anchor = session.Index.Entries[next - 1U].Start;
    }
    /* 在索引尚未完成时保存的检查点可能位于标题内部，不能让章名跨过排版上界。 */
    uint32_t prior = next_chapter(session.Rewind);
    if (prior && (session.Rewind <= session.Index.Entries[prior - 1U].Body))
    {
        session.Rewind = session.Index.Entries[prior - 1U].Start;
    }
    if ((session.Rewind <= session.First) || (session.Rewind >= anchor))
    {
        session.Rewind = 0;
    }
    session.Anchor = anchor;
    session.Seek = 0U;
    session.Align = false;
    session.Stop = 0U;
    session.Cursor = 0U;
    memset(session.Recent, 0, sizeof(session.Recent));
    memset(session.Known, 0, sizeof(session.Known));
    session.Pending = false;
    session.Waiting = false;
    begin_page(anchor);
}

/**
 * @brief 首尾都按整页交付。短章从章首顺排，深处从后台顺读得到的邻近边界开始。
 * @param[in] target 需要包含的原文字节，已限定在本书内。
 */
static void seek_page(uint64_t target)
{
    uint32_t current = next_chapter(target);
    uint64_t first = current ? session.Index.Entries[current - 1U].Start : session.First;
    uint64_t anchor = first;
    bool align = false;
    session.Rewind = 0U;
    uint64_t end = current < session.Index.Count ? session.Index.Entries[current].Start : session.Size;
    if (target - first > 2U * BOOKS_BLOCK_BYTES && end - first > 2U * BOOKS_PREFETCH_BYTES)
    {
        uint64_t block = (target - BOOKS_BLOCK_BYTES / 2U) / BOOKS_BLOCK_BYTES;
        if (session.Index.Marks && (block < BOOKS_MARKS))
        {
            anchor = aligned_start(block * BOOKS_BLOCK_BYTES, first);
            session.Rewind = aligned_start((block - 1U) * BOOKS_BLOCK_BYTES, first);
        }
        else if (session.Encoding != BOOKS_ENCODING_UNKNOWN)
        {
            anchor = block * BOOKS_BLOCK_BYTES;
            align = true;
        }
    }
    reflow(anchor);
    session.Seek = target + 1U;
    session.Align = align && (session.Anchor != first);
}

/**
 * @brief 索引尚未发布时只采信不可能是续字节且不是 LF 的位置。全块均有歧义就回看前一块。
 * @return 已找到可信起点时为真，等待取块或重新定位时为假。
 */
static bool align_window(void)
{
    uint64_t goal = session.Stop ? session.Stop : session.Seek;
    uint32_t limit = session.Length;
    if (session.Offset + limit > goal)
    {
        limit = goal - session.Offset;
    }
    for (uint32_t i = (uint32_t)(session.Page.Start - session.Offset); i < limit; ++i)
    {
        uint8_t b = session.Window[i];
        bool safe = session.Encoding == BOOKS_ENCODING_UTF8 ? ((b & 0xC0U) != 0x80U) : (b < 0x40U);
        if (safe && (b != '\n'))
        {
            if (session.Stop)
            {
                /* 深跳前尚未遍历过的区间，用原有检查点保存本段起点，正翻也在这里切页。 */
                uint64_t cut = session.Offset + i;
                uint32_t bucket = cut / session.Stride;
                previous[bucket] = cut;
                session.Known[bucket / 8U] |= 1U << (bucket % 8U);
                session.Align = false;
                begin_page(cut);
            }
            else
            {
                reflow(session.Offset + i);
                session.Seek = goal;
            }
            return true;
        }
    }
    if (session.Offset + limit > session.Page.Start)
    {
        uint64_t start = session.Page.Start;
        uint64_t prior = start > session.First + BOOKS_BLOCK_BYTES ? start - BOOKS_BLOCK_BYTES : session.First;
        if (session.Stop)
        {
            begin_page(prior);
        }
        else
        {
            reflow(prior);
            session.Seek = goal;
        }
        session.Align = prior != session.First;
    }
    return false;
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
 * @brief 仅用与最新需求匹配的回复扩充窗口。由书首结果保留零偏移处的 BOM 判定。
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
        if (session.Stride < sizeof(session.Window))
        {
            session.Stride = sizeof(session.Window);
        }
        session.Offset = result->Offset;
        session.First = result->Offset;
        if (result->Utf8Bom)
        {
            session.Encoding = BOOKS_ENCODING_UTF8;
            if (result->Offset == 0U)
            {
                session.First = 3U;
            }
        }
        if (session.First == session.Size)
        {
            notice(SERVICE_GUI_READER_EMPTY);
            return;
        }
        session.ActivePixels = preferences.Pixels;
        if (Service_GUI_ReaderMeasure(&session.ActivePixels, &session.Metrics) != SERVICE_OK)
        {
            notice(SERVICE_GUI_READER_NO_FONT);
            return;
        }
        if (session.ActivePixels != preferences.Pixels)
        {
            gui_resume_warn("Font size unavailable");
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
        if (gui_resume_anchor(session.Size, &anchor, &session.Encoding, &session.Rewind) &&
            (anchor > session.First) && (anchor < session.Size))
        {
            reflow(anchor);
        }
        else
        {
            begin_page(session.First);
        }
    }
}

/**
 * @brief 逆翻先查近期完整页，再从所在桶首个页界的前一页顺排，绝不猜测字符边界。
 * @param[in] start 当前可见页首，严格大于书首。
 * @return 可信页首或需经 Align 核实的邻近原文位置。第一桶从正文起点排。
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
    uint32_t bucket = (uint32_t)(start / session.Stride);
    if ((session.Known[bucket / 8U] & (1U << (bucket % 8U))) && (previous[bucket] < start))
    {
        return previous[bucket];
    }
    uint32_t next = next_chapter(start - 1U);
    uint64_t chapter = next ? session.Index.Entries[next - 1U].Start : session.First;
    if ((session.Rewind > chapter) && (session.Rewind < start))
    {
        chapter = session.Rewind;
    }
    uint64_t cut = replay_boundary(start, next, false);
    if (cut > chapter && cut < start)
    {
        chapter = cut;
    }
    if (session.Anchor > chapter && session.Anchor < start)
    {
        chapter = session.Anchor;
    }
    if (!session.Index.Marks && start <= session.Anchor && session.Encoding != BOOKS_ENCODING_UNKNOWN &&
        start - chapter > 2U * BOOKS_PREFETCH_BYTES)
    {
        /* 越过近期历史后重用邻近分段点，不在走过的范围另起一段。 */
        while (bucket && start - bucket * session.Stride < 2U * BOOKS_PREFETCH_BYTES)
        {
            --bucket;
            if ((session.Known[bucket / 8U] & (1U << (bucket % 8U))) && previous[bucket] > chapter)
            {
                return previous[bucket];
            }
        }
        /* 另留一个窗口做字符对齐，避免相邻两段的起点挤入同一个检查点区间。 */
        session.Align = true;
        return start - BOOKS_PREFETCH_BYTES - sizeof(session.Window);
    }
    return chapter;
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
        gui_resume_moved();
        session.Stop = 0U;
        begin_page(session.Current.End);
    }
    else if (!next && (session.Current.Start > session.First))
    {
        gui_resume_moved();
        session.Stop = session.Current.Start;
        begin_page(previous_start(session.Stop));
    }
}

/**
 * @brief 从近期实际经过的页界中留一个邻近起点，避免恢复后第一次逆翻从书首重排。
 * @param[in] start 确定要显示的页首。
 * @return 最多回看近期 24 页的起点，未走过时尽量沿用本次恢复的检查点。
 */
static uint64_t rewind_start(uint64_t start)
{
    uint64_t earliest = start;
    for (unsigned i = 1U; i <= 24U && i < session.Cursor; ++i)
    {
        uint32_t slot = (session.Cursor - i - 1U) % BOOKS_RECENT_PAGES;
        if (session.Recent[slot].Start < earliest)
        {
            earliest = session.Recent[slot].Start;
        }
    }
    if (session.Cursor <= 24U && session.Rewind && (session.Rewind < earliest))
    {
        earliest = session.Rewind;
    }
    return earliest < start ? earliest : 0U;
}

/**
 * @brief 一圈至多排一页或申请一块。中间重放页只登记页界，不提交给显示。
 */
static void layout_step(void)
{
    Books_PageTypeDef *page = &session.Page;
    uint32_t used = (uint32_t)(page->End - session.Offset);
    if (page->End < session.Offset || used > session.Length || page->End > session.Limit)
    {
        notice(SERVICE_GUI_READER_ERROR);
        return;
    }
    /* 探测与章头始终看实际原文。字号锚点等局部上界可以截在自然段中间，只裁断排版。 */
    uint32_t length = session.Length - used;
    if (!session.Index.Marks && page->End < session.Anchor)
    {
        /* 原文窗口至多跨两个区间。正向重走时也在逆翻确定的分段点截页。 */
        uint32_t last_bucket = (page->End + length) / session.Stride;
        for (uint32_t i = page->End / session.Stride; i <= last_bucket; ++i)
        {
            if ((session.Known[i / 8U] & (1U << (i % 8U))) && previous[i] > page->End &&
                previous[i] < session.Limit)
            {
                session.Limit = previous[i];
            }
        }
    }
    bool last = page->End + length == session.Size;
    const uint8_t *src = session.Window + used;
    if (session.Encoding == BOOKS_ENCODING_UNKNOWN)
    {
        uint32_t shared;
        session.Encoding = books_probe_encoding(src, length, last, &shared);
        if (session.Encoding == BOOKS_ENCODING_UNKNOWN)
        {
            length = shared;
        }
    }
    if (session.Index.State == BOOKS_INDEX_PENDING && length)
    {
        bool first = page->End == session.First || (used ? src[-1] == '\n' || src[-1] == '\r' : session.LineStart);
        const Books_ChapterTypeDef *entry = books_chapters_preview(session.Encoding, src, &length, page->End, first, last);
        if (entry && entry->Start == page->Start && entry->Body <= session.Limit)
        {
            prepare_heading(entry);
            uint32_t title = page->End - page->Start;
            src += title;
            length -= title;
            if (title)
            {
                entry = books_chapters_preview(session.Encoding, src, &length, page->End, true, last);
            }
        }
        if (entry && entry->Start > page->Start && entry->Start < session.Limit)
        {
            session.Limit = entry->Start;
        }
    }
    bool eof = page->End + length >= session.Limit;
    if (eof)
    {
        length = session.Limit - page->End;
    }
    Service_GUI_ReaderMetricsTypeDef metrics = session.Metrics;
    metrics.Rows -= session.HeadingRows;
    page->Encoding = session.Encoding;
    if (!books_page_feed(page, &metrics, src, length, eof))
    {
        /* 窗尾一块含未完成的行、跨块 CR 或半个字符，也允许立即逆翻而不再寻址。 */
        if (session.Length > BOOKS_BLOCK_BYTES)
        {
            uint32_t discard = session.Length - BOOKS_BLOCK_BYTES;
            session.LineStart = (session.Window[discard - 1U] == '\n') || (session.Window[discard - 1U] == '\r');
            session.Length = BOOKS_BLOCK_BYTES;
            memmove(session.Window, session.Window + discard, session.Length);
            session.Offset += discard;
        }
        /* 随机跳入时多看前一字节，软折行不能冒充自然段首。 */
        if (!session.Length && session.Index.State == BOOKS_INDEX_PENDING && session.Offset > session.First)
        {
            --session.Offset;
        }
        session.Request.IndexOnly = false;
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
    if (!page->Length && !session.HeadingRows)
    {
        /* 上页恰好排满，余下仅有空行。越过空白延续本次翻页，逆向则找回上一完整页。 */
        if (page->End == session.Size || page->End == session.BlankTail)
        {
            session.BlankTail = page->Start;
        }
        if (((session.Stop && page->End == session.Stop) || (session.Seek && page->End == session.Size)) &&
            (page->Start > session.First))
        {
            session.Stop = page->Start;
            session.Seek = 0;
            begin_page(previous_start(session.Stop));
        }
        else if (page->End < session.Size)
        {
            begin_page(page->End);
        }
        else
        {
            session.Active = false;
            session.Current.End = session.Size;
            publish_navigation();
        }
        return;
    }
    GuiReader_RangeTypeDef range = {page->Start, page->End};
    if (session.BlankTail && range.End >= session.BlankTail)
    {
        range.End = session.Size;
    }
    session.Recent[session.Cursor++ % BOOKS_RECENT_PAGES] = range;
    if ((session.Index.Marks || page->End > session.Anchor) && (page->End < session.Size) &&
        (page->Start / session.Stride != page->End / session.Stride))
    {
        uint32_t bucket = (uint32_t)(page->End / session.Stride);
        previous[bucket] = page->Start;
        session.Known[bucket / 8U] |= 1U << (bucket % 8U);
    }
    if ((range.End < session.Stop) || (range.End < session.Seek))
    {
        begin_page(page->End);
        return;
    }
    session.Active = false;
    session.Seek = 0;
    session.Current = range;
    publish_navigation();
    if (session.HeadingRows)
    {
        (void)Service_GUI_ReaderOpening(session.Heading, session.HeadingRows, page->Text);
    }
    else
    {
        (void)Service_GUI_ReaderApply(SERVICE_GUI_READER_TEXT, page->Text);
    }
}

/**
 * @brief 首次恢复只补齐尚未手动选择的字段。换档保留最后可见页首，不接着排正在读取的页。
 * @param[in] input 本圈 GUI 输入，可为空。
 */
static void reader_preferences(const Service_GUI_InputTypeDef *input)
{
    bool visible = session.Current.End && session.Request.Path[0];
    uint8_t pixels = session.ActivePixels;
    bool night = preferences.Night;
    uint8_t changed = 0;
    uint8_t saved_pixels;
    bool saved_night;
    if (!preferences.Restored && (visible || !session.Active) && gui_resume_preferences(&saved_pixels, &saved_night))
    {
        preferences.Restored = true;
        if (!(preferences.Changed & BOOKS_PREF_SIZE))
        {
            preferences.Pixels = saved_pixels;
            pixels = saved_pixels;
        }
        if (!(preferences.Changed & BOOKS_PREF_NIGHT))
        {
            night = saved_night;
        }
    }
    if (visible && input)
    {
        if ((input->command == SERVICE_GUI_INPUT_BOOK_SIZE) &&
            Service_GUI_ReaderSizeValid(input->param))
        {
            pixels = (uint8_t)input->param;
            changed = BOOKS_PREF_SIZE;
        }
        else if (input->command == SERVICE_GUI_INPUT_BOOK_NIGHT)
        {
            night = input->param != 0U;
            changed = BOOKS_PREF_NIGHT;
        }
    }
    if (night != preferences.Night)
    {
        (void)Service_GUI_ReaderNight(night);
        preferences.Night = night;
    }
    if (visible && (pixels != session.ActivePixels))
    {
        if (Service_GUI_ReaderMeasure(&pixels, &session.Metrics) == SERVICE_OK && pixels != session.ActivePixels)
        {
            session.ActivePixels = pixels;
            session.Count = 0;
            session.Rewind = rewind_start(session.Current.Start);
            reflow(session.Current.Start);
        }
        else
        {
            changed &= ~BOOKS_PREF_SIZE;
            gui_resume_warn("Font size unavailable");
        }
    }
    if (changed & BOOKS_PREF_SIZE)
    {
        preferences.Pixels = session.ActivePixels;
    }
    if (changed)
    {
        preferences.Changed |= changed;
        gui_resume_set_preferences(preferences.Pixels, night, changed);
    }
}

/**
 * @brief 按原文位置解释本次导航。新拖动按下时即撤销旧定位，手指移动仅预览，松手后一次提交。
 * @param[in] input 本圈已取出的 GUI 命令，可为空。
 */
static void reader_navigation(const Service_GUI_InputTypeDef *input)
{
    if (!input || !session.Current.End || !session.Request.Path[0])
    {
        return;
    }
    bool single = session.Current.Start == session.First && session.Current.End == session.Size;
    if (input->command == SERVICE_GUI_INPUT_BOOK_SEEK_PRESS && !single)
    {
        session.Count = 0;
        if (session.Active)
        {
            session.Rewind = 0;
            reflow(session.Current.Start);
        }
    }
    else if (input->command == SERVICE_GUI_INPUT_BOOK_SEEK && !single && input->param <= SERVICE_GUI_SEEK_SCALE)
    {
        gui_resume_moved();
        session.Count = 0;
        seek_page(progress_target(input->param));
    }
    else if (input->command == SERVICE_GUI_INPUT_BOOK_CHAPTER && session.Index.Count &&
             (input->param <= session.Index.Count) && (input->param || session.Index.Entries[0].Start > session.First))
    {
        gui_resume_moved();
        session.Count = 0;
        session.Rewind = 0;
        reflow(input->param ? session.Index.Entries[input->param - 1U].Start : session.First);
    }
    else if (((input->command == SERVICE_GUI_INPUT_BOOK_PREVIOUS) || (input->command == SERVICE_GUI_INPUT_BOOK_NEXT)) &&
             (session.Count < BOOKS_PENDING_TURNS))
    {
        session.Turns[(session.Head + session.Count) % BOOKS_PENDING_TURNS] = input->command == SERVICE_GUI_INPUT_BOOK_NEXT;
        ++session.Count;
    }
}

/**
 * @brief 先收本圈输入，再采收原文、推进排版并重投暂忙的格子，GUI 从不等待。
 * @param[in] input 本圈触摸命令，可为空。
 */
void gui_reader_step(const Service_GUI_InputTypeDef *input)
{
    if (!Service_GUI_BooksVisible())
    {
        if (!session.Paused)
        {
            /* 保留所有 GUI 页界，但撤销在途请求。若格子忙，下一帧继续。 */
            static const Books_SelectionTypeDef cancel = {0};
            if (ui_cell_try_write(&books_selection_cell, &cancel))
            {
                session.Paused = true;
                gui_resume_interrupt();
            }
        }
        else
        {
            gui_resume_idle(false);
        }
        return;
    }
    if (session.Paused)
    {
        session.Paused = false;
        if (session.Request.Path[0])
        {
            ++session.Request.Serial;
            if (session.Index.State == BOOKS_INDEX_PENDING)
            {
                session.IndexStarted = false;
                session.Request.IndexOnly = !session.Waiting;
                session.Pending = true;
            }
            session.Pending |= session.Waiting;
        }
    }
    reader_preferences(input);
    reader_navigation(input);
    if (session.Waiting && !session.Pending)
    {
        receive_block();
    }
    bool reversing = session.Active && session.Stop;
    if (session.IndexStarted && (session.Index.State == BOOKS_INDEX_PENDING) &&
        (session.Request.Path[0] != 0) && (session.Seek || reversing || (!session.Active && !session.Waiting)) &&
        session.Current.End &&
        books_index_receive(&session.Request, &session.Index, &session.IndexSeen))
    {
        if (session.Index.Encoding != BOOKS_ENCODING_UNKNOWN)
        {
            session.Encoding = session.Index.Encoding;
        }
        if (session.Seek)
        {
            /* 长 ASCII 前缀、连续 GBK 歧义字节未能就地定界时，索引一到便可改用邻近边界。 */
            seek_page(session.Seek - 1U);
        }
        else if (reversing && session.Index.Marks)
        {
            /* 废弃已从远处开始的旧版回放，用新目录的附近字符边界重走仍未完成的逆翻。 */
            uint64_t stop = session.Stop;
            reflow(stop);
            session.Stop = stop;
            begin_page(previous_start(stop));
        }
        else if (session.Index.State == BOOKS_INDEX_READY)
        {
            reflow(session.Current.Start);
        }
        else
        {
            publish_navigation();
        }
    }
    uint64_t anchor;
    if (!session.Waiting && !session.Active && !session.Count && session.Current.End && session.Request.Path[0] &&
        gui_resume_anchor(session.Size, &anchor, &session.Encoding, &session.Rewind) &&
        (anchor > session.First) && (anchor < session.Size))
    {
        reflow(anchor);
    }
    if (!session.Active && (session.Count != 0U))
    {
        start_turn();
    }
    if (session.Active && !session.Waiting)
    {
        if (!session.Align || align_window() || session.Page.Start == session.Offset + session.Length)
        {
            layout_step();
        }
    }
    if (session.Current.End && session.Request.Path[0] && !session.IndexStarted && !session.Pending)
    {
        session.IndexStarted = books_index_start(&session.Request, session.First, session.Size, session.Encoding);
    }
    if (session.Pending && ui_cell_try_write(&books_selection_cell, &session.Request))
    {
        session.Pending = false;
        gui_resume_interrupt();
    }
    else if (!session.Pending && !session.Waiting && !session.Active)
    {
        gui_resume_idle(true);
    }
}
