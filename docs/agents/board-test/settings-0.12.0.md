# 清单 4：0.12.0 Settings 系统设置与本机信息（[#251](https://github.com/immorcoding/mp3_project/issues/251) / [#256](https://github.com/immorcoding/mp3_project/issues/256)）

模板、页首、烧录、串口采集与填法见 [板级验收清单模板](../board-test-checklist.md)；其他“清单 N”见该页的清单索引。

本清单覆盖 `0.12.0 Settings` 全部真机验收项，目标是在软件 `FULL` 验证齐备后**一次集中上板**完成验证。遵循 `WF-3` 与 `WF-12`：下表每一项串口日志证据格式均与当前固件 C 源码逐字核对一致，且全部场景均可通过真实手部操作（触控、SD 卡插拔、断电/复位）造出；无固件日志出口的视觉、触控手感与听感项明确标注屏幕或听感证据来源。

## 构建与准备

- **Debug 主测构建**（无测试钩子）：`./scripts/build-firmware.ps1 -Configuration Debug`，烧录后核对启动行 `BOOT: FW <提交号> Debug hooks=none`。用于板块 A、B、C、D 全部行（含 Debug 才输出的 `FSLOCK:` 持锁汇总）。
- **Release 对照构建**（无测试钩子）：`./scripts/build-firmware.ps1 -Configuration Release`，烧录后核对启动行 `BOOT: FW <提交号> Release hooks=none`。用于 S16 对照（听感、欠载、栈余量，并确认 `FSLOCK:` 在 Release 不输出）。
- **资源包与样本卡**：板载 NOR 需已烧录资源包 v3（含 12 px 中文字库，启动日志有 `GUI: Title font ready: glyphs=..., bytes=..., decode=... us.`）；SD 卡使用常规音乐库（至少 5 首 320 kbps 真实 MP3，单曲 ≥ 3 分钟，便于板块 D 连续播放并发压测），并准备支持手部拔插。
- **串口采集**：在主 checkout 目录下启动 `./Tools/board_test_card/capture-serial.ps1 -Port COM3 -OutFile <会话临时目录日志>`，板测结束后可用 `python -I Tools/board_test_card/summarize_serial.py <日志>` 辅助分段核对。

## 范围与硬件边界说明（WF-12）

- **`USER_KEY` 硬件按键属于 0.12.0 Out of Scope**：本版本完整交付 `Key 1..3` 触控绑定界面、双槽持久化、`Settings_KeyPress()` 无锁事件入口与锁屏盲操分发，但不包含 CubeMX `.ioc` 按键引脚导出与板级 GPIO 消抖扫描。因此本清单在真机验证三键绑定配置、日志与断电保留（S2、S3、S5、S8），锁屏实体键盲操触发路径已由主机测试（`set_keys_tests`、`set_e2e_tests`）与 PC 模拟器（`settings_autolock_blind`、`settings_e2e_journey`）全量覆盖，留待后续硬件按键补丁上板复测。
- **Flash 故障降级（`Session only` / 双槽全损）**：健康已格式化的机内盘无法靠常规手部操作制造读/写 I/O 故障或双槽损坏；故障降级与自愈由 `set_pers_tests`、`set_e2e_tests` 及模拟器 `settings_session_only` / `settings_about_flash_unavailable` 覆盖。真机验证健康盘下 `Internal Flash: Ready` 且无 `Session only` 徽标；若板子机内盘尚未格式化，会在串口看到 `FLASH: No formatted FTL/FAT volume; explicit format required.` 且页头显示 `Session only`、About 显示强调色 `Unavailable`，如实记录即可。

## 串口日志格式速查（与源码逐字核对）

串口行前缀固定为 `<时间> <I|W|E> (<tick>) <标签>: `，正文如下：

- `BOOT:` — `FW <提交号>[-dirty] <Debug|Release> hooks=none`
- `VOLUME:` — `flash boot start` / `flash ready path=<mount|format> seq=<前>-><后> ms=<n>` / `sd boot path=...` / `sd settle path=<unmount|mount|...> ... seq=<前>-><后> ...`
- `GUI:` — `Title font ready: glyphs=..., bytes=..., decode=... us.` 或 `Title font fallback: <原因>.`（WARN）
- `SETTINGS:` —
  - 恢复：`No saved settings; using defaults` / `Loaded slot <A|B> gen=<n> (<Default|Solid>, <vol>%)` / `Loaded slot <A|B> gen=<n> (<Default|Solid>, <vol>%, slot <B|A> corrupt)` / `Settings slots corrupt; reset to defaults`（WARN）
  - 变更：`Appearance -> <Default|Solid>` / `Volume -> <N>%` / `Auto-Lock -> <Off|1 min|3 min|5 min>` / `Key <1|2|3> bind -> <Lock Screen|Play / Pause|Next Track|Previous Track|Volume +|Volume -|None>`
  - 自动锁屏：`Auto-lock -> Lock (<1 min|3 min|5 min>)`
  - 落盘：`Saved slot <A|B> gen=<n>` / `Save slot <A|B> failed status=<n> (session only)`（WARN）
- `PLAYBACK:` — `Start idx=<n>` / `Pause` / `Resume` / `Switch idx=<n> lat=<us>` / `Stop reason=<REASON>`
- `FOREGROUND:` — `Foreground step max ... settings=<us>us`（INFO，至多每 10 s 一行）/ `Foreground step slow app=settings us=<us> limit=50000`（WARN，预期不出现）
- `MONITOR:` — 5 s 一批：各任务栈行 `<任务名>: total=<B> B, min free=<B> B, peak=<p>.<d>%`、`MCU temperature: <T>.<ddd> C.`、`GUI max frame: <C> cycles = <U>.<d> us @ <F> MHz`、`Health underrun=<累计>(+<增量>) log_svc=<累计>(+<增量>) log_core=<累计>(+<增量>)`
- `FSLOCK:`（仅 Debug，每 10 s 有文件调用时出）— `<sd|flash|table> n=<n> hold=<us>us:<op> wait=<us>us:<op>`

---

## 板块 A：冷启动 `0 s` 亮屏与机内盘就绪后自动追平

| # | 项与方法 | 固件提交 | 证据来源 | 阈值 / 预期 | 实测 | 结果 |
|---|---|---|---|---|---|---|
| S1 | **冷启动 `0 s` 亮屏不等待机内盘**：首次烧录（或空设置槽）上电复位，观察屏幕亮起时刻并记录串口开机序列 | | 屏幕 + 串口日志（`BOOT:`、`VOLUME:`、`SETTINGS:`） | `0 s` 按 `Solid` 外观亮屏播启动动画，SD 扫描不被 Flash 挂载阻塞；待 `VOLUME: flash ready ... ms=<n>` 后输出 `SETTINGS: No saved settings; using defaults`（若盘上已有旧档则输出 `Loaded slot ...`）；解锁后默认居中进入 `Music` 页，无 `Session only` 胶囊 | | |
| S2 | **写入完整 6 项设置并停稳落盘**：从 `Music` 右滑进 `Settings`，依次切换外观为 `Default`、调音量至 `80%`、选 `Auto-Lock` 为 `1m`、滚至 `Custom Keys` 修改 `Key 1..3` 绑定（如 `Key 3` 切为 `Volume +`），停手等待 ≥ 1 s | | 屏幕 + 串口日志（`SETTINGS:`） | 界面当圈即时刷新（背景切换为系统壁纸、音量显示 `80%` 且亮 8 格、`1m` 高亮）；串口依次出现 `SETTINGS: Appearance -> Default`、`Volume -> 80%`、`Auto-Lock -> 1 min`、`Key 3 bind -> Volume +` 与 `Saved slot <A\|B> gen=<n>`，无 `WARN`/`ERROR` | | |
| S3 | **断电重启后自动追平已存 `Default` 外观与设置**：在 S2 出现 `SETTINGS: Saved slot ...` 后彻底断电 3 s 再重新上电，先不触碰屏幕，观察从 `0 s` 亮屏到进入 `Lock` 及解锁后的外观切换 | | 屏幕 + 串口日志（`VOLUME:`、`SETTINGS:`） | `0 s` 先以默认 `Solid` 外观亮屏播启动动画；启动动画结束且 `VOLUME: flash ready` 之后自动切换为 `Default` 壁纸（无需手点）；串口输出 `SETTINGS: Loaded slot <A\|B> gen=<n> (Default, 80%)`（槽位与代数与 S2 一致）；解锁进入 `Settings` 确认外观 `Default`、音量 `80%`、`Auto-Lock` `1 min` 及 `Key 1..3` 绑定全部恢复一致 | | |
| S4 | **开机早改保护（在 `VOLUME: flash ready` 前提前修改设置）**：复位上电后看到启动画面一结束立即上滑解锁并右滑进 `Settings`，趁串口尚未打印 `VOLUME: flash ready` 前（典型有约 3–8 s 窗口；若本板 Flash 挂载快于解锁则先在 `Lock` 页不解锁难以命中，直接记录 `flash ready ms=` 并写明窗口不足）把音量点按改至 `40%`，随后静等 `VOLUME: flash ready` 与 `SETTINGS: Loaded slot ...` | | 屏幕 + 串口日志（`VOLUME:`、`SETTINGS:`） | 盘上旧值 `80%` 加载后不得把刚改的 `40%` 倒退覆盖，外观仍自动追平为 `Default`，且随后输出 `SETTINGS: Saved slot <另一槽> gen=<n+1>` 将新组合写回机内盘（若本板 `flash ready` 早于解锁无法手部命中，记“部分”并写明 `flash ready ms=`，不凭印象写通过） | | |

---

## 板块 B：保存完成后断电重启的数据保留与双槽交替

| # | 项与方法 | 固件提交 | 证据来源 | 阈值 / 预期 | 实测 | 结果 |
|---|---|---|---|---|---|---|
| S5 | **双槽 A/B 交替写入与断电重启保留**：在 `Settings` 内做 3 轮修改（每轮改完等 ≥ 1 s 见 `Saved slot` 日志），如第 1 轮音量 `55%`、第 2 轮外观 `Solid` + `Auto-Lock` `3m`、第 3 轮外观 `Default` + 音量 `75%` + `Auto-Lock` `Off`，最后一轮见到 `SETTINGS: Saved slot <A\|B> gen=<k>` 后断电 3 s 再上电 | | 屏幕 + 串口日志（`SETTINGS:`） | 3 轮落盘槽位按 `A → B → A`（或 `B → A → B`）交替且 `gen` 严格单调 `+1`；重启后 `SETTINGS: Loaded slot <A\|B> gen=<k> (Default, 75%)` 与断电前最后一轮完全一致，屏幕显示与 6 项设置无任何回退 | | |
| S6 | **离页立即落盘（跳过 500 ms 停稳等待）**：在 `Settings` 点击一次音量 `+`（如 `75% → 80%`）后在 `< 0.5 s` 内立刻向左横滑切回 `Music` 页，观察串口落盘行后断电重启 | | 屏幕 + 串口日志（`SETTINGS:`） | 横滑离开 Settings 后立即输出 `SETTINGS: Saved slot <A\|B> gen=<k+1>`；断电重启后音量保留为 `80%` | | |

---

## 板块 C：`240 × 320` 实屏观感、触控、手势、自动锁屏与前台 `2 s` 结温刷新

| # | 项与方法 | 固件提交 | 证据来源 | 阈值 / 预期 | 实测 | 结果 |
|---|---|---|---|---|---|---|
| S7 | **双外观卡片可读性与排版对齐**：分别在 `Solid`（近黑纯色）与 `Default`（系统壁纸）下从页头缓慢纵滑至页底，逐卡核对页头 `Settings`、`Display & Audio`、`Custom Keys`、`About`、顶部状态栏与底部分页圆点 | | 屏幕（无固件出口：仅视觉目视） | 两套外观下三张 `Wash` 半透明卡片边界清晰、主/次文字对比度良好、状态栏与底部分页圆点（左侧胶囊高亮）零错位，全部英文与图标无截断、无重叠、无缺字方块 | | |
| S8 | **控件点按命中率与连续调节防刷屏**：① 来回点按 `Solid / Default`（含重复点当前项）；② 点按音量 `-` / `+` 与 10 格分段柱（点第 1 格 `10%`、连减至 `0%` 夹紧、点第 10 格 `100%`、再按 `+` 夹紧）；③ 依次点按 `Off / 1m / 3m / 5m`；④ 在 `Key 1..3` 分别点按 `‹`、中间动作名、`›` 走遍全部 7 种动作（重点看最长 `Previous Track`） | | 屏幕 + 串口日志（`SETTINGS:`） | 每次点按即时命中且无误触；重复点当前外观不打日志；1 s 内快速连按音量 5 次只在停手后 500 ms 输出 **1 条** `SETTINGS: Volume -> <N>%` 与 **1 条** `Saved slot`，无刷屏；7 种按键动作均完整显示 | | |
| S9 | **纵横滑手势无竞争**：在 `Music ↔ Settings` 间左右横滑 5 次；在 `Settings` 顶部、中部（分段柱/按钮上方）与底部上下纵向滚动各 5 次，再从滚动到底部状态直接向左横滑回 `Music` | | 屏幕（无固件出口：仅触控手感与目视） | 纵向滚动顺滑不误触发切页；横向滑动干脆切回 `Music` 且分页胶囊过渡正常；不存在卡死在半页或滑不动现象 | | |
| S10 | **`1 min` 自动锁屏、触摸重置、播放不断音与解锁回页**：先在 `Music` 播放一首 ≥ 3 分钟的曲目，右滑进 `Settings` 将 `Auto-Lock` 设为 `1m`；① 计时至约 `0:40` 轻触屏幕空白处一次，继续静置至 `1:05`；② 从最后一次触摸起静置满 `60 s`；③ 自动进入 `Lock` 屏后再静听 10 s，最后上滑解锁 | | 屏幕 + 听感 + 串口日志（`SETTINGS:`、`PLAYBACK:`） | ① 第 `0:40` 触摸成功重置倒计时，`1:05` 仍停留在 `Settings`；② 距最后触摸满 `60 s` 平滑淡出回 `Lock` 屏，串口输出 `SETTINGS: Auto-lock -> Lock (1 min)`，无 `PLAYBACK: Stop` 日志且听感全程零断音；③ 上滑解锁后直接回到 `Settings` 页（而非被重置回 `Music`），音乐仍在播放 | | |
| S11 | **`About` 卡片 5 行真机核对与 SD 热插拔联动**：滚至 `About` 卡片核对 5 行文本，然后手部拔出 SD 卡等待 3 s 再插回等待重新挂载 | | 屏幕 + 串口日志（`BOOT:`、`VOLUME:`、`GUI:`） | `Firmware` 与 `BOOT: FW` 版本/构建类型一致；`SD Card` 初始显示 `Ready / <实际容量>`，拔卡后自动变为 `No Card`（对照 `VOLUME: sd settle path=unmount`），重插后恢复 `Ready / <实际容量>`（对照 `VOLUME: sd settle path=mount`）；`Internal Flash` 显示 `Ready`；`Touch / Font` 显示 `OK / CJK 12px`（若当前资源包无中文字库则与 `GUI: Title font fallback` 对应显示 `OK / Built-in`） | | |
| S12 | **前台 `2 s` 结温刷新、离屏/锁屏停采与单步预算**：停留在 `About` 卡片观察 `MCU Temp` 持续 10 s，并与串口 `MONITOR: MCU temperature:` 核对；随后横滑切回 `Music` 及锁屏，检视串口 `FOREGROUND:` 日志 | | 屏幕 + 串口日志（`MONITOR:`、`FOREGROUND:`） | 在 `Settings` 前台可见期间 `MCU Temp` 约每 `2 s` 刷新一次且数值与 `MONITOR: MCU temperature: <T>.<ddd> C.` 处于同一合理区间（±2 °C 内，不闪烁 `--`）；串口 `FOREGROUND: Foreground step max ... settings=<us>us` 远小于 `50000 us`（记录实测最大值），全程不出现 `FOREGROUND: Foreground step slow app=settings` WARN | | |

---

## 板块 D：SD 音乐连续播放并发压测、持锁汇总、栈余量与 Release 对照

| # | 项与方法 | 固件提交 | 证据来源 | 阈值 / 预期 | 实测 | 结果 |
|---|---|---|---|---|---|---|
| S13 | **播放期间反复切外观与高频改设双槽落盘（并发零欠载）**：在 `Music` 连续播放 320 kbps 曲目，右滑进 `Settings`，连续操作 ≥ 2 分钟：每约 5 s 交替切换 `Solid / Default` 外观，并在其间穿插连按音量与 `Key 1..3` 绑定，至少触发 **10 次** `SETTINGS: Saved slot <A\|B> gen=<n>` 机内盘同步保存 | | 听感 + 串口日志（`SETTINGS:`、`MONITOR:`） | 期间 `SETTINGS: Saved slot` ≥ 10 次且全部成功无 `WARN`；全程所有 `MONITOR: Health` 行中 `underrun` 增量恒为 `+0`、`log_svc` 与 `log_core` 增量恒为 `+0`（消息池零丢行）；实际佩戴耳机听感全程零卡顿、零爆音、零停顿 | | |
| S14 | **并发期间 `FSLOCK` 持锁与等锁汇总（Debug）**：S13 结束后等待 10 s，读最后一批 `FSLOCK:` 三行（`sd`、`flash`、`table`），并全程搜日志中的 `SERVICE_BUSY` | | 串口日志（`FSLOCK:`、`SETTINGS:`、`Audio:`、`MUSIC:`） | 记录 `FSLOCK: sd`、`flash`、`table` 的 `hold=` 与 `wait=` 最大值：SD 读锁等待不因 Settings 写机内盘暴涨（`sd wait <= 1000000 us`，通常远低于 `50 ms`）；`table` 锁持有合理（原位覆写不走新建+改名慢路径）；全程无异常 `SERVICE_BUSY` 告警 | | |
| S15 | **全部任务栈最小余量（Debug）**：完成板块 A–D 全部操作后至少等 10 s，读取最新一批 `MONITOR` 各任务栈行并检索是否有未登记任务告警 | | 串口日志（`MONITOR:`） | `GUI Task`、`Foreground Task`、`Background Task`、`Audio Read Task`、`Playback Task`、`Volume Task`、`Monitor Task`、`Log Task`、`IDLE`、`Tmr Svc` 全部 `min free >= 256 B`（记录 `GUI`/`Foreground`/`Background` 三项实测最小值）；全程无 `Task not registered in monitor` WARN | | |
| S16 | **Release 构建对照**：烧录无钩子 Release 固件（`BOOT: FW <提交号> Release hooks=none`），复核开机自动追平 `Default` 外观、切外观/调音量落盘与 1 分钟边播边改并发，记录 `MONITOR: Health`、`GUI max frame` 与任务栈 | | 屏幕 + 听感 + 串口日志（`BOOT:`、`SETTINGS:`、`MONITOR:`、`FOREGROUND:`） | 开机追平正常、听感零卡顿、`underrun` / `log_svc` / `log_core` 增量均为 `+0`、各任务栈 `min free >= 256 B`；确认 Release 日志中不出现 `FSLOCK:`（Debug 诊断开关关闭生效）；记录 `GUI max frame` 与 `settings=` 最长步耗 | | |

---

## 收尾复位建议

- 板测全部完成后，建议将 `Auto-Lock` 设回 `Off`（避免干扰后续长跑测试），外观按个人偏好留在 `Solid` 或 `Default`，并在置顶 issue「板上状态」更新本次烧录的固件提交号与构建类型（`WF-4`）。
