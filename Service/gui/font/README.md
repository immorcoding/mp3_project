# GUI 字体 Module

把资源包 FONT 条目里的 `lv_font_conv` 1.5.3 未压缩 bin 解码成 LVGL 8.3 `fmt_txt` 字体，并决定显示曲目元数据的 Label（唱盘页曲名、Queue 曲名与歌手）用哪个字体。它是 `Service/gui` 的私有 Module，不属于 `Service_GUI_*` 公开 Interface，APP 与其他 Service 不得包含。

两个文件：`gui_service_font.c` 负责曲名与正文的解码生命周期，`gui_service_font_decoder.c` 是纯解码器。

## 曲名字体子模块

- `service_gui_font_init()`：只在 GUI Task 的 `Service_GUI_Init()` 中、创建 Screen 之前调用一次。经 `Service_Resource_GetFont()` 查询可选 FONT 载荷；可用时由 Build 一次完成校验、容量检查和解码，本模块持有得到的 `lv_font_t`。成功记一条 INFO `Title font ready: glyphs=N, bytes=B, decode=T us.`；载荷不可用或解码失败记一条 WARN `Title font fallback: <原因>.`（原因为 `resource unavailable` 或解码器的状态短语）。不返回错误，GUI 照常启动。
- `service_gui_font_track_text()`：显示曲目元数据的 Label 的字体。解码成功为 Noto Sans CJK SC 12 px，否则 `lv_font_montserrat_12`。使用者：`view/` 创建唱盘页曲名 Label 时取它的字体与行高；`main/queue/` 构造 Queue 行时曲名与歌手两个 Label 取它的字体，并按其行高算行高（#149）。界面文案 Label 一律不用它（GUI-24）。

缺字由已启用的 `LV_USE_FONT_PLACEHOLDER` 画占位框，不记日志。日志经 `Service_Log_Post()` 投递（GUI Task 在调度器启动后运行，DIAG-1）；解码耗时用 DWT 周期计数器只读测量（计数器由 `app_init()` 在 Resource 加载前启动，本模块不复位）。

## 正文字体与换档

只在 GUI 任务中调用 `service_gui_font_reader_select(pixels, bind, context)`，返回实际可用的字号。首次请求默认 16 px，目标不可用时依次尝试 16、14、18、20，跳过已试过的档位。已有正文时切换失败保持原字号。返回零表示全不可用，界面须告知用户。命中现有字号只重新绑定，无解码。读取 `service_gui_font_reader()` 取得当前字体或 NULL，度量与绘制使用同一字体，按 `lv_font_get_glyph_width(font, cp, next)` 和 `font->line_height` 取数。字体与字形只借用至下次换档。

`bind(font, context)` 同步更新**全部**正文引用。若要重建解码区，先用独立常驻曲名字体解除旧引用，接着从已校验的 SDRAM 载荷 Build，最后重新绑定完整字体。失败时 Build 不写输出，故可直接恢复。只在没有任何控件引用正文时才可传 NULL 回调。不保留回调、控件或调用方上下文。禁止在绘制回调内换档或重入。

打开或换档时，`Service_GUI_ReaderMeasure()` 选择指定字号，回调同步解绑并重新绑定正文和居中章名，再按实际字号设置行距和完整行数。切换失败保留两处的原字体和排版。菜单书名使用常驻曲名字体，英文操作使用固件字体。没有任何可用档时以系统字体提示 `Reading font unavailable` 并保留返回入口。首次解码日志包含实际字号、字形数、解码字节、耗时和“龙”字前进宽度。集中板测时从冷启动记录资源汇总，播放中重复选书，对齐上述日志、GUI 最长帧和 Monitor 的 underrun 增量。外部录像核对选书触摸至显示响应，主机耗时不能替代板测。

### 内存与 HWD-2 审查

| 区 | 所有者 | 写入时机 | 读者 |
|---|---|---|---|
| `.sdram_font_resource`（`__external_resource_font_*`，0xA4800 B） | Resource Service | `Service_Resource_Init()`：正式 SDRAM 初始化后、任务启动前复制，校验目标 CRC 后 Clean | 本模块在 `Service_GUI_Init()` 中只读一次 |
| `.sdram_gui_font`（`__gui_font_decode_*`，0xB8000 B） | 本模块 | `Service_GUI_Init()`：GUI Task 中、曲名 Label 创建前，解码器一次写完 | LVGL 渲染（GUI Task，CPU）：唱盘页曲名、Queue 曲名与歌手 |

- 启动顺序：两区都是 NOLOAD，内容在各自所有者写入前无效；FONT 区在消费者任务启动前填好，解码区在第一次渲染前填好。破坏性 SDRAM 诊断只在业务占用前运行，与两区不重叠使用。
- MPU：两区都在 `0xC0000000` 32 MiB 区域内（可缓存、写回、不可执行），只放数据，不需要新区域。
- Cache：FONT 区由 Resource Service 复制后 Clean（RES-6），本模块经 Cache 只读，不需要 Invalidate（同一 CPU 写读）。解码区只经 CPU 读写，LVGL 软件渲染逐字形读取位图，不作 DMA2D 或 SPI DMA 的源，所以不做 Cache 维护。两区按 32 B 对齐，大小是 32 的倍数，Clean 取整不越出自身归属。
- 容量：载荷区 0xA4800 = 673,792 B，曲名字体 bin 为 623,520 B（余量 50,272 B）。大字体模式将每个字形描述从 8 B 扩到 16 B，7620 个字形增加 60,960 B。曲名解码区随之增加 64 KiB 至 0xB8000 = 753,664 B，按 Cortex-M7 ABI 需要 697,200 B（余量 56,464 B），64 位主机实测 697,904 B。链接脚本断言两区大小；运行期 Resource 检查整个 bin 的目标容量，GUI 在 Build 写入前检查解码需求，超出时走可选资源 WARN 或字体回退。

正文载荷区 `.sdram_reader_resource` 为 0x460000 B，解码区 `.sdram_gui_reader` 为 0x180000 B。两区沿用曲名字体的 NOLOAD、MPU 与 Cache 约定，区别是正文解码区在第一次选择后才写，GUI 重新选档时复用。20 px 按 Cortex-M7 ABI 核算还剩 55,920 B。四个字体区域合计预留 7,587,840 B。v6 五份载荷实长共 5,047,196 B，加上 ARM 曲名与最大正文解码结果，换档峰值 7,261,340 B，不含固定对象、对齐间隙与任务栈。没有第二份正文解码缓冲。

## 解码器私有 Interface

- `service_gui_font_decode_measure(bin, bin_size, info)`：完整校验 bin，不写任何输出，给出 `info->RegionSize`（解码输出区所需字节数，已按 8 B 取整）以及字形数、cmap 子表数、位图字节数、kern 字距对数。
- `service_gui_font_decode_build(bin, bin_size, region, region_size, font, info)`：校验、检查容量、再写 `region`，并填写调用者持有的 `lv_font_t`。`region` 首地址须按 `SERVICE_GUI_FONT_DECODE_REGION_ALIGN`（8 B）对齐。`info` 可为 `NULL`。
- `service_gui_font_decode_status_text(status)`：返回简短英文原因，供启动 WARN 使用。

结果用 `Service_GUI_FontDecodeStatusTypeDef`：`OK`、`INVALID_PARAM`、`FORMAT_ERROR`（截断，或表长、偏移、字形头相互矛盾）、`UNSUPPORTED`（压缩位图、子像素、`bpp` 不是 1/2/3/4/8、未知 cmap 或 kern 格式）、`CODEPOINT_RANGE`（码点超出 Unicode，或稀疏列表项超出其范围）、`BITMAP_TOO_LARGE`（位图总量不小于 2 MiB）、`OUTPUT_TOO_SMALL`。

失败一律发生在写入之前：`region` 与 `font` 保持原样。只可在 GUI Task 调用。不使用 LVGL 堆，不分配内存，不访问硬件，不记日志，不依赖 FreeRTOS。

## 与 Component 的分工

分段框架（标签、长度、范围）、head 参数的自洽与 loca 条目数由 `Components/resource_pack` 的 `ResourcePack_LocateFontBin()` 给出，`ResourcePack_DecodeFontMetadata()` 用的是同一份实现，所以 Component 与本 Module 对 bin 的结构认定一致。本 Module 在其上解析 cmap、loca 偏移、字形头、位图与 kern 的内容；Component 不依赖 LVGL（RES-1），这些输出结构只存在于这里。

读位串的小函数在两处各有一份：Component 的那份只服务位图总量统计，本 Module 要同时读有符号字段和前进宽度，口径不同，没有共用价值。

## 输出区布局

输出区内按下表顺序排列，每块按 8 B 对齐；`lv_font_t` 由调用者持有，`font->dsc` 指向输出区首块。

| 块 | 内容 |
|---|---|
| 字体描述头 | `lv_font_fmt_txt_dsc_t`，`cache` 为 `NULL`、位图格式为 `PLAIN` |
| cmap 子表 | `lv_font_fmt_txt_cmap_t`，与 bin 中的子表一一对应 |
| 码点列表 | 各子表的 `unicode_list`，`FULL` 类型再接 `glyph_id_ofs_list`（均为 `uint16_t`） |
| 字形描述 | `lv_font_fmt_txt_glyph_dsc_t`，数量等于 loca 条目数（含索引 0 的 notdef） |
| kern | 字距对描述加编号与值数组，或类别描述加左右映射与值表；没有 kern 分段时无此块 |
| 位图 | 重排后的位图，字形之间首尾相接 |

提交的真实字库各含 7620 个字形、56 个 cmap 子表和 7252 个字距对。成功后日志的 `bytes` 记录解码输出区占用，各部分按 8 B 对齐。

| 字体 | bin 长度 | 位图总量 | 主机 x64 解码实测 | Cortex-M7 ABI 核算 |
| --- | ---: | ---: | ---: | ---: |
| 12 px 曲名 | 623,520 B | 520,360 B | 697,904 B | 697,200 B |
| 14 px 正文 | 790,420 B | 687,260 B | 864,808 B | 864,104 B |
| 16 px 正文 | 975,536 B | 872,376 B | 1,049,920 B | 1,049,216 B |
| 18 px 正文 | 1,206,840 B | 1,103,680 B | 1,281,224 B | 1,280,520 B |
| 20 px 正文 | 1,450,880 B | 1,340,104 B | 1,517,648 B | 1,516,944 B |

## 与 `lv_font_load` 的差别

结果在字形描述、位图、字距上与 `lv_font_load` 逐项一致，位图逐字节一致（非整字节字形头时整体左移 `位数 % 8`，这是真实字体的情形：9 + 2*5 + 2*4 = 27 位）。刻意不同的有两点：

- **FORMAT0 子表输出为 SPARSE 子表。** LVGL 8.3 的码点查找用 `rcp > range_length` 判断范围，码点恰为范围末尾的下一个时，`FORMAT0_TINY` 返回邻近字形（按代码推得，真实字体里 U+007F 会得到 `¤`，未在 LVGL 上运行验证），`FORMAT0_FULL` 还会多读列表外一项；稀疏表的二分查找不受影响。这让字集外的相邻字符稳定画占位框，而不是画成另一个字。代价是码点列表多约 2–4 B/字符，真实字体共 17,494 B。
- **FORMAT0_FULL 的空位不进列表。** `lv_font_conv` 允许 FORMAT0_FULL 子表带空位，字集外码点的偏移写 0，与范围首字相同；LVGL 8.3 直接查这种子表会把空位画成范围首字。字形编号随码点递增且互不相同，所以首项之后偏移为 0 的码点只能是空位，转换时跳过。真实字体的 U+951D–U+957F 子表有 21 个这样的空位，例如镕（U+9555）原先会画成锝（U+951D），现在画占位框；整个基本平面能查到字形的码点恰为生成脚本的 7619 个字符（Pack v3 的字集是 7540 个；修正前是 8057 个，多出的 517 个都是空位误配）。模拟器缺字场景（`music_title_missing_glyph`）在真实 LVGL 渲染中确认。
- **先完整校验再写输出区。** `lv_font_load` 边读边分配，出错时留下半成品。

没有 kern 分段（`tables_count` 小于 4）时字体不带字距。kern 类别映射在输出区补零到字形数，LVGL 以任意合法字形编号索引都不越界。位图为未压缩格式（`LV_USE_FONT_COMPRESSED = 0`），字形位图索引用 32 位（`LV_FONT_FMT_TXT_LARGE = 1`）。解码器按 `RESOURCE_PACK_FONT_BITMAP_LIMIT_BYTES` 拒绝位图总量达到 2 MiB 的字体。

## 验证

`Tests/gui_font` 用生产 LVGL 字体接口验证解码和字形查找。20 px 样包实测位图索引超过 1 MiB 的“龙”字可读。固件的 SDRAM 地址与容量查 Debug/Release 的链接映射，硬件耗时和屏幕观感留待板测。验证入口和保真边界见 [Tests/gui_font/README.md](../../../Tests/gui_font/README.md)。
