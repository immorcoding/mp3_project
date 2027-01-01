# GUI Service

本 Module 持有 LVGL v8.3.11 的运行时实例，把私有 `view/` 手写的界面、Platform LCD 的异步矩形写入和 Platform Touch 的轮询式原始触点组合为 GUI Task 可调用的产品级流程。界面不使用图形化生成器（ADR-0016）。

它不实现 ST7789 命令、SPI DMA、FT6X36 寄存器协议、FMC/SDRAM 初始化，也不创建 FreeRTOS Task；这些职责分别属于 Platform、下层 Component/Adapter 和 APP。

**内容页按应用分区（ARC-23、ADR-0023）：** Service/gui 的内容页（`main/` 下的 Screen 内容与 `view/` 的手写 view）按应用分区，每个应用一块，不算共用层；共用的是 `canvas/`、`font/`、`theme/`、`boot/` 与输入、休眠。目前第二个应用 `Settings` 已按应用落地在 `main/settings/` 与 `view/gui_service_view_settings.c`；音乐的 LVGL 部分仍保留在 `main/` 原有按控件分子目录（`background`、`pager`、`queue`、`title`、`transport`、`vinyl`）里待后续迁移，APP 一侧的分区见 [应用接入约定](../../APP/apps/README.md)。

## 公开 Interface

- `Service_GUI_Init(notify_index)`：仅由 GUI Task 调用一次。`notify_index` 是本任务 `GUI_NotifyIndexTypeDef` 给出的 LCD DMA 完成槽。初始化 LVGL，注册 v8 显示驱动与 Pointer 输入驱动，绑定 LCD DMA 最终回调；以 STARTUP 外观初始化共享颜色 style，由 `view/` 创建全部 Screen 并加载 Boot，再应用 Screen 外观、准备 Main 与 Boot。
- `Service_GUI_ThemeApply(id)`：仅由同一 GUI Task 在 `Init()` 成功后调用，之前返回 `SERVICE_NOT_READY`；整段启动视觉序列（Boot / BootReveal / 淡入 Lock，`0..5200 ms`，由 `service_gui_boot_is_active()` 判定）结束前返回 `SERVICE_BUSY`，既避免 Boot 期间改写共享 Canvas 工作帧，也防止 BootReveal 尾段提前跳变外观。首次生成毛玻璃失败时回滚到原外观。切换 Default/Solid 调色板，刷新共享颜色 style 与 BootReveal/Lock/Main 的壁纸或 Ground，再设置 Music Tab 毛玻璃或薄层；首次切到 Default 时按需生成长期模糊壁纸。
- `uint32_t Service_GUI_Process()`：仅在同一 GUI Task 上下文周期调用。按 FreeRTOS Tick 推进 LVGL 时间，并调用 `lv_timer_handler()` 处理刷新、动画和输入。返回值是调用者本圈结束后该睡的毫秒数（GUI-28），恒为 1 至 `SERVICE_GUI_SLEEP_MAX_MS`（16，等于 `LV_DISP_DEF_REFR_PERIOD`，`gui_service.c` 用 `_Static_assert` 守住）：`lv_timer_handler()` 的返回值减去本圈实际耗时（FreeRTOS Tick），再夹上下限。不能直接按 handler 的返回值睡：`lv_tick` 只在每圈开头推进，handler 运行期间时间不动，返回值接近一整个周期，直接睡会把渲染耗时叠到帧间隔上。输入槽里有尚未取走的命令时只给下限 `SERVICE_GUI_SLEEP_MIN_MS`（1），让下一圈马上 `ConsumeInput`；没有定时器待命（`LV_NO_TIMER_READY`）、handler 已到期或本圈耗时超过返回值，分别落在上限、下限、下限。本函数自己不睡眠，由 GUI Task 在其测量段之外 `vTaskDelay`；忽略返回值（GUI 模拟器每圈固定推进 5 ms）只是不让出 CPU，LVGL 行为不变。新结果到达不提前唤醒 GUI。下限 1 ms 只睡到下一个 Tick，实际 0 至 1 ms。
- `Service_GUI_QueueApply(titles, artists, length, window_index, current_index)`：仅由同一 GUI Task 调用。把一窗曲名与歌手填进 Queue 可见行：第 i 行曲名 Label 显示 `titles[i]`，歌手 Label 显示 `artists[i]`；`artists` 与 `titles` 平行，`NULL` 表示全部行歌手为空，单项可为 `""`（GUI-25：不替换成 `--`，不解析路径）。`length` 为 0 时全部 Hidden，`titles`/`artists` 可为 NULL。`window_index` 是本窗在播放列表上的起点，用于已有行转 head。`current_index` 是正在播放的播放列表下标；无当前曲时为 `SERVICE_GUI_QUEUE_NO_CURRENT`。不包含 APP 的任何头（`music_cells.h`、`ui_cell.h` 等）。Label 会拷贝文本。
- `Service_GUI_ConsumeInput(input)`：仅由同一 GUI Task 调用。取走上一圈 `Process()` 记下的一次点击。无点击时 `command` 为 `SERVICE_GUI_INPUT_NONE` 且返回 `SERVICE_OK`，不用 `SERVICE_NOT_READY` 表示空闲。`MUSIC_QUEUE_SELECT` 时 `param` 为播放列表下标；进度条手势 `MUSIC_SEEK_PRESS` / `MUSIC_SEEK_DRAG` / `MUSIC_SEEK_RELEASE` 时为 0..`SERVICE_GUI_SEEK_SCALE`（1000）千分比，`MUSIC_SEEK_CANCEL`（触摸丢失）时为 0；Settings 页控件投递 `SETTINGS_APPEARANCE`（`0` Solid / `1` Default）、`SETTINGS_VOLUME_DOWN` / `UP`、`SETTINGS_VOLUME_SEGMENT`（`0..9`）、`SETTINGS_AUTOLOCK`（`0..3`）与 `SETTINGS_KEY_PREV` / `NEXT`（键槽 `0..2`）。输入是单槽，后一次覆盖未取走的一次，唯一的合并是：未取走的 `SEEK_PRESS` 遇到 `SEEK_DRAG` 时保留按下、比例取拖动的值（LVGL 同一次读触摸先发 PRESSED 再发 PRESSING）。不包含 APP 的任何头（`music_cells.h`、`ui_cell.h` 等）。
- `Service_GUI_TransportApply(playing)`：仅由同一 GUI Task 调用。把 `MusicPlayPauseIcon` 换成 `LV_SYMBOL_PAUSE` 或 `LV_SYMBOL_PLAY`。
- `Service_GUI_ProgressApply(percent)`：仅由同一 GUI Task 调用。把 `MusicPlayingSlider` 设为 0..100 百分比（进度条内部量程为千分比，乘 10）；Slider 处于 `PRESSED` 时不覆盖当前拖动。不解码、不发跳转命令。
- `Service_GUI_SeekEnable(enabled)`：仅由同一 GUI Task 调用。为假时进度条不响应按压：按下当圈吞掉这次按压（`lv_indev_wait_release`，进度条离开 `PRESSED`），不跟手、不 post 手势事件、父对象不滚动，外观不变（不置灰，GUI-19）；若此刻正在拖动，按 `SeekCancel` 结束。Init 后为假，由调用方按播放快照打开（GUI-10：总时长未知含停止态时不响应）。
- `Service_GUI_SeekCancel()`：仅由同一 GUI Task 调用。结束正在进行的拖动：同样吞掉这次按压的其余部分，手指抬起时不 post 松手或取消；之后的 `ProgressApply` 立即生效。没在拖时什么也不做。用于拖动中显示的曲目身份变化（GUI-10）。
- `Service_GUI_TimeApply(position_ms, duration_ms)`：仅由同一 GUI Task 在 `Init()` 成功后调用，之前返回 `SERVICE_NOT_READY`。记下 Now Playing 时间 Label（view 句柄 `music.time_label`）的“已解码/总时长”，格式 `m:ss/m:ss`，按整秒向下取整；总时长 0 写 `--:--`。只在状态行显示时间时写入 Label，文本未变不重写；不按墙钟走表，显示调用方给出的时间：拖动进度条时调用方给“目标/按下时的总时长”（GUI-10），Service 不区分。Init 时写入初始 `0:00/--:--`。（#72 D0、D1）
- 状态行（GUI-19、#72 D2–D5）：时间 Label 兼作状态行，不另建对象。以下三个接口与 `TimeApply` 同样仅由 GUI Task 在 `Init()` 成功后调用，之前返回 `SERVICE_NOT_READY`。显示优先级“常驻文本 > 跳过提示 > 时间”只在本 Service 内实现，APP 只决定何时调用。
  - `Service_GUI_StatusApply(text)`：非 NULL 时常驻显示该文本（Label 拷贝），并删除正在进行的跳过提示、清零累加数；NULL 时取消常驻，回到时间。
  - `Service_GUI_SkipNoticeApply(added)`：累加跳过数并显示 `Skipped 1 file` / `Skipped k files`，单次 `lv_timer` 在 `SERVICE_GUI_MUSIC_SKIP_NOTICE_MS`（2000）后回到时间并清零累加数；期间再调用则累加并重新计时；有常驻文本时不显示也不累加；`added` 为 0 不做任何事。计时器创建失败返回 `SERVICE_ERROR`，状态行不变。
  - `Service_GUI_StatusFlash()`：以时间 Label 为 var 的 `lv_anim` 在 `SERVICE_GUI_MUSIC_STATUS_FLASH_MS`（300）内把 `text_opa` 淡出再淡回；同一 Label 至多一条闪烁动画，重复调用先删旧动画、恢复不透明再重启。
  - 计时器与动画都按 LVGL tick 计时，模拟器中来自虚拟时钟。两个时长常量在 `gui_service_config.h`。
- `Service_GUI_TitleApply(text, artist)`：仅由同一 GUI Task 在 `Init()` 成功后调用，之前返回 `SERVICE_NOT_READY`；`text` 为 NULL 返回 `SERVICE_INVALID_PARAM`（两列都不改）。曲名与歌手在同一次调用里写入 Now Playing 的曲名 Label（view 句柄 `music.title_label`）与歌手 Label（`music.artist_label`，曲名下方），两者属于同一次应答的曲目身份、同时出现、同时清空（GUI-26）。`text` 是调用方给出的 UTF-8 曲名：曲目显示名、空串（留空）或 `--`；`artist` 为歌手，`NULL` 或 `""` 表示无歌手（留空）；占位文案 `Unknown Artist` 由调用方（GUI 音乐分区）决定，Service 不认识这些语义，只负责画。歌手 Label 为 Ink、Opa `SERVICE_GUI_MUSIC_ARTIST_OPA`（180），宽同曲名，超宽 `LV_LABEL_LONG_DOT` 截断加省略号，文本相同不重写。曲名每次文本变化后按 Label 字体量出像素宽度：宽于 `SERVICE_GUI_MUSIC_TITLE_WIDTH`（192 px）用 `LV_LABEL_LONG_SCROLL_CIRCULAR` 单行循环滚动（`SERVICE_GUI_MUSIC_TITLE_SPEED`，24 px/s），否则 `LV_LABEL_LONG_CLIP` 静止居中；不换行、不截断、不加省略号。文本相同不重写，避免重启滚动。Label 拷贝文本，调用返回后调用方可改写自己的曲名副本。Init 时曲名写入初始 `--`、歌手为空。两个 Label 同用 `font/` 给出的字体：资源包 FONT 解码成功为 Noto Sans CJK SC 12 px（GB2312 与 ASCII），否则回退 `lv_font_montserrat_12`；字集外的字符画占位框（GUI-24）。不包含 APP 的任何头（`music_cells.h`、`ui_cell.h` 等）。
- `Service_GUI_VinylApply(playing, reset_angle)`：仅由同一 GUI Task 调用。`playing` 为真时唱盘从当前角度顺时针匀速续转（`SERVICE_GUI_MAIN_VINYL_REVOLUTION_MS`，6 s 一圈），为假时停在当前角度；`reset_angle` 为真先把角度归零，用于切歌、同曲重选与停止归零。调用方按播放快照在三态变化或需要归零时调用，Service 不读播放快照；重复调用不叠加动画。
- `Service_GUI_QueueScrollLead()`：仅由同一 GUI Task 调用。返回 `QueueTab` 顶部已滚出的整行数，供窗口协议计算下一窗 `Index`。换窗时从当前 `scroll_y` 扣整行高度，不把列表吸回整页。
- `Service_GUI_SettingsApply(state)`：仅由同一 GUI Task 在 `Init()` 成功后调用。把 `Service_GUI_SettingsStateTypeDef` 纯显示参数（外观、音量百分比、自动锁屏下标、三键动作下标 `key_actions[SERVICE_GUI_SETTINGS_CUSTOM_KEYS]`、页头 `Session only` 徽标）刷新到 Settings 页的 A 版分组卡片控件；不包含 APP 枚举头。
- `Service_GUI_IsSettingsVisible()`：仅由同一 GUI Task 调用，不阻塞。仅在 GUI 就绪、启动视觉序列已结束、未处于向 Lock 过渡（`disp->scr_to_load != view->lock`）、活动屏幕为 Main 且分页器已吸附停稳在 Settings 页时返回 `true`；用于 About 低频结温采样门控与离页立即落盘检测。
- `Service_GUI_SettingsAboutApply(about)`：仅由同一 GUI Task 在 `Init()` 成功后调用。把 `Service_GUI_SettingsAboutTypeDef` 纯显示参数（`Firmware`、`SD Card`、`Internal Flash`、`MCU Temp`、`Touch / Font` 5 行文本及 `Internal Flash` 强调色标志）刷新到 Settings 页的 About 卡片；文本未变不重写 Label。
- `Service_GUI_IsTouchAvailable()`：不触发 I2C、不阻塞，透传 `Platform_Touch_IsAvailable()` 报告当前触摸链路是否可用。
- `Service_GUI_IsTrackFontCjkReady()`：仅由 GUI Task 调用，查询 12 px 曲目字体是否已成功解码启用中文字库（而非回退内建 Montserrat 12）。
- `Service_GUI_GetScreenState()`：仅由 GUI Task 调用，不阻塞，返回 `Service_GUI_ScreenStateTypeDef`（`SERVICE_GUI_SCREEN_BOOT` / `LOCK` / `MAIN`）。整个启动视觉序列（`0..5200 ms`）期间返回 `BOOT`；启动结束后纳入 `disp->scr_to_load`，发起锁屏同帧立即返回 `LOCK`、解锁过渡中返回 `MAIN`，消除同帧状态滞后。
- `Service_GUI_TouchActivityCount()`：仅由 GUI Task 调用，返回自 `Init()` 以来有效触摸按压/滑动采样的单调活动序号（无符号回绕），供无操作自动锁屏重置倒计时。
- `Service_GUI_LockScreen()`：仅由 GUI Task 调用，从 Main 以 `SERVICE_GUI_LOCK_FADE_MS`（300 ms）平滑淡出回 Lock（`auto_del = false`，复用 Lock 呼吸动画生命周期）。若当前已在 Lock 屏或正在向 Lock 过渡中则幂等返回 `SERVICE_OK`（绝不误解锁）；若启动序列未结束或存在其他在途切屏动画（如 `Lock -> Main` 解锁淡出，`disp->scr_to_load != NULL`），绝不重入 `lv_scr_load_anim()`，返回 `SERVICE_BUSY` 由调用方延后重试。

重复调用 `Service_GUI_Init()` 返回 `SERVICE_BUSY`。当前 GUI Task 将初始化失败视为致命并调用
`Error_Handler()`；GUI Service 尚未提供部分初始化后的回滚或重试 Interface。

## 编译期依赖

- LVGL v8.3.11 的公开入口 `lvgl.h`；
- `Components/resource_pack` 的公开头（仅 `font/` 用，取 `ResourcePack_LocateFontBin()` 的分段定位与位图上限）；
- `Service/resource` 的 `Service_Resource_GetFont()`、`Service/log` 的 `Service_Log_Post()` 与 Cortex-M7 周期计数器 Adapter（`font/` 用：查询字体载荷、记启动 INFO/WARN、只读测量解码耗时；`Service_Log_Post()` 另由 `gui_service.c` 记触摸故障）；
- `Platform/lcd`、`Platform/touch` 的公开 Interface；
- FreeRTOS 的任务通知和 Tick Interface。

本 Module 不包含 STM32 HAL、CubeMX 外设 Handle 或 LCD/触摸的 Adapter 头文件。

## 资源与运行时路径

两块完整 RGB565 绘制缓冲由本 Module 静态持有，并通过 `.sdram_framebuffer` 放入外部 SDRAM。缓冲首地址按 `PLATFORM_DCACHE_LINE_SIZE` 对齐；SPI DMA 发起前的 D-Cache Clean 仍由下层 LCD Adapter 负责。

曲名字体的解码区 `.sdram_gui_font`（0xA8000 B）归 `font/` 独占，`Service_GUI_Init()` 在创建 Screen 前写入；只经 CPU 读写，不作 DMA 源或目标。启动顺序、MPU、Cache 与容量的 HWD-2 审查见 [font/README.md](font/README.md)。

```text
GUI Task
  -> Service_GUI_Process()
  -> lv_timer_handler()
  -> LVGL v8 flush_cb
  -> Platform_LCD_StartWrite()
  -> ST7789 / SPI DMA
  -> Platform LCD 最终 ISR 回调
  -> Service GUI: lv_disp_flush_ready() + GUI Task 通知
  -> LVGL wait_cb 继续刷新
  -> Process() 返回睡眠毫秒数 -> GUI Task: vTaskDelay（测量段之外）
```

每圈节奏：GUI Task 的一圈依次为 `ConsumeInput`、各应用 `gui_step`、`Process()`（含渲染与等 DMA）、`vTaskDelay`。睡眠让出 CPU 给同级与低优先级任务；屏幕仍只按 16 ms 刷新定时器更新，触摸轮询定时器（`LV_INDEV_DEF_READ_PERIOD` 16 ms）与动画定时器也在各自到期时刻被叫醒，睡眠不会晚于任何一个定时器的到期时刻。松手产生的命令由 `Process()` 内的 LVGL 事件回调写入输入槽，该圈返回下限，下一圈开头即取走。

触摸路径为：

```text
LVGL Pointer read_cb
  -> Platform_Touch_IsAvailable()
  -> 可用：Platform_Touch_ReadRawPoint()
       -> FT6X36 Device / I2C Adapter
       -> 本帧失败：报告 RELEASED（Platform 已重置 I2C，下一帧照常读）
  -> 不可用（初始化失败或连续失败已停用）：向 LVGL 报告 RELEASED，不访问 I2C

Service_GUI_Process()
  -> lv_timer_handler()（含上面的 read_cb）
  -> Platform_Touch_TakeFaultReport()：有故障事件时经 Service_Log_Post() 记 TOUCH 行
```

读点回调本身不记日志；触摸故障日志在 `lv_timer_handler()` 之后取走报告再投递，正常读点没有报告、不投递，每轮故障最多首次失败、恢复、停用三行（HWD-7、DIAG-3，详见 [Platform Touch](../../Platform/touch/README.md)）。

触摸方向、镜像或校准属于 GUI 语义，只能在本 Module 的 `read_cb` 中处理，不能下沉到 Platform Touch。

## 并发约束

- 除 LCD DMA 最终 ISR 中的 `lv_disp_flush_ready()` 外，所有 LVGL API 只能由 GUI Task 调用；
- ISR 只归还当前 flush 缓冲并发送 FromISR 通知，不读取触摸、不创建对象、不执行布局或日志；
- Platform LCD 同时只允许一笔异步传输，GUI Service 通过 LVGL `wait_cb` 等待该传输的最终事件；
- GUI Task 不得在 LCD DMA 正在读取的绘制缓冲上进行 CPU 写入。

## 私有 Modules 与配置

对外全部公开函数与类型清单见上方「公开 Interface」一节（由 `gui_service.h` 声明并导出 `gui_service_config.h` 中的公共尺寸/容量宏）；
以下是 `Service/gui` 内部的实现拆分，不得被 APP 或其他 Service 直接包含或调用。

```text
Service/gui/
├─ gui_service.c / .h / _config.h    GUI Task 生命周期、显示/触摸和 DMA 桥接、ThemeApply 编排
├─ gui_service_input.c / .h          点击命令单槽（Process 写入，下一圈 Consume）；`has_pending` 供睡眠决定只睡下限
├─ gui_service_sleep.c / .h          每圈睡眠时长：定时器返回值减本圈耗时、夹上下限、有待取输入取下限（不含 LVGL，主机测试）
├─ view/                             手写界面：创建全部 Screen、静态样式、对象句柄、默认壁纸
│  ├─ gui_service_view.c / .h        创建顺序、句柄、壁纸入口
│  ├─ gui_service_view_boot.c        Boot / BootReveal
│  ├─ gui_service_view_lock.c        Lock（含上滑解锁与呼吸提示）
│  ├─ gui_service_view_main.c        Main 外壳：状态栏、分页视口、三张内容页、圆点
│  ├─ gui_service_view_music.c       Music 标签视图：Now Playing、Queue 容器、Library
│  ├─ gui_service_view_settings.c    Settings 页：A 版分组直达卡片（页头 + Display & Audio / Custom Keys / About）
│  ├─ gui_service_view_wallpaper*    默认壁纸描述符与固件 SDRAM 像素区
│  └─ README.md
├─ theme/                            调色板角色与共享颜色 style、Screen 壁纸/Ground
├─ boot/                             启动视觉序列：Boot → BootReveal → Lock
│  ├─ gui_service_boot.c / .h
│  ├─ gui_service_boot_config.h
│  └─ README.md
├─ main/                             Main Screen 的运行时编排
│  ├─ gui_service_main.c / .h
│  ├─ pager/                         循环分页、吸附、重排与圆点动画
│  ├─ queue/                         按 Length 构造 Queue 行并滑窗复用
│  ├─ transport/                     Now Playing 三键、进度条手势（按下/拖动/松手/取消）、PLAY/PAUSE 与时间 Label（兼作状态行）
│  ├─ title/                         Now Playing 曲名与歌手 Label：同次写两列，曲名按像素宽度选静止居中或循环滚动
│  ├─ vinyl/                         假唱盘第一帧绑到唱盘 Image，并按 playing 旋转
│  ├─ settings/                      Settings 页点按投递与 A 版分组卡片显示状态刷新
│  ├─ background/                    壁纸模糊、局部裁剪；Solid 薄层
│  └─ README.md
├─ canvas/                           可复用的 Canvas 离屏处理
│  ├─ gui_service_canvas.c / .h
│  ├─ gui_service_canvas_compositor.c / .h
│  ├─ gui_service_canvas_config.h
│  └─ README.md
└─ font/                             曲名字体：启动时解码资源包 FONT，失败回退 Montserrat
   ├─ gui_service_font.c / .h         查询资源、解码到 .sdram_gui_font、给出曲名字体
   ├─ gui_service_font_decoder.c / .h
   └─ README.md
```

- `gui_service.c`：GUI Task 生命周期、LVGL 显示/输入驱动注册，以及 LCD DMA
  刷新桥接。它只编排内部 Module，不持有离屏 Canvas 工作区或启动动画细节。Init 顺序为：
  共享颜色 style → `view/` 创建界面 → Screen 外观 → Main → Boot 背景 → Boot 序列。
  `Service_GUI_ThemeApply()` 也在这里编排：选调色板 → 刷新 style 与 Screen → Main 外观。
- `view/`：唯一创建界面对象的 Module，发布 `Service_GUI_ViewTypeDef` 句柄供其他私有
  Module 使用；颜色只按角色引用 `theme/` 的共享 style。Boot 切走后被删除，其句柄回到 NULL。
  详见 [view/README.md](view/README.md)。
- `theme/`：`gui_service_theme.c` 持有 Default/Solid 调色板、当前索引和按角色取色（不含
  LVGL，主机测试覆盖）；`gui_service_theme_style.c` 持有 5 × 5 个只含一项颜色的共享
  style，切外观时刷新颜色并 `lv_obj_report_style_change()`，同时设置 Screen 壁纸或 Ground。
  不是状态机，不与电量/时间混装。
- `boot/gui_service_boot.c`：启动视觉序列 Module。Default 下调用通用 Canvas Module 生成并
  绑定 Boot 的模糊背景；`service_gui_boot_start()` 排定 Boot 保持后淡出到 BootReveal（Boot 随切换
  结束被 LVGL 删除），并启动 Arc 相位动画。BootReveal 的 `SCREEN_LOADED` 回调以
  `lv_async_call()` 延后一轮 LVGL 调度，再发起到 Lock 的 Fade；Lock 收到该次切换的
  `SCREEN_LOADED` 并结束淡入后，`service_gui_boot_is_active()` 才转为 `false`，供
  `Service_GUI_ThemeApply()`、`Service_GUI_GetScreenState()` 与 `Service_GUI_LockScreen()` 统一判定启动是否收尾。
  Boot 直接使用共享 Canvas 工作帧作为背景，故启动期间不得再次
  执行 Canvas 模糊；GUI Service 先调用 Main Module 复制其长期模糊壁纸，再调用本
  Module 占用共享工作帧，MainPager 的滚动更新只读取 Main 自己的副本，不会改写 Boot。
- `canvas/gui_service_canvas.c`：通用 Canvas Module。它独占可复用的全屏 SDRAM 模糊工作区，另持有
  Now Playing 假唱盘独立缓冲。模糊接收调用方给定的图片和半径；假唱盘由 compositor 写入纯色圆。
  隐藏 Canvas 对象挂在 display top layer，不随 Boot Screen 销毁。`gui_service_canvas_compositor.c`
  提供裁剪、毛玻璃区域合成和纯色圆合成；Canvas 不把图片绑到界面对象。
- `font/gui_service_font_decoder.c`：把资源包 FONT 条目里的 `lv_font_conv` bin 解码成 LVGL `fmt_txt` 字体，只读输入 bin，把字形描述、cmap、字距和重排后的位图写进调用者给定的输出区（先 Measure 取大小，再 Build）；不使用 LVGL 堆。`font/gui_service_font.c` 在 `Service_GUI_Init()` 中（创建 Screen 前）查询 `Service_Resource_GetFont()` 并调用它，结果写进 `.sdram_gui_font`；成功记 INFO（字形数、解码耗时），不可用或失败记 WARN 并让曲名 Label 回退 Montserrat 12，其他 Label 不变。详见 [font/README.md](font/README.md)。
- `main/gui_service_main.c`：Main Screen 的私有编排入口。它先调用 Pager Module 解析布局、
  定位 MusicPage 至中间物理槽位并绑定循环分页，再依次准备 Queue（打开 QueueTab 滚动）、
  Transport（三键与进度条）、Title（初始 `--`）、Vinyl（假唱盘第一帧）、Settings（绑定
  A 版分组卡片全部控件点击回调并写入初始显示/About 占位），最后调用 Background Module。
  `service_gui_main_apply_theme()` 供 ThemeApply 更新 Music 毛玻璃或薄层；`service_gui_main_is_settings_active()`
  透传 Pager 的 Settings 页停稳可见性。入口本身不持有 UI 状态或离屏图像。
- `main/settings/`：只持有 Settings 视图句柄引用与 `Internal Flash` 强调色状态；绑定 Appearance、
  Volume（`-/+` 与 10 格分段柱）、Auto-Lock 四联胶囊与 Custom Keys 三行步进器的 `CLICKED` 回调并
  经 `gui_service_input` 单槽投递，同时提供 `service_gui_main_settings_apply()` 与
  `service_gui_main_settings_apply_about()` 刷新显示与页头 `Session only` 徽标。不包含任何 APP 头。
- `main/pager/`：只持有三张 Main Page 的物理槽位、程序化吸附状态和逻辑圆点状态。它监听
  `MainPageContainer` 的 `LV_EVENT_SCROLL_END`，以 50% 阈值吸附至相邻槽位，并在两端轮换既有
  Page 后无动画回中实现循环。它不依赖 Canvas、Platform LCD 或壁纸资源。
- `main/queue/`：只持有 Queue 可见行对象。行工厂按 Length 在 `QueueTab` 中构造行，窗口滑动时
  转 head 改字，并套用当前/非当前样式（Border Opa、曲名颜色角色，不改 Width）。点按
  `CLICKED` 只刷新行样式并 `post` 选曲命令。用 `QueueScrollLead` 报告滚出顶部的整行数。
  不包含 APP 的任何头（`music_cells.h`、`ui_cell.h` 等）。
- `main/transport/`：给 Now Playing 三键挂 `CLICKED`、给进度条挂 `PRESSED`/`PRESSING`/`RELEASED`/`PRESS_LOST`，`post` 上一首/播放暂停/下一首/进度条手势；
  `TransportApply` 只改播放符号，`ProgressApply` 改进度条（拖动中不写回），`SeekEnable`/`SeekCancel` 吞掉不响应或已取消的按压，`TimeApply` 格式化时间；
  时间 Label 兼作状态行，本 Module 持有常驻标志、跳过累加数、提示计时器与闪烁动画，按“常驻 > 提示 > 时间”
  决定 Label 文本。不包含游标头或播放合同头，停止原因短语由 APP 给出。
- `main/vinyl/`：把 Canvas 假唱盘第一帧绑到唱盘 Image，并按 `VinylApply` 用一条以该 Image 为 var 的 lv_anim
  绕圆心顺时针旋转；暂停删动画保留角度，按调用方要求归零。角度只存在 lv_img 对象里，不读游标或快照、不按墙钟走表。
- `main/background/`：只持有 Main 的长期模糊壁纸和 `MusicModeTabs` SDRAM 裁剪背景。Default
  下首次需要时生成模糊壁纸，并监听 `MainPageContainer` 的 `LV_EVENT_SCROLL`，按目标控件当前坐标
  重裁剪背景；Solid 下改为半透明 Wash 薄层、跳过裁剪。它不维护分页槽位、吸附或圆点状态；除
  `MusicModeTabs` 的背景源与背景 Opa 外，不覆盖 `view/` 创建对象的视觉 Style。

`gui_service_config.h` 集中维护本模块的固定资源与样式配置（绘制缓冲行数、切回 Lock 淡出时长 `SERVICE_GUI_LOCK_FADE_MS`、睡眠上下限、音乐状态行跳过提示与闪烁时长、Now Playing 排版参数，以及 Settings 页分段/档位/按键/About 计数与卡片/胶囊/步进器不透明度常量）；真机 tick 下的观感进板级验收。改变绘制缓冲行数会同时影响 SDRAM 占用、SPI 刷新分块数量和 LVGL 的双缓冲等待行为，必须结合显示帧率与 D-Cache 约束验证。

`boot/gui_service_boot_config.h` 保存启动 Arc 的统一周期、伸缩范围、起始偏移、Boot
背景模糊半径、Boot 保持与淡出时间，以及 BootReveal 停留/Fade 时间，允许在不改动画流程
的前提下根据真机观感调节。通用 Canvas Module 不持有 Boot 专属的参数。

## 验证

- 主机测试：`Tests/gui_theme`（调色板）、`Tests/gui_canvas`（合成）、`Tests/gui_font`（字体 bin 解码器）、`Tests/gui_task`（输入单槽、睡眠时长计算）、`Tests/music_gui`（窗口协议、Transport）。睡眠时长的主机测试只证明减耗时、夹上下限与有待取输入取下限的算术，不证明 `Process()` 里传的耗时与待取标志取得对，也不证明真实节拍。
- 界面等价性：`./Tools/gui_simulator/run-scenarios.ps1` 在 PC 上原样运行本 Module，逐帧比对场景基线；见 [Tools/gui_simulator/README.md](../../Tools/gui_simulator/README.md)。模拟器忽略 `Process()` 的返回值，不覆盖睡眠。
- 板级：显示刷新、DMA、触摸与真实帧率仍须上板（`hw:pending`）；睡眠后的 CPU 空闲比例、最长帧与松手到出声时延同样只能上板量。
