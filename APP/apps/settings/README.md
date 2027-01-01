# 设置应用（Settings）

设置是注册表 `APP/apps/app_table.c` 中的第二个应用，负责维护跨重启保留的**系统设置**（外观、系统音量、自动锁屏档位与三路自定义物理按键绑定）并驱动主界面左侧的 A 版分组卡片页面。架构决定见 [ADR-0027](../../../docs/adr/0027-system-settings-persistence-and-snapshot-seam.md) 与 [应用接入约定](../README.md)。

## 公开只读快照白名单（ARC-23）

- `settings_snapshot.h` 是本应用唯一允许被其他应用 `#include` 的头文件（已在 `scripts/check-layer-includes.ps1` 登记精确白名单，本目录其余头文件仍被跨应用包含检查拦截）。
- 导出强类型枚举 `Settings_AppearanceTypeDef`、`Settings_AutoLockTypeDef`、`Settings_KeyActionTypeDef`、值结构体 `Settings_SnapshotTypeDef` 与线程安全只读查询函数 `Settings_SnapshotRead(Settings_SnapshotTypeDef *snapshot)`。
- 本头不暴露内部锁句柄、文件令牌或界面交接单元，只做纯值拷贝。

## 目录与文件

- `settings_snapshot.h`：跨模块只读快照公开契约与取值边界常量。
- `settings_keys.h` / `settings_keys.c`：自定义物理按键公开触发入口 `Settings_KeyPress(Settings_KeyIdTypeDef key)` 及放 `.app_axi_ram`（NOLOAD）的无锁单生产者/单消费者静态队列（容量 8）；PC 模拟器映射键盘 `1 / 2 / 3`，未来硬件按键任务可直接调用而不跨线程碰 LVGL。
- `settings_config.h`：私有固定配置（链接段名、音量分段参数、防刷屏日志与落盘停稳窗口、自动锁屏三档时长、按键队列深度、双槽路径与 32 B 记录常量、以及前台 2 s 结温采样/重试周期）。
- `settings_about.h` / `settings_about.c`：About 卡片跨任务 `ui_cell` 格子（需求格 `settings_cell_about_request` 由 GUI 写、叫醒前台；结果格 `settings_cell_about_result` 由前台写、GUI 无阻塞读，均放 `.app_axi_ram` 并在 `settings_boot_init()` 清零初始化）与 5 行纯 ASCII 整数格式化（固件版本与启动日志 `generated/fw_version.h` 同源，主机与模拟器通过覆盖宏固定文本；SD 容量与结温纯整数四舍五入，不引入浮点 `printf` 或 `%llu`）。其中 `SD Card` 就绪态采用 ASCII `"Ready / <容量>"` 而非 Unicode 中点 `U+00B7`（`·`）：因内建 `lv_font_montserrat_10` 未收录 `U+00B7`，统一使用 ASCII `/` 可在常态与 `--font-unavailable` 无字库回退下均保证零缺字方块（与板测清单 S11 一致）。
- `settings_store.h` / `settings_store.c`：快照存储（放 `.app_axi_ram`，NOLOAD，`settings_boot_init()` 清零写默认并创建静态互斥量）及音量夹紧、分段换算、自动锁屏时长换算、7 种按键动作循环步进与外观到 `SERVICE_GUI_THEME_*` 的显式枚举映射（`SETTINGS_APPEARANCE_SOLID = 0` → `SERVICE_GUI_THEME_SOLID = 1U`，`SETTINGS_APPEARANCE_DEFAULT = 1` → `SERVICE_GUI_THEME_DEFAULT = 0U`，严禁直接强转），并用 `_Static_assert` 在编译期锁定按键数、自动锁屏档数、按键动作数与音量分段数同 `Service/gui` 对应配置宏一致。
- `settings_persistence.h` / `settings_persistence.c`：机内盘根目录双槽文件（`SETTINGA.DAT` / `SETTINGB.DAT`，相对路径禁带盘符与前导斜杠）的 32 B 小端记录编解码（魔数 `MSET`、版本 `1`、64 位单调递增代数、设置字段与 IEEE 802.3 CRC32）、两格严格单写者 `ui_cell`（`settings_cell_save_request` 由 GUI 写并调用 `background_task_wake()`，`settings_cell_persist_status` 由后台写），以及遵守 ARC-22/ARC-27 的单步读写状态机（每步至多一次文件调用、同时至多 1 个句柄、`SERVICE_BUSY` 延后 10 ms 重试、优先 `READ_WRITE` + `SeekFile(0)` 原位覆写加 `SyncFile`；`SAVE_OPEN_CREATE` 遇 `SERVICE_BUSY` 按 `SETTINGS_CREATE_BUSY_MAX_RETRIES` 最多重试 3 次后有界回退一次 `READ_WRITE` 自愈或收敛至 `Session only`，杜绝已有槽文件误入 `CREATE_NEW` 产生 `FR_EXIST` 死循环）。
- `settings_app.h` / `settings_app.c`：注册表 `boot_init` 入口 `settings_boot_init()`（初始化快照存储、无锁按键队列、About/持久化 `ui_cell` 格子与前后台 NOLOAD 状态）。
- `gui/gui_settings.h` / `gui/gui_settings.c`：GUI 分区（注册表 `gui_init` / `gui_step` 及供模拟器键盘 `T` 键复用的 `gui_settings_toggle_appearance()`）；维护 6 项逐项早改掩码、处理后台异步追平与整个启动视觉序列（`0..5200 ms`，含 `BootReveal -> Lock`）期 `SERVICE_BUSY` 自动重试、同步 `Session only` 页头胶囊、推进 `Main` 态无操作自动锁屏倒计时（任意有效触摸或自定义按键清零，到期冲刷待存修改并平滑淡出回 `Lock` 屏且不中断音乐；若切屏动画在途致 `Service_GUI_LockScreen()` 返回 `SERVICE_BUSY`，挂起 `lock_apply_pending` 在动画结束后自动平滑回锁）、消费无锁按键队列并在 `Boot/Main/Lock` 三态下分发 7 种按键动作（`Lock` 态再按锁屏键不误解锁、播放控制经 `playback_contract.h` 下发不带序号的盲操命令、`Volume +/-` 复用停稳保存与日志）、离开 Settings 页或进入锁屏时立即唤醒后台落盘，并无阻塞上报 Settings 前台可见性、读取 About 结果格与 `Service_GUI_IsTouchAvailable()` / `Service_GUI_IsTrackFontCjkReady()` 刷新 About 卡片；运行时状态放 `.apps_sdram`（NOLOAD，`gui_settings_init()` 完整清零）。不阻塞、不碰文件接口、不使用 LVGL。
- `settings_foreground.h` / `settings_foreground.c`：注册表 `foreground_step` 入口（状态放 `.apps_sdram` 并在 `boot_init` 清零）；无锁读取 SD/Flash 卷状态与 SD 容量快照，仅当 Settings 在主界面前台可见且未锁屏时按 2 s 周期调用 `Platform_Temp_Read()` 低频采结温（遇 `PLATFORM_BUSY` 20 ms 短重试），切走页面或锁屏后立即停止采样并返回 `FOREGROUND_WAIT_FOREVER`，全程不碰文件接口（ARC-26）。
- `settings_background.h` / `settings_background.c`：注册表 `background_step` 入口，驱动 `settings_persistence_background_step()`。

## 异步追平、双槽持久化与降级策略（ADR-0027）

- **冷启动零等待与早改保护**：开机即以编译期默认运行；Flash 卷就绪后后台分步探测双槽，选代数更高的完好槽经 `settings_cell_persist_status` 回填 GUI 中本轮会话用户尚未手动修改的项；若盘就绪前用户已提前改过某项，保留用户新值并合并写回机内盘。若目标外观就绪时 GUI 仍处于 `Boot` 期（`Service_GUI_ThemeApply()` 返回 `SERVICE_BUSY`），保持待应用标记并在后续 `gui_step` 自动重试直至成功。
- **停稳合并与离页冲刷**：内存快照与界面当圈生效；连续修改在 `SETTINGS_SAVE_SETTLE_MS`（500 ms）停稳窗口合并后交替原位覆写代数较旧或无效的一槽；用户横滑离开 Settings 页或切回锁屏且仍有未存修改时经 `Service_GUI_IsSettingsVisible()` 检测下降沿并立即唤醒后台落盘。
- **故障回退与 `Session only`**：首次空盘静默保持默认并在首次修改时建档；一槽损坏自动回退另一完好槽；两槽魔数、版本、枚举/音量范围、保留字节或 CRC32 均非法时回退默认、输出一条 `SETTINGS` `WARN` 并在下次修改时覆盖修复；机内盘未挂载或读写失败时页头显示 `Session only` 胶囊、当前会话内存可调，不报错停机也不触发隐式格式化。

## 防刷屏诊断日志（`SETTINGS`）

- 静态 tag 为 `"SETTINGS"`（`DIAG-1`）。
- 开机恢复结论：命中槽位与代数（`Loaded slot A/B gen=...`）、首次空盘默认（`No saved settings; using defaults`）、双损回退（`WARN`）或读失败降级（`WARN`）。
- 外观切换：仅在实际用户切换成功时输出单条 `INFO`（`Appearance -> Default` / `Appearance -> Solid`）；重复点按当前外观不调用 `Service_GUI_ThemeApply()`，也不输出日志。
- 系统音量、自动锁屏与按键绑定变更：当圈立即更新 `Settings_SnapshotRead()` 与视图；连续调节在 `SETTINGS_LOG_SETTLE_MS`（500 ms）停稳窗口内分别合并为单条 `INFO`（`Volume -> <N>%`、`Auto-Lock -> <档位>`、`Key <N> bind -> <动作>`），净变化为 0 时不输出日志。
- 自动锁屏与自定义按键触发：到期自动锁屏成功后输出 `Auto-lock -> Lock (<档位>)`；`Main` / `Lock` 态下按下自定义按键输出 `Key <N> -> <动作> (locked=0|1)`（播放队列满时记 `WARN` 带 `dropped`），`Boot` 期按键直接忽略不记日志。
- 双槽写盘：每次同步落盘完成输出一条 `INFO`（`Saved slot A/B gen=...`）；写盘失败输出一条 `WARN` 并进入 `Session only` 降级直到 Flash 卷序号变化，不刷屏。

## 静态内存段与固件占用增量（对照 `main` `88b8dd5e`）

不新增 RTOS 任务、不改动链接脚本 `STM32H743xG_flash.ld`，全部状态按 `ARC-28` 与 `HWD-2` 放既有静态段并在 `settings_boot_init()` / `gui_settings_init()` 整块清零初始化。对照基准 `main`（`88b8dd5e`，无钩子构建）的 ELF/MAP 精确占用如下：

| 节区 / 区域 | `main` Debug | `settings-251` Debug | Debug 增量 | `main` Release | `settings-251` Release | Release 增量 |
|---|---:|---:|---:|---:|---:|---:|
| `.text` | 315,648 B | 335,884 B | +20,236 B | 222,692 B | 241,108 B | +18,416 B |
| `.rodata` | 18,344 B | 20,100 B | +1,756 B | 16,480 B | 18,024 B | +1,544 B |
| `.data` | 788 B | 788 B | +0 B | 700 B | 700 B | +0 B |
| **内部 Flash 合计（`.text`+`.rodata`+`.data`）** | **334,780 B** | **356,772 B** | **+21,992 B** | **239,872 B** | **259,832 B** | **+19,960 B** |
| `FLASH` Bank 1（512 KiB，含 `.isr_vector`/`.gui_assets`） | 481,692 B（91.88%） | 503,684 B（96.07%） | +21,992 B | 386,784 B（73.77%） | 406,744 B（77.58%） | +19,960 B |
| `FLASH2`（512 KiB，`.lvgl_flash2`） | 317,084 B（60.48%） | 317,084 B（60.48%） | +0 B | 216,760 B（41.34%） | 216,760 B（41.34%） | +0 B |
| DTCM `.bss`（总 `DTCMRAM` 128 KiB） | 107,156 B（83.53%） | 107,612 B（83.88%） | +456 B | 106,792 B（83.18%） | 107,216 B（83.51%） | +424 B |
| **`.app_axi_ram`（AXI NOLOAD）** | **37,760 B（`0x9380`）** | **37,856 B（`0x93e0`）** | **+96 B** | **37,760 B（`0x9380`）** | **37,856 B（`0x93e0`）** | **+96 B** |
| **`.apps_sdram`（SDRAM NOLOAD）** | **73,856 B（`0x12080`）** | **74,208 B（`0x121e0`）** | **+352 B** | **73,856 B（`0x12080`）** | **74,208 B（`0x121e0`）** | **+352 B** |

- `.app_axi_ram`（+96 B）：`settings_about.c` 两格存储（28 B / Release 25 B）、`settings_keys.c` 环形队列（16 B）、`settings_persistence.c` 两格存储（48 B）、`settings_store.c` 只读快照本体（6 B）加段对齐共 96 B。
- `.apps_sdram`（+352 B）：`gui_settings.c` 运行态（136 B）、`settings_foreground.c` 运行态（48 B）、`settings_persistence.c` 后台状态机（160 B）加段对齐共 352 B。
- DTCM `.bss`（+456 B Debug / +424 B Release）：静态互斥量控制块、`ui_cell` 句柄元数据与 Settings 视图句柄字段。

## 前台单步耗时预算（`settings_foreground_step()`）

- **绝不碰文件接口（`ARC-26`）**：`settings_foreground.c` 不包含也不调用任何 `Service_Filesystem_*`，只做无锁 `volume_status()`、`volume_event_capacity()` 与 `ui_cell` 内存拷贝。
- **离屏或锁屏态**：不触发 ADC 采样，单步纯内存操作 `< 50 µs` 并立即返回 `FOREGROUND_WAIT_FOREVER`。
- **Settings 前台可见态**：每 `2000 ms`（`SETTINGS_TEMP_SAMPLE_PERIOD_MS`）调用一次 `Platform_Temp_Read()` 读取 ADC3 双 Rank（Temperature Sensor + VREFINT）。
  - 正常硬件转换耗时：`Core/Src/main.c` 配置 `PLL2P = 10 MHz`（`HSE 25 MHz / 5 × 104 / 52`），`Core/Src/adc.c` 为两 Rank 各 `810.5` 周期采样 + SAR 转换，约 `1638` 个 ADC 周期，典型耗时约 **0.2～0.4 ms**。
  - 与 `Monitor Task` 并发冲突：无锁原子忙标志立即返回 `PLATFORM_BUSY`（`< 1 µs`），前台 20 ms 短重试。
  - 外设故障超时硬上界：`2 × TEMP_STM32HAL_POLL_TIMEOUT_MS`（`2 × 10 ms = 20 ms`），仍远小于 `FOREGROUND_STEP_WARN_US`（`50 ms`）。

## Service Log 45 块消息池余量核算（`DIAG-3`）

- 全部 `SETTINGS` 日志均使用静态 tag `"SETTINGS"`，最长一条（含双槽单损恢复提示）不超过 60 字节，远小于 Service Log 单条 128 B 上限；所有高频交互均经 500 ms 停稳窗口合并，不在每帧路径发日志。
- **同一时刻最坏并发条数**：
  - 后台任务（`settings_persistence.c`）：开机探测结论与保存完成/失败分别跨多步 QSPI 文件 I/O 完成，单时刻至多 **1 行**（写盘失败置 `write_failed` 后止损不再刷屏）。
  - GUI 任务（`gui_settings.c`）：单次用户动作（外观切换或按键按下）至多 **1 行**；500 ms 停稳日志（音量/自动锁屏/按键绑定）与按键动作同拍到期至多再加 **1 行**；`Auto-lock -> Lock` 需至少 60 s 完全无操作触发，与用户点击/按键互斥。
  - 合计：典型最坏同拍 **2 行**，极端理论同拍（后台落盘完成 + 按键触发 + 停稳日志同刻到期）至多 **3 行**（已由 `test_settings_e2e.c` 验证）。
- **45 块消息池余量（`LOG_SERVICE_QUEUE_LENGTH = 45`）**：
  - 既有保守口径最坏并发：`MONITOR_TASK_CONCURRENT_MAX (11) + MONITOR_BATCH_FIXED_LINES (5) + MONITOR_POOL_OTHER_WORST_LINES (18) = 34` 行，余 `11` 块（比 `MONITOR_POOL_SPARE_MIN = 8` 多留 `3` 块）。
  - 叠加 Settings 极端同拍 `3` 行后为 `34 + 3 = 37 <= 45`，仍保留 **`8` 块余量（满足 `MONITOR_POOL_SPARE_MIN = 8`）**，且 Settings 不新增 RTOS 任务（`MONITOR_TASK_CONCURRENT_MAX` 保持 `11`）。
  - 因此本分支**无需修改** `APP/tasks/monitor/monitor_task_config.h` 与 `Service/log/log_service_config.h`，与并行 `integration/books-233` 分支保持零冲突；待两条集成分支共同并入 `main` 时，在 `main` 上一并复核总池深（`books-233` 已将池深扩至 `56` 以容纳 Books 11 行 + 压力 3 行，双线合流后若叠加 Settings 3 行应同步评估调至 `59`）。

## 并行分支（`integration/books-233`）高危共享区零侵入核对

执行 `git diff --name-only main...HEAD` 逐项复核，以下电子书高冲突共享区改动均为 **0**：

- 链接脚本 `STM32H743xG_flash.ld`；
- 生成器配置头 `lv_conf.h`、`FreeRTOSConfig.h`、`ffconf.h`；
- 字库与资源加载 `Service/gui/font/*`、`Service/resource/*`、`Components/resource_pack/*`；
- 主题角色枚举与调色板 `Service/gui/theme/*`；
- 背景模糊模块 `Service/gui/main/background/*` 与主界面顶部状态栏构造；
- 机内 Flash 底层与启动策略 `Platform/flash/*`、`APP/tasks/volume/flash/*`；
- 日志池与 Monitor 配置 `APP/tasks/monitor/monitor_task_config.h`、`Service/log/log_service_config.h`。

## 编译期依赖与验证

- 依赖：`Service/gui/gui_service.h`、`Service/filesystem/filesystem_file.h`、`Service/log/log_service.h`、`APP/ui_cell/ui_cell.h`、`APP/tasks/playback/playback_contract.h`、`APP/tasks/volume/volume_event.h`、`Platform/temp/platform_temp.h`、`generated/fw_version.h`、`APP/tasks/foreground/foreground_task[_config].h`、`APP/tasks/background/background_task[_config].h`、FreeRTOS 静态互斥量与 tick。
- 主机行为测试：`Tests/settings/`（`set_app_tests`、`set_about_tests`、`set_pers_tests`、`set_keys_tests`、`set_e2e_tests`）。
- 界面像素回归：`Tools/gui_simulator/`（`settings_navigation`、`settings_appearance`、`settings_volume`、`settings_font_fallback`、`settings_saved`、`settings_session_only`、`settings_about`、`settings_about_flash_unavailable`、`settings_keys_cycle`、`settings_autolock_blind`、`settings_e2e_journey`、`lock_anim` 与 `pager` 场景）。
- 真机一次集中板级验收清单：[清单 4：0.12.0 Settings](../../../docs/agents/board-test/settings-0.12.0.md)。
