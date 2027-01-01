/**
 * @file gui_resume.c
 * @brief GUI 只汇总当前书架上验明身份的阅读位置，按书合并待存快照，不等待后台和存储器。
 */
#include "APP/apps/books/gui/gui_resume.h"
#include "APP/apps/books/books_resume.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/FreeRTOS.h"
#include "Middlewares/Third_Party/FreeRTOS/Source/include/task.h"
#include "Service/gui/gui_service.h"

#include <string.h>

typedef struct
{
    Books_RecordTypeDef Record;
    uint8_t Changed;
    bool Preserve;
} GuiResume_PendingTypeDef;

typedef struct
{
    bool Failed;
    bool Retry; /**< 取样失败后每个停稳的新页和退出各可重试一次。 */
    bool Dirty;
    uint64_t ReadOrder;
    bool Preserve;
    uint64_t Offset;
    uint64_t Size;
    uint32_t Rewind;
    Books_EncodingTypeDef Encoding;
    uint32_t Since;
    Books_PreviewTypeDef Preview;
} GuiResume_PageTypeDef;

typedef struct
{
    const Books_ShelfTypeDef *Shelf;
    GuiResume_PageTypeDef Pages[BOOKS_MAX_COUNT];
    uint16_t Selected;
    uint64_t ReadSerial;
    bool Moved;
    bool Visible;
    bool Probing;
    uint16_t ProbeIndex;
    uint32_t ProbeSeen;
    Books_SelectionTypeDef Probe;
    Books_ResultTypeDef Sample;
    GuiResume_PendingTypeDef Pending[BOOKS_MAX_COUNT + 1U];
    uint16_t Count;
    Books_ResumeRequestTypeDef Request;
    Books_ResumeViewTypeDef View;
    uint32_t Seen;
    bool Changed;
    bool Notice;
    uint32_t NoticeSince;
    uint32_t Sent;
    bool Warned;
    bool RepeatWarning;
} GuiResume_StateTypeDef;

static GuiResume_StateTypeDef resume __attribute__((section(BOOKS_DATA_SECTION)));

/**
 * @brief GUI 在书架和阅读层同时显示短提示，不更换正文或中断触摸。
 * @param[in] message 由界面控件同步复制的英文提示。
 */
void gui_resume_warn(const char *message)
{
    resume.Notice = true;
    resume.NoticeSince = xTaskGetTickCount();
    (void)Service_GUI_ReadingNotice(message);
}

/**
 * @brief GUI 初始化整份副本；只保留 GUI 自己的原始书架地址。
 * @param[in] shelf GUI 任务终生有效的书架。
 */
void gui_resume_init(const Books_ShelfTypeDef *shelf)
{
    memset(&resume, 0, sizeof(resume));
    resume.Shelf = shelf;
    resume.Selected = BOOKS_MAX_COUNT;
}

/**
 * @brief 换卷时只取消未验完的身份，已入队的完整快照与挂载无关。
 */
void gui_resume_reset(void)
{
    resume.Selected = BOOKS_MAX_COUNT;
    resume.Probing = false;
    resume.Visible = false;
    memset(resume.Pages, 0, sizeof(resume.Pages));
    memset(resume.Request.Checked, 0, sizeof(resume.Request.Checked));
    resume.Request.Volume = resume.Shelf->VolumeSequence;
    resume.Changed = true;
}

/**
 * @brief 开始一次新选书，旧书迟到的请求不再有权改变位置。
 * @param[in] index GUI 原始架内下标。
 */
void gui_resume_select(uint16_t index)
{
    if (resume.RepeatWarning)
    {
        /* 机内盘恢复可能早于首次解锁，首次进书时再提示一次。 */
        gui_resume_warn(resume.View.Failed ? "Save failed" : "Reading record damaged");
        resume.RepeatWarning = false;
    }
    resume.Selected = index;
    resume.Visible = false;
    resume.Moved = false;
    resume.Pages[index].Failed = false;
}

/**
 * @brief GUI 以身份合并等候中的快照，同一书再次进入应排在最后；已提交给后台的请求不变。
 * @param[in] path 完整相对路径，空路径代表全局偏好。
 * @param[in] identity 已核对过的文件内容。
 * @return 新快照地址，跨多次换卡已满时提示并返回空。
 */
static GuiResume_PendingTypeDef *enqueue(const char *path, Books_FingerprintTypeDef identity)
{
    for (unsigned i = 0; i < resume.Count; ++i)
    {
        const Books_RecordTypeDef *old = &resume.Pending[i].Record;
        if (books_record_matches(old, path, identity))
        {
            --resume.Count;
            memmove(resume.Pending + i, resume.Pending + i + 1, (resume.Count - i) * sizeof(resume.Pending[0]));
            break;
        }
    }
    if (resume.Count == BOOKS_MAX_COUNT + 1U)
    {
        gui_resume_warn("Save queue full");
        return NULL;
    }
    GuiResume_PendingTypeDef *pending = &resume.Pending[resume.Count++];
    memset(pending, 0, sizeof(*pending));
    pending->Record.Identity = identity;
    strcpy(pending->Record.Path, path);
    return pending;
}

/**
 * @brief 将显示成功的原文锚点与同架首尾校验结果一起移入待写队列。
 * @param[in] index 原始架内下标。
 */
static void queue_page(uint16_t index)
{
    GuiResume_PageTypeDef *page = &resume.Pages[index];
    Books_FingerprintTypeDef identity = resume.Request.Checked[index];
    if (!page->Dirty || !identity.Size)
    {
        return;
    }
    page->Dirty = false;
    if ((page->Size != identity.Size) || (page->Offset >= page->Size))
    {
        gui_resume_warn("Can't save position");
        return;
    }
    GuiResume_PendingTypeDef *pending = enqueue(resume.Shelf->Paths[index], identity);
    if (pending != NULL)
    {
        pending->Record.Offset = page->Offset;
        pending->Record.Rewind = page->Rewind;
        pending->Record.Encoding = page->Encoding;
        pending->Record.Preview = page->Preview;
        pending->Record.ReadOrder = page->ReadOrder;
        pending->Preserve = page->Preserve;
    }
}

/**
 * @brief 正常返回不等防抖；身份还在核验时保留该书的待写位置。
 */
void gui_resume_exit(void)
{
    if (resume.Visible)
    {
        /* 即使 Flash 还没挂载，离开也应马上完成 SD 取样并形成独立快照。 */
        resume.Pages[resume.Selected].Retry = true;
        resume.Pages[resume.Selected].Since = xTaskGetTickCount() - BOOKS_SETTLE_MS;
        queue_page(resume.Selected);
    }
    resume.Selected = BOOKS_MAX_COUNT;
    resume.Visible = false;
}

/**
 * @brief 只登记最终显示的页首。首屏未等到恢复结果时，不覆盖尚未加载的旧记录。
 * @param[in] offset 原文页首。
 * @param[in] size 同会话字节总长。
 * @param[in] encoding 已判定的编码，只有公共前缀时可未定。
 * @param[in] rewind 本页之前的可信检查点，用于恢复后逆向翻页。
 * @param[in] progress 可见页的全书千分比。
 * @param[in] chapter UTF-8 章名或状态，索引未完成时传空串。
 */
void gui_resume_visible(uint64_t offset, uint64_t size, Books_EncodingTypeDef encoding, uint64_t rewind,
                        uint16_t progress, const char *chapter)
{
    GuiResume_PageTypeDef *page = &resume.Pages[resume.Selected];
    size_t length = strlen(chapter);
    if (length >= sizeof(page->Preview.Chapter))
    {
        length = sizeof(page->Preview.Chapter) - 1U;
        while (((uint8_t)chapter[length] & 0xc0U) == 0x80U)
        {
            --length;
        }
    }
    for (size_t i = 0; i < length; ++i)
    {
        page->Preview.Chapter[i] = (uint8_t)chapter[i] < 32U ? ' ' : chapter[i];
    }
    page->Preview.Chapter[length] = 0;
    page->Preview.Progress = progress;
    page->ReadOrder = ++resume.ReadSerial;
    page->Size = size;
    page->Rewind = (uint32_t)rewind;
    page->Encoding = encoding;
    if (!resume.Visible || page->Offset != offset)
    {
        page->Retry = true;
    }
    page->Offset = offset;
    page->Since = xTaskGetTickCount();
    page->Dirty = true;
    page->Preserve = !resume.Moved;
    resume.Visible = true;
}

/**
 * @brief 用户已主动定位，此后迟到的恢复结果不能改变当前页。
 */
void gui_resume_moved(void)
{
    resume.Moved = true;
}

/**
 * @brief 供书架使用，仅返回当前架内已经比对过完整身份的已提交记录。
 * @param[in] shelf_index 原始架内下标。
 * @return GUI 本圈内有效的已提交记录，未核验或未读时为空。
 */
const Books_PositionTypeDef *gui_resume_saved(uint16_t shelf_index)
{
    if ((shelf_index >= resume.Shelf->Count) || (resume.View.Volume != resume.Shelf->VolumeSequence) ||
        !resume.View.Ready || (resume.View.Positions[shelf_index].Order == 0) ||
        (resume.View.Positions[shelf_index].Offset >= resume.Request.Checked[shelf_index].Size))
    {
        return NULL;
    }
    return &resume.View.Positions[shelf_index];
}

/**
 * @brief 取得已核验的位置，恢复时还需和实际打开的文件长度核对。
 * @param[in] shelf_index 原始架内下标。
 * @param[out] offset 原文页首。
 * @param[out] size 原文件长度。
 * @param[out] order 最近阅读顺序。
 * @return 成功才更新三个输出。
 */
bool gui_resume_position(uint16_t shelf_index, uint64_t *offset, uint64_t *size, uint64_t *order)
{
    const Books_PositionTypeDef *saved = gui_resume_saved(shelf_index);
    if (!saved)
    {
        return false;
    }
    *offset = saved->Offset;
    *size = resume.Request.Checked[shelf_index].Size;
    *order = saved->Order;
    return true;
}

/**
 * @brief 优先使用与已核验身份一致的待写页首。排队的新位置比已交给后台的更近。
 * @param[in] index 当前书架下标。
 * @return 仍未完成的有效快照；没有或只是等待加载原位置时为空。
 */
static const Books_RecordTypeDef *pending_page(uint16_t index)
{
    Books_FingerprintTypeDef identity = resume.Request.Checked[index];
    for (unsigned i = 0; i <= resume.Count; ++i)
    {
        bool sent = i == resume.Count;
        if (sent && (resume.Request.Serial == resume.View.Completed))
        {
            break;
        }
        const Books_RecordTypeDef *record = sent ? &resume.Request.Save : &resume.Pending[i].Record;
        bool preserve = sent ? resume.Request.Preserve : resume.Pending[i].Preserve;
        if (!preserve && books_record_matches(record, resume.Shelf->Paths[index], identity))
        {
            return record;
        }
    }
    return NULL;
}

/**
 * @brief 只在当前会话尚未主动翻页时接受一次已校验的原文位置。
 * @param[in] actual_size 本次读取到的实际长度。
 * @param[out] offset 匹配书的页首。
 * @param[in,out] encoding 仅在尚未判定时采用原会话的编码。
 * @param[out] rewind 之前的可信检查点，缺少时为零。
 * @return 有有效锚点且匹配本次实际打开的文件长度时为真。
 */
bool gui_resume_anchor(uint64_t actual_size, uint64_t *offset, Books_EncodingTypeDef *encoding,
                       uint64_t *rewind)
{
    uint64_t size;
    uint64_t order;
    if (resume.Moved || (resume.Selected >= resume.Shelf->Count))
    {
        return false;
    }
    /* 未完成取样的同架翻页也要保留，换卷时 reset 已经撤销这类临时页首。 */
    const GuiResume_PageTypeDef *page = &resume.Pages[resume.Selected];
    const Books_RecordTypeDef *pending = pending_page(resume.Selected);
    Books_EncodingTypeDef saved;
    if (page->Dirty && !page->Preserve && (page->Size == actual_size))
    {
        *offset = page->Offset;
        *rewind = page->Rewind;
        saved = page->Encoding;
    }
    else if ((pending != NULL) && (pending->Identity.Size == actual_size))
    {
        *offset = pending->Offset;
        *rewind = pending->Rewind;
        saved = pending->Encoding;
    }
    else if (gui_resume_position(resume.Selected, offset, &size, &order) && (size == actual_size))
    {
        *rewind = resume.View.Positions[resume.Selected].Rewind;
        saved = resume.View.Positions[resume.Selected].Encoding;
    }
    else
    {
        return false;
    }
    if (*encoding == BOOKS_ENCODING_UNKNOWN)
    {
        *encoding = saved;
    }
    resume.Moved = true;
    return true;
}

/**
 * @brief GUI 读取后台恢复的偏好；未挂载、无偏好和损坏时保留调用者的默认值。
 * @param[out] pixels 有效字号。
 * @param[out] night 夜间模式。
 * @return 有已提交的有效偏好时为真。
 */
bool gui_resume_preferences(uint8_t *pixels, bool *night)
{
    if (!resume.View.Ready || (resume.View.Pixels == 0))
    {
        return false;
    }
    *pixels = resume.View.Pixels;
    *night = resume.View.Night;
    return true;
}

/**
 * @brief 将全局偏好与每书位置分别合并，GUI 不等待写盘。
 * @param[in] pixels 已选字号。
 * @param[in] night 是否夜间模式。
 * @param[in] changed 本次修改字段掩码，字号或主题，可同时修改。
 */
void gui_resume_set_preferences(uint8_t pixels, bool night, uint8_t changed)
{
    if (!(changed & (BOOKS_PREF_SIZE | BOOKS_PREF_NIGHT)) || !Service_GUI_ReaderSizeValid(pixels))
    {
        return;
    }
    for (unsigned i = 0; i < resume.Count; ++i)
    {
        const GuiResume_PendingTypeDef *old = &resume.Pending[i];
        if (!old->Record.Path[0])
        {
            if (!(changed & BOOKS_PREF_SIZE))
            {
                pixels = old->Record.Pixels;
            }
            if (!(changed & BOOKS_PREF_NIGHT))
            {
                night = old->Record.Night;
            }
            changed |= old->Changed;
            break;
        }
    }
    GuiResume_PendingTypeDef *pending = enqueue("", (Books_FingerprintTypeDef){0});
    if (pending != NULL)
    {
        pending->Changed = changed;
        pending->Record.Pixels = pixels;
        pending->Record.Night = night;
    }
}

/**
 * @brief 正文已抢占需求格。迟到的身份结果丢弃，之后可重新核验。
 */
void gui_resume_interrupt(void)
{
    if (resume.Probing && resume.Pages[resume.ProbeIndex].Failed)
    {
        resume.Pages[resume.ProbeIndex].Retry = true;
    }
    resume.Probing = false;
}

/**
 * @brief 仅在正文不等块时复用同一前台令牌。优先当前书或待保存书，再核对在架候选。
 * @param[in] visible 书架或阅读是否仍在前台，离开后仅收尾待保存页。
 */
void gui_resume_idle(bool visible)
{
    if (resume.Probing)
    {
        const Books_ResultTypeDef *sample = &resume.Sample;
        if (!ui_cell_read_if_changed(&books_result_cell, &resume.Sample, &resume.ProbeSeen) ||
            !sample->Identify || (sample->Revision != resume.Probe.Revision) ||
            (sample->VolumeSequence != resume.Shelf->VolumeSequence))
        {
            return;
        }
        resume.Probing = false;
        unsigned index = resume.ProbeIndex;
        if (!sample->Available || (sample->Size == 0))
        {
            if (!resume.Pages[index].Failed && resume.Pages[index].Dirty)
            {
                gui_resume_warn("Can't save position");
            }
            resume.Pages[index].Failed = true;
            return;
        }
        resume.Pages[index].Failed = false;
        resume.Request.Checked[index] = (Books_FingerprintTypeDef){sample->Size, sample->HeadCrc, sample->TailCrc};
        resume.Changed = true;
        return;
    }
    if ((resume.Selected < BOOKS_MAX_COUNT) && !resume.Visible)
    {
        return;
    }
    uint16_t best = BOOKS_MAX_COUNT;
    for (uint16_t i = 0; i < resume.Shelf->Count; ++i)
    {
        GuiResume_PageTypeDef *page = &resume.Pages[i];
        bool settled = xTaskGetTickCount() - page->Since >= BOOKS_SETTLE_MS;
        if (resume.Request.Checked[i].Size || (page->Failed && !(page->Dirty && page->Retry && settled)))
        {
            continue;
        }
        if (page->Dirty && (resume.View.Ready || settled))
        {
            best = i;
            if (i == resume.Selected)
            {
                break;
            }
        }
        else if (visible && (best == BOOKS_MAX_COUNT) && (resume.Selected == BOOKS_MAX_COUNT) &&
                 (resume.View.Volume == resume.Shelf->VolumeSequence) && resume.View.Positions[i].Candidate)
        {
            best = i;
        }
    }
    if (best < BOOKS_MAX_COUNT)
    {
        ++resume.Probe.Revision;
        resume.Probe.VolumeSequence = resume.Shelf->VolumeSequence;
        strcpy(resume.Probe.Path, resume.Shelf->Paths[best]);
        resume.Probe.Identify = true;
        resume.Probe.Short = !visible;
        resume.Probe.OnShelf = !visible || resume.Selected == BOOKS_MAX_COUNT;
        resume.ProbeIndex = best;
        resume.Probing = ui_cell_try_write(&books_selection_cell, &resume.Probe);
        if (resume.Probing && resume.Pages[best].Failed)
        {
            resume.Pages[best].Retry = false;
        }
    }
}

/**
 * @brief GUI 每圈采收已提交记录；保存请求在收到对应序号前一直保留，防止跨书退出丢失。
 * @return 本圈采收到新快照时为真，书架据此检查阅读顺序。
 */
bool gui_resume_step(void)
{
    uint32_t now = xTaskGetTickCount();
    uint32_t errors = resume.View.Errors;
    bool updated = ui_cell_read_if_changed(&books_resume_result, &resume.View, &resume.Seen);
    if (updated && (errors != resume.View.Errors))
    {
        gui_resume_warn(resume.View.Failed ? "Save failed" : "Reading record damaged");
        resume.RepeatWarning = !resume.View.Failed && (resume.Selected == BOOKS_MAX_COUNT);
    }
    if (resume.Notice && (xTaskGetTickCount() - resume.NoticeSince >= BOOKS_WARNING_MS))
    {
        (void)Service_GUI_ReadingNotice(NULL);
        resume.Notice = false;
    }
    for (uint16_t i = 0; i < resume.Shelf->Count; ++i)
    {
        if ((i != resume.Selected) || (now - resume.Pages[i].Since >= BOOKS_SETTLE_MS))
        {
            queue_page(i);
        }
    }
    if ((resume.Count != 0) && (resume.Request.Serial == resume.View.Completed))
    {
        GuiResume_PendingTypeDef *first = &resume.Pending[0];
        resume.Request.Save = first->Record;
        resume.Request.Preserve = first->Preserve;
        resume.Request.Changed = first->Changed;
        ++resume.Request.Serial;
        --resume.Count;
        memmove(first, first + 1, resume.Count * sizeof(*first));
        resume.Changed = true;
        resume.Sent = now;
        resume.Warned = false;
    }
    if ((resume.Request.Serial != resume.View.Completed) && !resume.Warned && (now - resume.Sent >= BOOKS_WAIT_SAVE_MS))
    {
        gui_resume_warn("Not saved yet");
        resume.Warned = true;
    }
    if (resume.Changed && ui_cell_try_write(&books_resume_request, &resume.Request))
    {
        resume.Changed = false;
    }
    return updated;
}
