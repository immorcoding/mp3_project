/**
 * @file books_resume.h
 * @brief Books 内部的身份、阅读记录和偏好交接。GUI 单写请求，后台单写已提交结果。
 */
#ifndef BOOKS_RESUME_H
#define BOOKS_RESUME_H

#include "APP/apps/books/books_app.h"
#include "APP/apps/books/books_text.h"

typedef struct
{
    uint64_t Size;
    uint32_t Head;
    uint32_t Tail;
} Books_FingerprintTypeDef;

/** @brief 只供书架显示，定位始终取原文页首。 */
typedef struct
{
    uint16_t Progress; /**< 页面可见时的千分比。 */
    char Chapter[BOOKS_PREVIEW_BYTES]; /**< 空串表示未取得章名。 */
} Books_PreviewTypeDef;

typedef struct
{
    uint64_t ReadOrder; /**< GUI 从开机起累计，后台保存前加上已载入档案的基数。 */
    Books_PreviewTypeDef Preview;
    Books_FingerprintTypeDef Identity;
    char Path[SERVICE_FILESYSTEM_PATH_MAX_BYTES + 1U]; /**< 空路径专指阅读偏好。 */
    uint64_t Offset;
    uint32_t Rewind; /**< 保存页首之前已实际排过的一处原文位置，零表示没有。 */
    Books_EncodingTypeDef Encoding; /**< 已判定的会话编码，避免从歧义尾页重新猜。 */
    uint8_t Pixels;
    bool Night;
} Books_RecordTypeDef;

typedef struct
{
    uint32_t Volume;
    Books_FingerprintTypeDef Checked[BOOKS_MAX_COUNT]; /**< 仅与同一轮书架下标对应。 */
    uint32_t Serial; /**< 非零保存序号，等后台确认后才换作下一本。 */
    Books_RecordTypeDef Save;
    uint8_t Changed; /**< 偏好只有用户修改过的字段才覆盖盘上旧值。 */
    bool Preserve; /**< 打开时未收到旧进度，用户还没有翻页。 */
} Books_ResumeRequestTypeDef;

typedef struct
{
    Books_EncodingTypeDef Encoding;
    Books_PreviewTypeDef Preview;
    bool Candidate; /**< 路径命中，仍需比对内容。 */
    uint32_t Rewind;
    uint64_t Order; /**< 仅验明身份后非零。 */
    uint64_t Offset;
} Books_PositionTypeDef;

typedef struct
{
    uint32_t Volume;
    uint32_t Completed;
    uint32_t Errors;
    bool Ready;
    bool Failed;
    uint8_t Pixels;
    bool Night;
    Books_PositionTypeDef Positions[BOOKS_MAX_COUNT];
} Books_ResumeViewTypeDef;

extern UiCellTypeDef books_resume_request;
extern UiCellTypeDef books_resume_result;
bool books_record_matches(const Books_RecordTypeDef *record, const char *path, Books_FingerprintTypeDef identity);
uint32_t books_crc32(const uint8_t *data, uint32_t length);
void books_resume_init(void);
uint32_t books_resume_step(const Books_ShelfTypeDef *shelf);

#endif /* BOOKS_RESUME_H */
