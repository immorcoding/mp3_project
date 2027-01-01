# GUI 模拟器

在 Windows PC 上运行**真实的** LVGL v8.3.11、`Service/gui`（含手写界面 `view/`）与 APP 应用注册表 `APP/apps/app_table.c`、`APP/ui_cell`、音乐的界面数据格子与音乐 GUI 分区 `APP/apps/music/gui`，以及完整的设置应用 `APP/apps/settings/*`（只读快照、双槽持久化、按键分发、About 前台与 Settings GUI 分区），用 SDL2 窗口替代 ST7789 + FT6X36。目的是在不烧录的情况下迭代界面与 GUI 运行时（Canvas、Pager、主题、Queue、Transport、Settings），并用场景回归守住界面等价性（ADR-0016）。

本工程是独立 host CMake 工程，不进入目标固件，不是板级验收（`PASS_HOST_ONLY` 也不算，见 `docs/shape/sources/verification.md`）。

## 构建与运行

需要 MinGW-w64 GCC、CMake ≥ 3.22、Ninja。SDL2 2.32.10 官方 MinGW 开发包由 CMake 首次配置时下载，并以 SHA256 固定。

```powershell
cmake -S Tools/gui_simulator -B build/gui_simulator -G Ninja -DCMAKE_C_COMPILER=gcc
cmake --build build/gui_simulator
./build/gui_simulator/gui_simulator.exe
```

窗口为 240×320 的 2 倍放大（`SIM_DISPLAY_ZOOM`）。鼠标左键 = 触摸；`T` 经 `gui_settings_toggle_appearance()` 切换 Default/Solid 主题（与 Settings 页共享同一外观真值）；`1 / 2 / 3` 经 `Settings_KeyPress()` 触发三路自定义物理按键（Key 1..3，支持主界面与锁屏盲操分发）；`C` 在拔卡与重新挂载之间切换并把曲库代次 +1（拔卡：假前台当圈发布代次 0 的空窗，真实音乐分区 CLEAR 清空 Queue；假播放后端在播放或暂停中按拔卡停止，无当前曲，播放键、时间、进度与唱盘随快照归零；无卡再按播放，同一圈按 NOT_READY 停止，不出现开启中的播放态（#219）；重新挂载：假前台隔一圈按最新窗口需求应答，无当前曲故无高亮）；`G` 模拟重扫：代次 +1，但已显示的 Queue 窗口保留到下一次应答，用于制造过期窗口（点旧窗口的行，假后端按 CATALOG_CHANGED 停止）；`E` 模拟重扫得到空库（再按一次恢复固定曲库），代次 +1，之后按播放得到 `No tracks` 与曲名 `--`；`S` 挂起/恢复假播放后端的命令处理（挂起时命令只入队、位置照走，FIFO 满后 `playback_command_send()` 返回队列满，stdout 打印 `[playback] queue full` 与 `[log]` 行；恢复后一圈处理完）；`B` 让假后端之后一次开启应答为坏文件（连按 k 次则之后 k 次开启都坏）：按 B5 沿最近一次移动的方向跳到下一首、跳过数 +1，连跳数达到曲目数（16）即按 ALL_BAD 停止；`R` 让假后端按 K1 枚举顺序以下一个非 NONE 原因立即停止（停止态也再停一次，停止次数 +1；CARD_REMOVED、NOT_READY、NO_TRACK、CATALOG_CHANGED 变为无当前曲，AUDIO_FAULT 锁存，之后停止态按播放或点行只让停止次数 +1，重启模拟器才解除）；`A` 在 stdout 打印 `[anim] running N`（LVGL 运行中动画数，核对唱盘旋转与状态行闪烁不叠加）；`L` 调用 `Service_GUI_LockScreen()` 以 300 ms 淡出回到 Lock（复用 Lock 呼吸随屏幕启停的生命周期）；`Esc` 退出。启动后约 5.2 s 进入 Lock，向上拖动解锁。

## 脚本参数（无人值守截图）

时间以 `Service_GUI_Init()` 完成为 0，单位为 ms；坐标为 LCD 像素。给出任一动作时，默认改用**确定性虚拟时钟**（每圈主循环固定推进 5 ms，与墙钟无关，同样输入总得到逐像素相同的帧），最后一个动作完成后自动退出。

| 参数 | 含义 |
| --- | --- |
| `--shot T:name` | T 时保存 `<out-dir>/name.bmp`，并打印 `[shot] name <帧哈希>` |
| `--tap T:x,y` | T 时点按（按住 80 ms） |
| `--drag T:x0,y0:x1,y1:D` | T 时按下，D ms 内线性拖动后松开 |
| `--anims T:name` | T 时打印 `[anims] name N`（LVGL 运行中动画数）；`run-scenarios.ps1` 以键 `anims.name` 与基线比对 |
| `--key T:c` | T 时触发按键 `c` |
| `--name-fail T:N` | T 时切换假前台第 N 首（播放列表位置）的名字是否取不到：取不到时按生产防御分支应答代次 0，stdout 打印 `[music] Name fail idx=N gen=G`（#218 前是 `[storage]`） |
| `--name-delay T:K` | T 起假前台答曲名需求前多等 K 圈（每圈 5 ms）；0 恢复为下一圈应答。用于拍空白帧与过期应答丢弃 |
| `--window-delay T:K` | T 起假前台答窗口需求前多等 K 圈；0 恢复为下一圈应答。生产逐步读一行填满一窗要十余步，用于拍快速滑动时手指追上窗口的情形 |
| `--seek-echo-delay T:MS` | T 起假播放后端队首的 SEEK 先等 MS 毫秒（虚拟时钟）再处理，期间后面的命令也等着、播放位置照走；0 恢复为下一圈处理。用于拍“松手后停在目标、等回显” |
| `--out-dir DIR` | 截图目录，默认当前目录 |
| `--hidden` | 不显示窗口 |
| `--realtime` | 脚本模式下仍按墙钟运行 |
| `--font-unavailable` | 启动时不安装字体资源：`Service_Resource_GetFont()` 报告不可用（同板上仍是资源包 v2），GUI 记 WARN，唱盘页曲名与 Queue 曲名、歌手回退 Montserrat 12，Settings About 的 `Touch / Font` 显示 `OK / Built-in` |
| `--flash-unavailable` | 模拟 Flash 机内卷未挂载，Settings 后台发布 `Session only` 降级态（页头显示强调色 `Session only` 胶囊并保持当前会话内存可调），同时 About 卡片的 `Internal Flash` 显示强调色 `Unavailable` |
| `--settings-saved` | 启动前在模拟机内盘预置合法 `SETTINGA.DAT`（`gen=3`，`Default / 75% / 3m / Prev,Vol+,Vol-`），验证 Boot 期 `ThemeApply` 忙重试异步追平与后续交替写盘 B 槽 |

示例（解锁、播放、切到 Queue 并截图）：

```powershell
./build/gui_simulator/gui_simulator.exe `
  --drag 6000:120,290:120,80:250 --tap 7500:120,260 `
  --tap 9000:125,28 --shot 9500:queue
```

## 场景回归

`scenarios/*.args` 每行一个参数（`#` 开头为注释），`scenarios/*.expected` 记录每张截图的帧哈希。当前场景：`boot_lock`（开机序列）、`unlock_main`、`music_transport`（播放/暂停/切歌/拖进度）、`queue`（选曲、滚动、Library）、`pager`（循环翻页与回弹）、`theme_toggle`（运行时切主题）、`theme_default`（Default 毛玻璃随横滑重裁剪）、`vinyl_rotation`（唱盘播放起转、暂停保角、恢复续转、切歌归零、翻页进出、反复切换与清空）、`music_snapshot`（停止态开播、总时长未知到已知、暂停冻结、恢复、切歌归零、Queue 不自动跟随）、`music_paused_switch`（暂停中上一首/下一首保持暂停、暂停中点行开播）、`music_echo`（挂起后端时冻结与位置照走、点行触发队列满撤回高亮、恢复后追上）、`music_seek`（总时长未知时不跟手；播放中、暂停中拖动预览并松手跳到目标）、`music_seek_preview`（慢拖 2 s 途中两帧预览不同目标，样式不变，松手跳到目标）、`music_seek_hold`（`--seek-echo-delay 1500`：松手后 0.5 s、1.5 s 两帧时间都停在目标，回显后按落点显示并继续走）、`music_seek_unknown`（停止态拖动不跟手；切歌后开启中按下，这次按压被吞掉，总时长已知后手指仍在拖也不跟手、不置灰）、`music_seek_vinyl`（播放中跳到 0 与往后跳唱盘都不归零、继续转，之后按下一首才归零）、`music_seek_paused`（暂停中跳到约一半保持暂停、唱盘静止、时间停在落点，按播放后从落点走）、`music_seek_track_change`（先跳到曲末前约 4 s，再按住进度条，本曲放完前进时拖动取消、按新曲快照显示，松手不发命令，stdout 只有一条 `[playback] seek`）、`music_card_removed`（拔卡停止归零、状态行 `No SD card` 与闪烁、Queue 清空、无卡按播放得到 `SD card not ready`、重新挂载后开播）、`music_stop_reasons`（`G` 后点旧行得到 `Library changed`、`R` 逐个拍 9 个停止原因短语、停止后按下一首清除短语、AUDIO_FAULT 锁存后再按播放闪一次）、`music_bad_file`（`Skipped 1 file` 提示与 2 s 到期、连续跳过累加并重新计时、整轮坏文件 `No playable files` 取代提示）、`music_title`（曲名：无当前曲 `--`、短名静止居中、超长英文名循环滚动、拔卡 `--`、空库开播 `--` 与 `No tracks`）、`music_title_play_start`（应答延迟 8 圈时开播：开启应答把代次 0 → 1 后名字保留、不闪空白）、`music_title_switch`（应答延迟 20 圈时切歌：应答前曲名区留空、时间 `0:00/--:--`，应答后显示新名）、`music_title_next_burst`（应答延迟 20 圈时连按三次 NEXT：过期应答丢弃、全程留空，只显示最后一首）、`music_title_bad_file`（坏文件跳过：候选名与 `Skipped 1 file` 同时显示）、`music_title_unavailable`（`--name-fail` 让第 2 首取不到：曲名 `--`、播放照常，下一首恢复）、`music_title_cjk_short`（中文短名 `晴天` 静止居中，Default 与 Solid 外观）、`music_title_mixed`（中英混排 `Jay Chou 周杰伦 - 晴天` 同一行基线一致）、`music_title_cjk_long`（中文长名循环滚动，相隔 2 s 两帧）、`music_title_missing_glyph`（`繁體 龍 喆 镕`：字集外的 4 个字各画占位框，镕不得画成同一 FORMAT0 子表的首字锝；`a.b.MP3` 显示 `a.b`）、`music_title_font_fallback`（`--font-unavailable`：英文名用 Montserrat 正常、中文与 `é ® – ™` 画占位框）、`music_title_latin1`（位置 9 的假 TIT2 `Beyoncé® – Halo™`：唱盘页曲名用资源包字体，`é ® – ™` 都有字形；#148）、`music_title_tagged`（曲名来源：无标签的位置 4 回退文件主名，位置 5 显示假 TIT2 `Experience (Einaudi Live)`）、`music_artist`（唱盘页歌手行，GUI-26/27：无歌手 `Unknown Artist`、有歌手、切歌时两行同时留空、多歌手、中文歌手、超长歌手截断加省略号、拔卡后曲名 `--` 歌手为空，切歌留空之外的六类状态在上电外观 Solid 与 Default（`*_default`）下各拍一遍）、`queue_tags`（Queue 行三类行态同屏：标题 + 歌手、标题无歌手、回退文件主名；滚到末尾换窗后 `a.b` 与中文文件主名均无 `Music/` 前缀）、`queue_track_text`（Queue 曲名与歌手用资源包 Noto 12 px、#147 方案 B 行排布：中文标题 + 中文歌手、`é ® – ™` 西文行与宽于一行的歌手截断加省略号、无歌手行显示 `Unknown Artist`（GUI-25），Solid 与 Default 外观；#149）、`queue_long_scroll`（当前行超长英文名在 Queue 循环滚动，相隔 2 s 两帧；同屏中文文件主名用 Noto）、`queue_back_scroll`（`--window-delay` 12 圈时滚到末尾后快速回滑跨窗，途中顶行之上不露空白；列表末尾与首行照常回弹，GUI-16、#157）、`queue_forward_fling`（同样延迟下从列表起点快速前滑三次，途中底部不露空白、停在末尾）、`queue_remount_top`（同样延迟下滚到靠下后拔卡、插卡：拖动途中拔卡与快速前滑的惯性途中拔卡两种，重扫完成后 Queue 第一窗都从第 1 首起画在顶部，不留整屏空白；#227）、`queue_font_fallback`（`--font-unavailable`：Queue 两个 Label 回退 Montserrat 12，行高随之变矮，英文正常、中文与 `é ® – ™` 画占位框）、`lock_anim`（Lock 呼吸随屏幕启停：Lock 显示时动画数 1、解锁后 Main 显示期间 0、按 `L` 回到 Lock 后恢复为 1）、`settings_navigation`（Music ↔ Settings 进出导航、纵滑到底/回顶与横滑切页无冲突）、`settings_appearance`（Solid/Default 外观切换与 `T` 键单真值同步）、`settings_volume`（音量 `- / +` 步进、`10` 格分段直达与 `0% / 100%` 边界夹紧）、`settings_font_fallback`（`--font-unavailable` 无字库回退整页零缺字）、`settings_saved`（`--settings-saved` 验证 BootReveal `4500 ms` 保持 Solid 不提前跳变、`5200 ms` 进 Lock 后自动追平 Default 与交替写盘 B 槽）、`settings_session_only`（`--flash-unavailable` 无盘降级页头 `Session only` 胶囊与内存可调）、`settings_about`（About 5 行真实数据源、2 s 结温刷新、SD 拔插同步与锁屏停采）、`settings_about_flash_unavailable`（`--flash-unavailable` 下 About `Internal Flash` 强调色 `Unavailable`）、`settings_keys_cycle`（Auto-Lock 四档与 Custom Keys 7 种动作前后循环及 Boot 期忽略按键）、`settings_autolock_blind`（触摸重置、1 min 自动锁屏、锁屏按 `1/2/3` 盲操不误解锁/起播/调音量、解锁回页不断音，以及锁屏淡出中上滑忽略与解锁淡出中按 `1` 挂起回锁不崩溃）与 `settings_e2e_journey`（单会话全链路：Music → Settings → Default/70%/1m → About SD 拔插与结温刷新 → 起播并配置 Key 1..3 → 1 min 自动锁屏 → Lock 屏盲操锁屏键不解锁、切歌与调音量 80% 停稳落盘 → 上滑解锁回 Settings 同步 → 横滑回 Music 持续播放新曲）；共 54 个场景、275 帧与 10 个动画数断言。`scenarios/*.expected` 中 `anims.<name> N` 行是 `--anims` 的动画数断言，与帧哈希一同比对。改动 `Service/gui/`、`APP/apps/music/gui/`、`APP/apps/settings/`、`APP/ui_cell/`、音乐的界面数据格子定义、播放合同头或替身实现的前台流程/Log 头后必须跑（CHANGED 按 `scripts/rules/verification.psd1` 的 `GuiScenarioPathPatterns` 自动加跑）；新增界面时补场景。`vinyl_rotation`、`music_card_removed`、`music_stop_reasons`、`music_title`、`music_title_cjk_long` 的 `--key a` 行在 stdout 打印动画数（`music_stop_reasons` 连按两次播放后只比静止时多一条闪烁动画），`music_echo` 打印队列满日志，`music_seek*` 打印假后端执行的 `[playback] seek idx=N land=MS` 与忽略的 `[playback] seek seq N ignored`，均不参与哈希比对，作为日志证据。名为 `*_flash` 的帧拍在约 300 ms 闪烁的中途。

```powershell
./Tools/gui_simulator/run-scenarios.ps1              # 全部场景与基线比对
./Tools/gui_simulator/run-scenarios.ps1 -Scenario queue
./Tools/gui_simulator/run-scenarios.ps1 -Update      # 有意的视觉变化确认后重写基线
./Tools/gui_simulator/run-scenarios.ps1 -SdlSourceDir <已解压的 SDL2 包>  # 复用已下载的 SDL2，不联网
```

### 基线对比模式（GUI-4 看图）

```powershell
./Tools/gui_simulator/run-scenarios.ps1 -BaselineRef <提交号> [-Scenario queue] [-CompareOutDir <目录>] [-SdlSourceDir <SDL2 包>]
```

只读：在会话临时目录（`$CLAUDE_JOB_DIR/tmp`，无则系统临时目录）建临时 worktree 检出该提交，单独构建并以确定性虚拟时钟渲染其场景；当前工作树（含未提交改动）同样渲染，也构建到会话临时目录、用后清理，不写 FULL 共用的 `build/gui_simulator`；逐帧按帧哈希比较，列出变化帧（与动画数断言变化），并为每个变化帧输出 `<场景>/<帧>.png`：左基线、中当前、右差异掩膜（红色为不同像素）。无变化时报告“共 0 帧变化”。结束后移除临时 worktree；不改基线文件、不用 stash、不动当前工作树，对比本身不判失败（退出码 0），由人看图决定是否 `-Update`（`-BaselineRef` 与 `-Update` 不能同时给出，会报错）。路径要短（Windows MAX_PATH），默认已放在临时目录；SDL2 默认只读复用 `build/gui_simulator/_deps/sdl2_mingw-src`，否则按 CMake 联网下载，可用 `-SdlSourceDir` 指定。只在 `Tools/gui_simulator/scenarios` 已存在的提交上可用。自测：`scripts/gui-compare-baseline.Tests.ps1`（假模拟器构建器，纳入 FAST）。

截图保存在 `build/gui_simulator/shots/<场景>/`。哈希不一致时打开对应 BMP 与上一版比对；只有确认变化是有意的，才用 `-Update` 重写基线，并在提交说明里写明原因。PC 上 FPS/内存浮层已关闭，避免实现细节让基线漂移。

LVGL 在动画链表为空时暂停动画定时器、新动画开始时恢复，恢复后的首拍不落在原有 `LV_DISP_DEF_REFR_PERIOD` 节拍上；因此「播放前是否还有别的动画在跑」会改变唱盘角度、状态行闪烁透明度与翻页回弹位置的采样相位。#106 停止解锁后的 Lock 呼吸后，正是这一相位变化使 12 个场景的 50 帧重录（布局、颜色、文字不变）。曲名超长时循环滚动是常驻动画，同样会移动其他动画的采样相位。

刷新节拍同样决定曲名的空白能否被拍到：屏幕约每 20 ms 刷新一次，而默认名字晚一圈（5 ms）READY，切歌后的空白通常落不进任何一帧。要拍空白帧或证明“没有空白帧”，场景先用 `--name-delay` 把应答拉长到超过一个刷新周期（`music_title_play_start`、`music_title_switch`、`music_title_next_burst`）。

## 替身边界

编译真实的 `Service/gui`、APP 注册表（`app_table.c`，`sim_main.c` 调 `app_table_boot_init()` 并和产品 `gui_task.c` 一样遍历 `gui_init`、`gui_step`，每圈在 `gui_step` 之前替身前后台任务遍历 `foreground_step` 与 `background_step`）、`ui_cell`（真实的短锁与格子）、音乐的格子定义（`music_cells.c`）与音乐 GUI 分区（`gui_music*.c`），以及完整的设置应用 `APP/apps/settings/*`（`settings_store.c`、`settings_persistence.c`、`settings_about.c`、`settings_keys.c`、`settings_foreground.c`、`settings_background.c`、`gui/gui_settings.c`）；只替换它们已有的 Seam，不改生产代码：

| 产品依赖 | 模拟器替身 |
| --- | --- |
| `Platform/lcd`：`SetTransferCallback` / `StartWrite` | `fakes/platform_lcd_sim.c`：同步拷入 SDL 帧缓冲，随即发布 `TRANSFER_COMPLETE` |
| `Platform/touch`：`IsAvailable` / `ReadRawPoint` | `fakes/platform_touch_sim.c`：鼠标左键或脚本触点 |
| FreeRTOS `FreeRTOS.h` / `task.h` | `shim/` 同路径头 + `fakes/freertos_sim.c`：Tick 取模拟器时钟（`sim_clock.c`，交互时为 `SDL_GetTicks()`，脚本时为虚拟时钟），通知为计数器 |
| 链接脚本资源区 `__external_resource_vinyl_*`、`__external_resource_font_*`、GUI 字体解码区 `__gui_font_decode_*` 与壁纸像素区；`Service/resource` 的 `Service_Resource_GetFont()` | `fakes/resource_sim.c`：asm 定义与固件同名、同大小的符号（FONT 区与解码区放 `.bss`），定义 `service_gui_view_wallpaper_pixels`，启动时拷入 `Resources/imgs/` 的唱盘与壁纸打包源，以及 `Resources/fonts/noto_sans_cjk_sc_12_4bpp.bin` 的同一份字节（构建期由 `cmake/embed_bin.cmake` 生成字节数组，不入库）；按生产头实现字体查询，`--font-unavailable` 时报告不可用。真实的 `Service/gui/font` 解码器与字体子模块照常运行；固件专用的 `gui_service_view_wallpaper_region.c` 不编译 |
| Cortex-M7 周期计数器 Adapter | `fakes/cycle_counter_sim.c`：SDL 高精度计数器，只用于字体解码耗时日志（不参与帧哈希，PC 耗时不代表板上） |
| `lv_conf.h` | `config/sim_lv_conf.h`：包装产品配置，只关 DMA2D、`.lvgl_large_ram_array` 段与 FPS/内存浮层 |
| 音乐前台流程：`music_foreground_step()`、`music_foreground_boot_init()`，以及前台任务的叫醒函数 `foreground_task_wake()`、读音频块池就绪数的 `audio_reader_block_*` | `fakes/music_sim.c`（#218，取代 `fakes/storage_sim.c`）：16 首固定曲目——原 10 首英文曲目（第 0–9 首，没有目录与扩展名）、5 个中文与文件名规则样本（第 10–14 首：`Music/a.b.MP3`、`Music/繁體 龍 喆 镕.mp3`、中文长名、`Music/Jay Chou 周杰伦 - 晴天.mp3`、`Music/晴天.mp3`）、最后一首超长英文名（第 15 首，需要滚动；开播后按上一首先绕到它，再依次到第 14、13…首）；超过一窗 12 条，Queue 滚到末尾时按窗口协议换窗。`E` 键切换空库；窗口行与曲名都按生产给出 {曲目显示名 `Title`, 歌手 `Artist`}（窗口行不含路径）：`music_sim_tags` 中的第 5 首（`Experience`）给出假 TIT2 `Experience (Einaudi Live)` 与 TPE1 `Ludovico Einaudi`，位置 6（`Merry Christmas Mr. Lawrence`）给出同名 TIT2 与多值 TPE1 连写的 `Ryuichi Sakamoto / David Sylvian`，第 7 首（`Kiss the Rain`）给出假 TIT2 `Kiss the Rain (Live)`、无 TPE1，位置 8 给出中文 TIT2 `晴天（2003 年演唱会现场版）` 与 TPE1 `周杰伦`，位置 9 给出 `Beyoncé® – Halo™` 与宽于 Queue 一行的西文 TPE1（不读标签字节，替代生产 `catalog_track_text_read()` 的“取到”结果），其余曲目经真实的 `catalog_display_name()` 回退文件主名、歌手为空。**经真实的 `ui_cell` 格子发布**：读 GUI 写的两个需求格，把结果写进两个结果格，结果带回所答的需求序号。**保持“一次答一个”的节奏**（窗口和曲名各一个应答者）：手上有需求时不看新需求，等够延迟后回答手上这个；答完隔一圈才取最新值；最新值和上次答过的相同就不答；启动和重新挂载时必答；每圈顺序是 假前台 → 假播放 → GUI step，所以应答落在和旧假 Storage 相同的圈上，42 个场景的帧哈希不变。窗口一次填完，不模拟生产的逐步读一行、行缓存与 `SERVICE_BUSY` 重试（GUI 侧只见整窗，二者不可区分）；不模拟打开失败、读取错误等标签侧回退与读取耗时；名称同生产：代次不符、越界或未挂载应答代次 0；脚本开关 `--name-fail`、`--name-delay`、`--window-delay`；另给假播放后端提供当前代次与曲目数 |
| `APP/tasks/playback`：`playback_contract.h` 的 `playback_command_send()` / `playback_snapshot_read()` | `fakes/playback_sim.c`：命令 FIFO 深度取 `PLAYBACK_COMMAND_QUEUE_DEPTH`（8）；`sim_main.c` 每圈在各应用 `gui_step` 之前调 `playback_sim_step()`，把 FIFO 取空并回显序号（挂起时跳过），再按虚拟时钟推进；按 #71 K3 命令表、K4 字段与 K5 转换点响应；每次从曲首开启一首（SELECT、播放/暂停中 NEXT/PREV、停止态开播、播完前进、跳过坏文件后开下一首）`TrackStartCount` 加 1；SEEK 先核对曲目身份（停止态、无当前曲、身份不符、开启中或总时长未知一律忽略并回显），然后 `PositionMs = min(TargetMs, DurationMs)`，`TrackStartCount` 不变，播放中落在末尾则下一圈按播完前进、暂停中停在末尾；FIFO 里连续的 SEEK 只执行最后一条（最新者胜），被跳过的同样回显；`--seek-echo-delay` 拉长 SEEK 的回显；开启后约 100 ms 应答：确认代次（开机首播从代次 0 变为当前代次）、给出总时长（第 k 首 2:30 + k × 10 s），或按 CATALOG_CHANGED / NO_TRACK 停止，或按 `B` 键排队的坏文件跳过（B5）；无卡（假前台未挂载）时不等，开启当圈按 NOT_READY 停止，GUI step 之前已停止，同产品音频读取任务见曲库代次 0 立刻应答（#194 第 15 条、#219）；播放中位置按虚拟时钟前进，播完自动前进；拔卡时有流则按 CARD_REMOVED 停止；`R` 键注入其余停止原因，AUDIO_FAULT 锁存（K3、B10） |
| `Service/log`：`Service_Log_Post()` | `fakes/log_sim.c`：同步打印 `[log] <等级> <tag>: <text>` |
| 卷状态、容量快照与 Flash 机内盘：`volume_status()`、`volume_event_capacity()`、`background_task_wake()`、`Service_Filesystem_*` | `fakes/settings_flash_sim.c`：统一卷与双槽假机内盘替身（SD 挂载与代次联动 `music_sim`、固定容量 `31914983424 B` 即 `29.7 GB`；Flash 遵守路径契约与 2 槽句柄上限，支持 `--flash-unavailable` 同时触发 `Session only` 与 `Internal Flash: Unavailable`，支持 `--settings-saved`） |
| `Platform/temp`：`Platform_Temp_Init()` / `Platform_Temp_Read()` | `fakes/platform_temp_sim.c`：确定性递增结温替身（首次 `41.8 C`，后续每次采样 `+0.5 C` 并打印 `[temp]` 日志，供核对 2 s 周期刷新与锁屏/离屏停采） |

## 已知差异

- LCD 写入是同步的，不覆盖 SPI DMA 时序、`wait_cb` 阻塞与 D-Cache 行为。
- 单线程运行，不覆盖 GUI Task 与其他 Task 的并发。
- 不覆盖 GUI 睡眠（GUI-28）：`Service_GUI_Process()` 现在返回板上 GUI Task 该睡的毫秒数，`sim_main.c` 忽略它，每圈仍固定推进 5 ms（交互模式 `SDL_Delay` 5 ms）。确定性虚拟时钟在一次 `Process()` 内不动，所以脚本场景里本圈耗时恒为 0，返回值只反映定时器与输入槽；场景帧哈希不受它影响，睡眠带来的节拍、CPU 空闲比例与松手到出声时延进板级验收。
- Canvas 模糊在 PC 上几乎不耗时，耗时与帧率不代表板上表现。
- 字体解码在 PC（64 位指针）上需要 636,944 B，板上（32 位）约 636,240 B（估算），两者都放进同样大小的解码区；字形渲染与板上同为 LVGL 软件渲染，但不覆盖 SDRAM/Cache 行为与板上解码耗时，启动耗时与真屏观感进板级验收。
- 假前台没有前台任务、后台扫描作业与 SD 消抖（注册表里音乐的 `background_step` 由 `fakes/music_background_sim.c` 代替，恒说“没有活”，#220）：已挂载即就绪，窗口与名字默认晚一圈答出（名字与窗口分别可用 `--name-delay`、`--window-delay` 加长），拔卡/挂载/重扫在按键当圈完成，不覆盖真实扫描耗时与消抖期间的状态。
- **不覆盖“新需求覆盖旧需求”**（#218）：真实的前台流程每步只读一行，新需求随时覆盖旧需求，已读的行靠行缓存不重读；假后端为了让应答落在和今天相同的圈上，手上有需求时不看新需求，所以模拟器场景拍不到“覆盖”。“覆盖”“凑齐才发布”“代次变化发空窗”“发布后重新发窗”“`SERVICE_BUSY` 重试”由 `Tests/music_foreground`（主机）覆盖，真实前台时延与 GUI 刷新节拍的组合由第 5 次上板（R5.1）负责。`ui_cell` 在这里是真实代码，锁用 shim 的互斥量（`shim/Middlewares/Third_Party/FreeRTOS/Source/include/semphr.h`，单线程，永远取到），所以也测不到“GUI 拿不到锁”。
- 假播放后端是按命令响应的简化状态机：不解码、不读块，没有 T_data/T_out 计时；坏文件只由 `B` 键产生，以开启 OK 代替输出 Start 清零连跳计数；READ_ERROR、NO_DATA、AUDIO_ERROR、AUDIO_FAULT、ALL_BAD 等原因可由 `R` 键直接注入（停止态也可再停），不代表真实后端会在停止态产生这些事实；开启应答固定约 100 ms，只有无卡时当圈应答 NOT_READY（#219）；产品里 STALE（CATALOG_CHANGED）、NO_TRACK 同样在读文件之前应答，假后端仍等约 100 ms（#219 试过把这两种也改成当圈应答：42 个场景里只有 `music_title/empty_opening` 一帧变化，即空库开播时拍到的开启中画面；没有采用）；不模拟“扫描中”（卡在而曲库代次 0，产品同样立刻 NOT_READY，提示文字与路径相同，由 `Tests/playback_task` 覆盖）、开流与读块的卷宽限、`Read timeout`（T_data 5 s）和在途读取被拔卡打断（#200 第 14、15 条）。状态行提示与闪烁按虚拟时钟计时，真机 tick 下的时长与可读性进板级验收。命令在发出后的下一圈（5 ms）回显（SEEK 可用 `--seek-echo-delay` 拉长），不代表真机优先级下的回显延迟，回显时序进板级验收。跳转的落点等于目标（不模拟 MP3 映射偏差与越尾钳位到 `AudioBytes − W_min`），也不模拟重开流与出声时延；这些由 `Tests/playback_task`、`Tests/playback_service` 与板级验收覆盖。脚本没有“触摸丢失”动作，进度条 `PRESS_LOST` 取消拖动只由 `Tests/gui_task` 的归约测试覆盖。
