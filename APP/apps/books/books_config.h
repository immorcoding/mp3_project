/**
 * @file books_config.h
 * @brief 书架容量、目录遍历与任务重试参数。
 */
#ifndef BOOKS_CONFIG_H
#define BOOKS_CONFIG_H

/* books_app.h */
#define BOOKS_MAX_COUNT      30U            /* 书架可见书籍上限。 */
#define BOOKS_DATA_SECTION   ".apps_sdram"  /* 应用静态数据，Boot 或首次使用前整块初始化。 */

/* books_foreground.c */
#define BOOKS_BLOCK_BYTES    1024U          /* 首屏原文字节预算，单次从 SD 读两扇区。 */

/* books_page.c */
#define BOOKS_LINE_GLYPHS    96U            /* 限制无宽度字符，保证单行连同预读不足一个原文块。 */
#define BOOKS_PAGE_BYTES     4096U          /* 含显式换行和终止符的 UTF-8 页缓冲。 */

/* books_index.c */
#define BOOKS_PREFETCH_BYTES 4096U          /* 每步至多预取八个扇区。 */

/* books_chapters.c */
#define BOOKS_MARKS          65536U         /* 每个 1 KiB 区间仅记录 0..3 字节的字符起点回退量。 */
#define BOOKS_CHAPTERS       10000U         /* 目标章数，另留一份供排除重复目录。 */
#define BOOKS_TITLE_GLYPHS   54U            /* 独立短行的最大标题长度。 */
#define BOOKS_SCAN_GLYPHS    96U            /* 容许回目后同一行紧跟正文。 */

/* books_text.c */
#define BOOKS_ENCODING_PROBE_BYTES 64U      /* 两种编码开头均有效时最多比较的原文字节。 */

/* gui_reader.c */
#define BOOKS_CHECKPOINTS    16384U         /* 每区间保存跨界页首，未建索引的深跳前段保存逆翻分段点。 */
#define BOOKS_RECENT_PAGES   256U           /* 近期页界直接逆翻。 */
#define BOOKS_PENDING_TURNS  32U            /* 等原文块期间按松手次序保留翻页手势。 */

/* books_background.c */
#define BOOKS_PENDING_DIRS   128U           /* 同时待访问的子目录数，非遍历深度。 */
#define BOOKS_BUSY_RETRY_MS  10U            /* 文件系统槽位忙时的重试间隔。 */

/* books_resume.c */
#define BOOKS_PREVIEW_BYTES  96U            /* 续读卡片单行章名的 UTF-8 缓冲，含终止符。 */
#define BOOKS_IDENT_BYTES    256U           /* 文件首尾分别取样，短文件允许重叠。 */
#define BOOKS_SEEK_STEP      262144U        /* 一步最多沿 FAT 簇链前移 256 KiB。 */
#define BOOKS_SAVED_COUNT    512U           /* 每份存档最多 512 个 512 B 槽，含全局偏好。 */
#define BOOKS_READER_DEFAULT 16U            /* 尚未恢复偏好时使用的阅读字号。 */
#define BOOKS_PREF_SIZE      1U             /* 字号由本次用户操作修改。 */
#define BOOKS_PREF_NIGHT     2U             /* 主题由本次用户操作修改。 */
#define BOOKS_WARNING_MS     3500U          /* 保存提示持续时间。 */
#define BOOKS_WAIT_SAVE_MS   10000U         /* 长时间还未完成时提示进度未保存。 */
#define BOOKS_SETTLE_MS      1500U          /* 末次显示后停稳再合并保存。 */

#endif /* BOOKS_CONFIG_H */
