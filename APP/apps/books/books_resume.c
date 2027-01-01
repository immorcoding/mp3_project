/**
 * @file books_resume.c
 * @brief 后台独占的两份阅读档案。每次只改目标身份较旧的一份，启动时按完整记录归并。
 */
#include "APP/apps/books/books_resume.h"
#include "APP/tasks/background/background_task.h"
#include "APP/tasks/volume/volume_event.h"
#include "Service/filesystem/filesystem_directory.h"
#include "Service/filesystem/filesystem_file.h"
#include "Service/gui/gui_service.h"
#include "Service/log/log_service.h"

#include <stdio.h>
#include <string.h>

#define BOOKS_SLOT_BYTES 512U
#define BOOKS_LOAD_SLOTS 8U

typedef struct
{
    Books_RecordTypeDef Record;
    uint64_t Order;
    uint16_t Slot[2]; /**< 各文件内从一开始的槽号，零表示尚无副本。 */
    uint8_t Latest;
} Books_StoredTypeDef;

typedef enum
{
    BOOKS_LIST,
    BOOKS_LIST_NEXT,
    BOOKS_LIST_CLOSE,
    BOOKS_LOAD,
    BOOKS_LOADED,
    BOOKS_BLOCKED
} Books_LoadTypeDef;

typedef enum
{
    BOOKS_FILE_OPEN,
    BOOKS_FILE_SEEK,
    BOOKS_FILE_TRANSFER,
    BOOKS_FILE_SYNC,
    BOOKS_FILE_CLOSE
} Books_FilePhaseTypeDef;

typedef struct
{
    Books_StoredTypeDef Saved[BOOKS_SAVED_COUNT];
    uint16_t Count;
    uint64_t Generation;
    uint64_t ReadBase; /**< 首次完整载入时固定。后续故障重读不能改变已排队位置的相对次序。 */
    bool HaveBase;
    uint32_t Sequence;
    Books_LoadTypeDef Phase;
    Service_Filesystem_DirectoryHandleTypeDef Directory;
    Service_Filesystem_DirectoryEntryTypeDef Entry;
    Service_Filesystem_FileHandleTypeDef File;
    Books_FilePhaseTypeDef FilePhase; /**< 后台独占至本次小块读写结束，令牌不跨任务。 */
    TickType_t SaveStarted;
    uint32_t SaveSerial;
    bool Exists[2];
    uint32_t Length[2];
    uint8_t Side;
    uint32_t Cursor;
    uint8_t Buffer[BOOKS_LOAD_SLOTS * BOOKS_SLOT_BYTES];
    Books_RecordTypeDef Decoded;
    Books_ResumeRequestTypeDef Request;
    Books_ResumeViewTypeDef View;
    uint32_t Seen;
    bool Changed;
    bool Damaged;
    bool Uncertain; /**< 部分介质不可读，允许恢复另一侧，禁止推测较旧槽。 */
} Books_StorageTypeDef;

UiCellTypeDef books_resume_request;
UiCellTypeDef books_resume_result;
_Static_assert(sizeof(Books_ResumeRequestTypeDef) <= 8192U, "save request exceeds ui_cell copy budget");
_Static_assert(sizeof(Books_ResumeViewTypeDef) <= 8192U, "resume view exceeds ui_cell copy budget");
_Static_assert(SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U <= 304U - 48U, "record path exceeds slot");
_Static_assert(BOOKS_PREVIEW_BYTES <= 408U - 306U, "chapter exceeds slot");
static Books_StorageTypeDef store __attribute__((section(BOOKS_DATA_SECTION)));
static Books_ResumeRequestTypeDef request_storage __attribute__((section(BOOKS_DATA_SECTION)));
static Books_ResumeViewTypeDef view_storage __attribute__((section(BOOKS_DATA_SECTION)));
static const char *const filenames[] = {"READPOSA.DAT", "READPOSB.DAT"};

/**
 * @brief 启动任务清空 NOLOAD 状态和两个单写者格子，不访问尚未挂载的卷。
 */
void books_resume_init(void)
{
    memset(&store, 0, sizeof(store));
    memset(&request_storage, 0, sizeof(request_storage));
    memset(&view_storage, 0, sizeof(view_storage));
    ui_cell_init(&books_resume_request, &request_storage, sizeof(request_storage), background_task_wake);
    ui_cell_init(&books_resume_result, &view_storage, sizeof(view_storage), NULL);
}

/**
 * @brief 首尾片段与盘上记录共用标准反射 CRC32。调用者仅传一个有界小片段。
 * @param[in] data 未转换的原始字节。
 * @param[in] length 参与校验的长度。
 * @return 校验值。
 */
uint32_t books_crc32(const uint8_t *data, uint32_t length)
{
    uint32_t crc = UINT32_MAX;
    for (uint32_t i = 0; i < length; ++i)
    {
        crc ^= data[i];
        for (unsigned j = 0; j < 8U; ++j)
        {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
        }
    }
    return ~crc;
}

/**
 * @brief 以小端序写入定宽整数，不依赖编译器对齐。
 * @param[out] dst 槽内字节。
 * @param[in] value 数值。
 * @param[in] width 字节数。
 */
static void put_number(uint8_t *dst, uint64_t value, unsigned width)
{
    for (unsigned i = 0; i < width; ++i)
    {
        dst[i] = (uint8_t)value;
        value >>= 8;
    }
}

/**
 * @brief 按指定字节数读取小端无符号整数。
 * @param[in] src 槽内字节。
 * @param[in] width 字节数。
 * @return 扩展到 64 位的数值。
 */
static uint64_t get_number(const uint8_t *src, unsigned width)
{
    uint64_t value = 0;
    while (width != 0)
    {
        value = (value << 8) | src[--width];
    }
    return value;
}

/**
 * @brief 后台编码一槽，校验范围含预留区，长度、版本、类型均为显式字段。
 * @param[in] record 待写快照。
 * @param[in] order 全部档案共用的单调代次。
 */
static void encode(const Books_RecordTypeDef *record, uint64_t order)
{
    uint8_t *data = store.Buffer;
    memset(data, 0, BOOKS_SLOT_BYTES);
    memcpy(data, "BKS1", 4);
    put_number(data + 4, BOOKS_SLOT_BYTES, 2);
    data[6] = record->Path[0] ? 1U : 2U;
    put_number(data + 8, order, 8);
    put_number(data + 16, record->Offset, 8);
    put_number(data + 24, record->Identity.Size, 8);
    put_number(data + 32, record->Identity.Head, 4);
    put_number(data + 36, record->Identity.Tail, 4);
    data[40] = record->Pixels;
    data[41] = record->Night;
    data[42] = (uint8_t)record->Encoding;
    put_number(data + 44, record->Rewind, 4);
    strcpy((char *)data + 48, record->Path);
    if (record->Path[0])
    {
        /* BKS1 预留区。零表示旧档，1..1001 分别表示 0..1000 千分比。 */
        put_number(data + 304, record->Preview.Progress + 1U, 2);
        strcpy((char *)data + 306, record->Preview.Chapter);
        put_number(data + 408, record->ReadOrder, 8);
    }
    put_number(data + 508, books_crc32(data, 508), 4);
}

/**
 * @brief 验证完整槽之后才解释路径，校验位置和偏好值的范围。
 * @param[in] data 整个槽的字节。
 * @param[out] record 仅成功时可使用。
 * @return 代次；零为损坏、位置越界或未知格式。
 */
static uint64_t decode(const uint8_t *data, Books_RecordTypeDef *record)
{
    if ((memcmp(data, "BKS1", 4) != 0) || (get_number(data + 4, 2) != BOOKS_SLOT_BYTES) ||
        (get_number(data + 508, 4) != books_crc32(data, 508)) ||
        (memchr(data + 48, 0, sizeof(record->Path)) == NULL))
    {
        return 0;
    }
    record->ReadOrder = get_number(data + 408, 8);
    if (record->ReadOrder > get_number(data + 8, 8))
    {
        return 0;
    }
    record->Offset = get_number(data + 16, 8);
    record->Identity.Size = get_number(data + 24, 8);
    record->Identity.Head = (uint32_t)get_number(data + 32, 4);
    record->Identity.Tail = (uint32_t)get_number(data + 36, 4);
    record->Pixels = data[40];
    record->Night = data[41] != 0;
    record->Encoding = (Books_EncodingTypeDef)data[42];
    record->Rewind = (uint32_t)get_number(data + 44, 4);
    memcpy(record->Path, data + 48, sizeof(record->Path));
    memset(&record->Preview, 0, sizeof(record->Preview));
    if (record->Path[0] != 0)
    {
        if ((data[6] != 1U) || (data[42] > BOOKS_ENCODING_GBK) || (strncmp(record->Path, "Books/", 6) != 0) ||
            (record->Rewind && (record->Rewind >= record->Offset)) ||
            (record->Offset >= record->Identity.Size) || (record->Identity.Size > UINT32_MAX))
        {
            return 0;
        }
        uint16_t progress = (uint16_t)get_number(data + 304, 2);
        if (!progress)
        {
            record->Preview.Progress = (uint16_t)(record->Offset * 1000U / record->Identity.Size);
        }
        else
        {
            const uint8_t *title = data + 306;
            const uint8_t *end = memchr(title, 0, BOOKS_PREVIEW_BYTES);
            if ((progress > 1001U) || !end)
            {
                return 0;
            }
            for (const uint8_t *p = title; p < end;)
            {
                Books_CharTypeDef ch = books_decode(BOOKS_ENCODING_UTF8, p, (uint32_t)(end - p), true);
                if ((*p < 32U) || ((*p >= 128U) && (ch.Bytes == 1U)))
                {
                    return 0;
                }
                p += ch.Bytes;
            }
            record->Preview.Progress = progress - 1U;
            memcpy(record->Preview.Chapter, title, end - title);
        }
    }
    else if ((data[6] != 2U) || !Service_GUI_ReaderSizeValid(data[40]) || (data[41] > 1U))
    {
        return 0;
    }
    return get_number(data + 8, 8);
}

/**
 * @brief 身份不含卷号、显示名或封面。路径相同但内容换回时还能取到旧版本。
 * @param[in] a 已存内容。
 * @param[in] b 当前内容。
 * @return 长度和首尾片段全部吻合为真。
 */
static bool same_content(Books_FingerprintTypeDef a, Books_FingerprintTypeDef b)
{
    return (a.Size == b.Size) && (a.Head == b.Head) && (a.Tail == b.Tail);
}

/**
 * @brief GUI 排队、续读和后台查表均按卷内路径及完整内容指纹匹配。空路径和空指纹用于偏好。
 * @param[in] record 已存条目或待写记录。
 * @param[in] path 要查找的相对路径。
 * @param[in] identity 已核验的内容指纹。
 * @return 所有身份字段相同时为真。
 */
bool books_record_matches(const Books_RecordTypeDef *record, const char *path, Books_FingerprintTypeDef identity)
{
    return same_content(record->Identity, identity) && !strcmp(record->Path, path);
}

/**
 * @brief 后台按完整身份查找，未见过的身份只能用空表项。
 * @param[in] record 完整记录或待存快照。
 * @return 表项，满表时返回空指针。
 */
static Books_StoredTypeDef *lookup(const Books_RecordTypeDef *record)
{
    for (unsigned i = 0; i < store.Count; ++i)
    {
        Books_StoredTypeDef *saved = &store.Saved[i];
        if (books_record_matches(&saved->Record, record->Path, record->Identity))
        {
            return saved;
        }
    }
    if (store.Count >= BOOKS_SAVED_COUNT)
    {
        return NULL;
    }
    Books_StoredTypeDef *next = &store.Saved[store.Count++];
    memset(next, 0, sizeof(*next));
    next->Record = *record;
    return next;
}

/**
 * @brief 提交一份已完整验证的副本；保留另一侧的槽号供下次更新。
 * @param[in,out] saved 背景任务独占的表项。
 * @param[in] side 存档文件下标。
 * @param[in] slot 从一开始的槽号。
 * @param[in] record 新读取或已完成保存的记录。
 * @param[in] order 全局顺序。
 */
static void commit(Books_StoredTypeDef *saved, unsigned side, uint16_t slot,
                   const Books_RecordTypeDef *record, uint64_t order)
{
    saved->Slot[side] = slot;
    if (order > saved->Order)
    {
        saved->Order = order;
        saved->Record = *record;
        saved->Latest = (uint8_t)side;
    }
    if (order > store.Generation)
    {
        store.Generation = order;
    }
}

/**
 * @brief 只向同一代书架发布身份匹配的页首，未复核时仅标注候选。
 * @param[in] shelf 当前后台扫描快照。
 */
static void publish(const Books_ShelfTypeDef *shelf)
{
    Books_ResumeViewTypeDef *view = &store.View;
    view->Volume = shelf->VolumeSequence;
    view->Ready = store.Phase == BOOKS_LOADED;
    memset(view->Positions, 0, sizeof(view->Positions));
    view->Pixels = 0;
    for (unsigned i = 0; view->Ready && i < store.Count; ++i)
    {
        const Books_StoredTypeDef *saved = &store.Saved[i];
        if (!saved->Order)
        {
            continue;
        }
        const Books_RecordTypeDef *record = &saved->Record;
        if (record->Path[0] == 0)
        {
            view->Pixels = record->Pixels;
            view->Night = record->Night;
            continue;
        }
        for (unsigned j = 0; j < shelf->Count; ++j)
        {
            if (strcmp(record->Path, shelf->Paths[j]) != 0)
            {
                continue;
            }
            Books_PositionTypeDef *position = &view->Positions[j];
            position->Candidate = true;
            if ((store.Request.Volume == view->Volume) && same_content(record->Identity, store.Request.Checked[j]))
            {
                position->Encoding = record->Encoding;
                position->Rewind = record->Rewind;
                position->Order = record->ReadOrder ? record->ReadOrder : saved->Order;
                position->Preview = record->Preview;
                position->Offset = record->Offset;
            }
        }
    }
    ui_cell_write(&books_resume_result, view);
    store.Changed = false;
}

/**
 * @brief 后台每步至多一次文件调用，当前小块独占一枚机内盘令牌，忙时保留阶段。
 * @param[in] side 目标文件。
 * @param[in] offset 不允许越过已有文件末尾。
 * @param[in] length 恰好传输的字节数。
 * @param[in] writing 保存时逐项核对实际长度、同步和关闭结果。
 * @return 成功且回到 OPEN 才是整块完成，其他阶段成功仅表示本步完成。
 */
static Service_StatusTypeDef transfer(unsigned side, uint32_t offset, uint32_t length, bool writing)
{
    Service_StatusTypeDef status;
    switch (store.FilePhase)
    {
        case BOOKS_FILE_OPEN:
        {
            Service_Filesystem_FileModeTypeDef mode = SERVICE_FILESYSTEM_FILE_MODE_READ;
            if (writing)
            {
                mode = store.Exists[side] ? SERVICE_FILESYSTEM_FILE_MODE_READ_WRITE :
                                            SERVICE_FILESYSTEM_FILE_MODE_CREATE_NEW;
            }
            status = Service_Filesystem_OpenFile(SERVICE_FILESYSTEM_VOLUME_FLASH, filenames[side], mode, &store.File);
            if (status == SERVICE_OK)
            {
                store.Exists[side] = true;
                store.FilePhase = offset ? BOOKS_FILE_SEEK : BOOKS_FILE_TRANSFER;
            }
            break;
        }
        case BOOKS_FILE_SEEK:
            status = Service_Filesystem_SeekFile(store.File, offset);
            if (status == SERVICE_OK)
            {
                store.FilePhase = BOOKS_FILE_TRANSFER;
            }
            break;
        case BOOKS_FILE_TRANSFER:
        {
            uint32_t actual = 0;
            status = writing ? Service_Filesystem_WriteFile(store.File, store.Buffer, length, &actual) :
                               Service_Filesystem_ReadFile(store.File, store.Buffer, length, &actual);
            if (status == SERVICE_OK && actual != length)
            {
                status = writing ? SERVICE_NO_SPACE : SERVICE_ERROR;
            }
            if (status == SERVICE_OK)
            {
                store.FilePhase = writing ? BOOKS_FILE_SYNC : BOOKS_FILE_CLOSE;
            }
            break;
        }
        case BOOKS_FILE_SYNC:
            status = Service_Filesystem_SyncFile(store.File);
            if (status == SERVICE_OK)
            {
                store.FilePhase = BOOKS_FILE_CLOSE;
            }
            break;
        case BOOKS_FILE_CLOSE:
            status = Service_Filesystem_CloseFile(store.File);
            if (status == SERVICE_OK || status == SERVICE_INVALID_HANDLE)
            {
                store.File.Token = 0;
                store.FilePhase = BOOKS_FILE_OPEN;
            }
            break;
        default:
            status = SERVICE_ERROR;
            break;
    }
    if (status != SERVICE_OK && status != SERVICE_BUSY)
    {
        /* 首个错误即终止事务。未释放的令牌由下一步清理，不能误报保存成功。 */
        store.FilePhase = BOOKS_FILE_OPEN;
    }
    return status;
}

/**
 * @brief 挂载变化或写入结果不确定后重读两份档案，不以旧内存推测盘上最新槽。
 * @param[in] sequence 当前机内卷序号。
 */
static void restart(uint32_t sequence)
{
    if ((store.Sequence != sequence) || store.Uncertain)
    {
        store.HaveBase = false;
    }
    store.Sequence = sequence;
    store.FilePhase = BOOKS_FILE_OPEN;
    store.Count = 0;
    store.Generation = 0;
    store.Phase = BOOKS_LIST;
    store.Side = 0;
    store.Cursor = 0;
    memset(store.Length, 0, sizeof(store.Length));
    memset(store.Exists, 0, sizeof(store.Exists));
    store.Changed = true;
    store.Damaged = false;
    store.Uncertain = false;
}

/**
 * @brief 先枚举根目录，区分文件不存在与打开失败。每次取至多八份记录，坏槽不影响其他书。
 * @return 当前步骤的文件状态；两份都处理后才允许提交新顺序。
 */
static Service_StatusTypeDef load_step(void)
{
    Service_StatusTypeDef status;
    switch (store.Phase)
    {
        case BOOKS_LIST:
            status = Service_Filesystem_OpenDirectory(SERVICE_FILESYSTEM_VOLUME_FLASH, "", &store.Directory);
            if (status == SERVICE_OK)
            {
                store.Phase = BOOKS_LIST_NEXT;
            }
            return status;
        case BOOKS_LIST_NEXT:
            status = Service_Filesystem_ReadDirectory(store.Directory, &store.Entry);
            if (status == SERVICE_OK)
            {
                if (store.Entry.Name[0] == 0)
                {
                    store.Phase = BOOKS_LIST_CLOSE;
                }
                for (unsigned i = 0; i < 2; ++i)
                {
                    if (strcmp(store.Entry.Name, filenames[i]) == 0)
                    {
                        if (store.Entry.IsDirectory || (store.Entry.Size > BOOKS_SAVED_COUNT * BOOKS_SLOT_BYTES))
                        {
                            /* 名称被目录占用或长度异常时保留另一侧的恢复机会，禁止覆盖未知代次。 */
                            store.Damaged = true;
                            store.Uncertain = true;
                            continue;
                        }
                        store.Exists[i] = true;
                        store.Length[i] = (uint32_t)store.Entry.Size;
                        store.Damaged |= (store.Length[i] % BOOKS_SLOT_BYTES != 0);
                    }
                }
            }
            return status;
        case BOOKS_LIST_CLOSE:
            status = Service_Filesystem_CloseDirectory(store.Directory);
            if (status == SERVICE_OK)
            {
                store.Directory.Token = 0;
                store.Phase = BOOKS_LOAD;
            }
            return status;
        case BOOKS_LOAD:
            break;
        default:
            return SERVICE_NOT_READY;
    }
    unsigned side = store.Side;
    unsigned slots = (store.Length[side] - store.Cursor) / BOOKS_SLOT_BYTES;
    if (slots == 0)
    {
        if (++store.Side == 2)
        {
            if (!store.HaveBase && !store.Uncertain)
            {
                store.ReadBase = store.Generation;
                store.HaveBase = true;
            }
            store.Phase = BOOKS_LOADED;
            store.Changed = true;
            if (store.Damaged)
            {
                ++store.View.Errors;
                (void)Service_Log_Post(SERVICE_LOG_LEVEL_WARN, "BOOKS", "Record invalid, using intact copies");
            }
        }
        store.Cursor = 0;
        return SERVICE_OK;
    }
    if (slots > BOOKS_LOAD_SLOTS)
    {
        slots = BOOKS_LOAD_SLOTS;
    }
    status = transfer(side, store.Cursor, slots * BOOKS_SLOT_BYTES, false);
    if (status == SERVICE_BUSY || store.FilePhase != BOOKS_FILE_OPEN)
    {
        return status;
    }
    if (status != SERVICE_OK)
    {
        /* 一侧介质不可读时继续找另一份。不知道是否还有更新记录，不能发新代次。 */
        store.Cursor = store.Length[side];
        store.Damaged = true;
        store.Uncertain = true;
        return SERVICE_OK;
    }
    for (unsigned i = 0; i < slots; ++i)
    {
        uint64_t order = decode(store.Buffer + i * BOOKS_SLOT_BYTES, &store.Decoded);
        store.Cursor += BOOKS_SLOT_BYTES;
        if (order == 0)
        {
            store.Damaged = true;
            continue;
        }
        Books_StoredTypeDef *saved = lookup(&store.Decoded);
        if (saved == NULL)
        {
            return SERVICE_NO_SPACE;
        }
        commit(saved, side, (uint16_t)(store.Cursor / BOOKS_SLOT_BYTES), &store.Decoded, order);
    }
    return SERVICE_OK;
}

/**
 * @brief 只覆盖另一侧旧槽，不确定的失败不能推进可见提交。新书在文件结尾顺序追加。
 * @return 本步结果，只在同步与关闭均成功后提交。身份表满时不淘汰离架书。
 */
static Service_StatusTypeDef save(void)
{
    if (store.Uncertain)
    {
        return SERVICE_NOT_READY;
    }
    /* 取样可能乱序完成。阅读次序以显示时为准，槽代次仍按落盘顺序递增。
       忙时会重试同一请求，借用空闲的解码缓冲，不能在原请求上重复累加。 */
    Books_RecordTypeDef *record = &store.Decoded;
    *record = store.Request.Save;
    if (record->Path[0])
    {
        if (record->ReadOrder > UINT64_MAX - store.ReadBase)
        {
            return SERVICE_NO_SPACE;
        }
        record->ReadOrder += store.ReadBase;
    }
    Books_StoredTypeDef *stored = lookup(record);
    if ((stored == NULL) || (store.Generation == UINT64_MAX))
    {
        return SERVICE_NO_SPACE;
    }
    if (store.Request.Preserve && stored->Order)
    {
        record->Offset = stored->Record.Offset;
        record->Rewind = stored->Record.Rewind;
        record->Encoding = stored->Record.Encoding;
        record->Preview = stored->Record.Preview;
    }
    else if (record->Path[0] && !record->Preview.Chapter[0] && (record->Offset == stored->Record.Offset))
    {
        /* 重开同一页又立即离开，索引尚未完成时保留已核验过的章名。 */
        strcpy(record->Preview.Chapter, stored->Record.Preview.Chapter);
    }
    if (!record->Path[0] && stored->Order)
    {
        if (!(store.Request.Changed & BOOKS_PREF_SIZE))
        {
            record->Pixels = stored->Record.Pixels;
        }
        if (!(store.Request.Changed & BOOKS_PREF_NIGHT))
        {
            record->Night = stored->Record.Night;
        }
    }
    unsigned side = (stored->Order == 0) ? 0U : (1U - stored->Latest);
    unsigned slot = stored->Slot[side];
    if (slot == 0)
    {
        slot = store.Length[side] / BOOKS_SLOT_BYTES + 1U;
        if (slot > BOOKS_SAVED_COUNT)
        {
            return SERVICE_NO_SPACE;
        }
    }
    uint64_t order = store.Generation + 1U;
    if (order < record->ReadOrder)
    {
        order = record->ReadOrder;
    }
    if (store.FilePhase == BOOKS_FILE_OPEN)
    {
        encode(record, order);
    }
    Service_StatusTypeDef status = transfer(side, (slot - 1U) * BOOKS_SLOT_BYTES, BOOKS_SLOT_BYTES, true);
    if (status == SERVICE_OK && store.FilePhase == BOOKS_FILE_OPEN)
    {
        if (store.Length[side] < slot * BOOKS_SLOT_BYTES)
        {
            store.Length[side] = slot * BOOKS_SLOT_BYTES;
        }
        commit(stored, side, (uint16_t)slot, record, order);
    }
    return status;
}

/**
 * @brief 后台单写者先确认挂载，再恢复或提交。一条快照只在成功或明确失败后答复。
 * @param[in] shelf 扫描已完成的后台书架，不跨步借用。
 * @return 格子忙重试、文件忙退避、有后续立即推进，空闲等唤醒。
 */
uint32_t books_resume_step(const Books_ShelfTypeDef *shelf)
{
    Volume_StatusTypeDef flash = volume_status(VOLUME_ID_FLASH);
    uint32_t volume = flash.Mounted ? flash.Sequence : 0;
    if (store.Sequence != volume)
    {
        restart(volume);
    }
    if (store.File.Token && store.FilePhase == BOOKS_FILE_OPEN)
    {
        Service_StatusTypeDef status = Service_Filesystem_CloseFile(store.File);
        if ((status != SERVICE_OK) && (status != SERVICE_INVALID_HANDLE))
        {
            return BOOKS_BUSY_RETRY_MS;
        }
        store.File.Token = 0;
        return 0;
    }
    if ((store.Directory.Token != 0) && (store.Phase != BOOKS_LIST_NEXT) && (store.Phase != BOOKS_LIST_CLOSE))
    {
        Service_StatusTypeDef status = Service_Filesystem_CloseDirectory(store.Directory);
        if ((status != SERVICE_OK) && (status != SERVICE_INVALID_HANDLE))
        {
            return BOOKS_BUSY_RETRY_MS;
        }
        store.Directory.Token = 0;
        return 0;
    }
    if (!volume)
    {
        return BACKGROUND_WAIT_FOREVER;
    }
    if (ui_cell_read_if_changed(&books_resume_request, &store.Request, &store.Seen))
    {
        store.Changed = true;
    }
    else if (ui_cell_changed(&books_resume_request, store.Seen))
    {
        return 1;
    }
    bool pending = store.Request.Serial != store.View.Completed;
    uint32_t wait = BACKGROUND_WAIT_FOREVER;
    if (store.Phase < BOOKS_LOADED)
    {
        Service_StatusTypeDef status = load_step();
        if (status == SERVICE_BUSY)
        {
            return BOOKS_BUSY_RETRY_MS;
        }
        if (status != SERVICE_OK)
        {
            store.Phase = BOOKS_BLOCKED;
            store.Changed = true;
            ++store.View.Errors;
            (void)Service_Log_Post(SERVICE_LOG_LEVEL_WARN, "BOOKS", "Record load failed");
        }
        wait = 0;
    }
    else if (pending)
    {
        if (store.SaveSerial != store.Request.Serial)
        {
            store.SaveSerial = store.Request.Serial;
            store.SaveStarted = xTaskGetTickCount();
        }
        Service_StatusTypeDef status = store.Phase == BOOKS_LOADED ? save() : SERVICE_NOT_READY;
        if (status == SERVICE_BUSY)
        {
            return BOOKS_BUSY_RETRY_MS;
        }
        if (store.FilePhase != BOOKS_FILE_OPEN)
        {
            return 0;
        }
        wait = 0;
        store.View.Completed = store.Request.Serial;
        store.View.Failed = status != SERVICE_OK;
        store.Changed = true;
        if (store.View.Failed)
        {
            ++store.View.Errors;
            restart(flash.Sequence);
        }
        char line[96];
        (void)snprintf(line, sizeof(line), "Save %s id=%lu offset=%lu status=%u ms=%lu",
                       store.Request.Save.Path[0] ? "page" : "prefs", (unsigned long)store.Request.Serial,
                       (unsigned long)(store.View.Failed ? store.Request.Save.Offset : store.Decoded.Offset),
                       (unsigned)status, (unsigned long)(xTaskGetTickCount() - store.SaveStarted));
        (void)Service_Log_Post(store.View.Failed ? SERVICE_LOG_LEVEL_WARN : SERVICE_LOG_LEVEL_INFO, "BOOKS", line);
    }
    if ((store.Changed || (store.View.Volume != shelf->VolumeSequence)) &&
        (volume_status(VOLUME_ID_FLASH).Sequence == store.Sequence))
    {
        publish(shelf);
    }
    return wait;
}
