# 板级验收清单模板

每次上板复制本模板为一条 issue 评论（标题 `## 板级验收 <n>/<m>：<主题>（#<票>）`），填完贴出；规则见 WF-3。样本由 [make_card.py](../../Tools/board_test_card/README.md) 生成。

## 烧录与日志

- 产物：固件 `./scripts/build-firmware.ps1`（要开测试钩子加 `-Hook 名字[=值],…`，见 [清单 3](board-test/arch-0.10.0.md) 各次上板的“构建”；未点名的钩子脚本一律显式写默认值），得 `build/firmware-<变体>/mp3_project.hex`，路径在输出末行 `HEX:`（没开钩子是 `firmware-debug`，开了钩子是 `firmware-debug-touch_fault2` 这样，各变体并排、互不覆盖；`-DryRun` 只看会传给 cmake 的参数）；资源包 `python Tools/package_maker/main.py`，得 `build/external-resources/resource_pack.bin`（包长与 PackageVersion 见同目录 `resource_pack_manifest.json`）；样本卡 `python Tools/board_test_card/make_card.py <输出目录> --copy-to <盘符>:\Music --set <子集>`。在集成分支末端的独立 worktree 里构建。
- 固件：DFU 只写内部 Flash，不动 NOR。
- 资源包：STM32CubeProgrammer 用 ST-LINK 连接，**External loaders** 勾选 `W25Q256_STM32H743ZG`（已安装，无需辅助固件）；地址 `0x90401000`，勾 **Verify programming**，不用 **Full chip erase**、不用 **Run after programming**；写后读 `0x90401028`（8 B）核对 PackageVersion。参数与排查见 [External Loader](../../Tools/external_loader/README.md)。
- 串口日志：板子 USB CDC 口（本机常为 COM3），`./Tools/board_test_card/capture-serial.ps1 -Port COM3 -OutFile <日志路径>` 逐行加时间戳写文件，复位或重新枚举后自动重连；日志放会话临时目录，不进仓库。日志文件允许边写边读（如 `tail -F`）。
- 在主 checkout 的路径下启动 `capture-serial.ps1`，不要从临时 worktree 启动：运行中的采集会锁住启动它的 worktree，`git worktree remove` 会被挡住（2026-12-15 遇到）。
- 日志汇总：`python -I Tools/board_test_card/summarize_serial.py <日志> [--since HH:MM] [--until HH:MM]` 按开机分段给出 FW、boot reset、挂载、扫描、触摸、E/W 计数，用法见 [README](../../Tools/board_test_card/README.md#串口日志汇总)；采集时已去掉颜色码。

## 怎么填

1. 烧录后按启动日志 `BOOT: FW <提交号>[-dirty] <构建类型> hooks=<清单>` 填页首“固件提交”与“构建”（日志为 `FW unknown` 说明版本串生成有问题，在票里报）；`hooks=` 列出编入的测试钩子及其值（如 `hooks=touch_fault:2,flash_pressure:1+floor=300+mib=16`，全关为 `hooks=none`，发布构建恒为 `none`），烧录后核对它与本次要测的钩子一致——同一提交、不同钩子的固件只有这一项不同；清单太长时 `hooks=…` 另起紧随其后的一行 `BOOT: hooks=<清单>`；中途重烧，在每个受影响行的“固件提交”列写新的提交号。
2. 先做 A 组（出声）再做其余；每行结果只能是下表四个词之一，细节写备注。
3. “证据来源”列写实际用的来源：串口日志 / DWT / 示波器 / 逻辑分析仪 / 听感 / 屏幕 / map。标 `无固件出口：仅听感/外部仪器` 的行，没有仪器就写 未测，不得凭印象写 通过。
4. 超出阈值的项只记录，不自行调参；在票里问。
5. 汇总后，把 部分 / 未测 的项列入“未测项清单”。

| 结果 | 含义 | 计入通过？ |
|---|---|---|
| 通过 | 方法做完，满足阈值，有证据来源 | 是 |
| 部分 | 只做了一部分（缺样本、缺量化、口述未逐项确认） | 否，保留 `hw:pending` |
| 未测 | 没做，或没有证据来源 | 否，保留 `hw:pending` |
| 记录 | 仅记录数值，无阈值 | 不适用 |

完成标准：所有行都有结果词；票只在无 部分 / 未测 行时移除 `hw:pending`。

## 页首（必填）

- 固件提交：`＿＿`　构建：☐ Debug ☐ Release　日期：＿＿　测试人：＿＿
- 板卡 / DAC：＿＿　SD 卡（型号、容量）：＿＿（按手上的卡验收，时序数字只代表这张卡）
- 必备样本集（由 `make_card.py` 生成，按其打印的顺序复制；缺项在对应行写 部分 / 未测）：
  - ☐ 32 kHz、☐ 44.1 kHz、☐ 48 kHz，MPEG-1 L3 立体声 320 kbps，各 ≥ 3 分钟
  - ☐ 约 1 MB ID3v2 标签文件　☐ 短于 1 s 文件　☐ MPEG-2 22.05 kHz 单声道（应被跳过）
  - ☐ `bad-zero.mp3`（200000 B 全零）　☐ `bad-empty.mp3`（0 B）
  - ☐ 曲目显示名文件名样本（`--set names`，9 个，复制进 `Music/`，建议格式化后单独复制；用于 0.7.0 T7、T8）
  - ☐ 跳转样本（`--set seek`，四首刻度音；用于清单 2 S 组）　☐ 大目录（`--set bigdir`，12000 首含末尾子目录；用于清单 1 O 组、清单 3 R6.6）　☐ 长跑样本（`--set soak`，三首 320 kbps；用于清单 1 C 组）
  - 配置：A 全集；B 首个文件是 `bad-zero.mp3`（`--set first-bad`）；C 整库不可播（`--set all-unsupported`）；D 空库
  - 另需至少 5 首真实歌曲和 1 张可拔插的卡用于交互项
  - 一张卡放综合（`all`、`seek`、真实歌曲）、异常（整库不可播）、大目录三个文件夹，只复制一次，另有长跑样本单独放 `Soak` 文件夹（库里只有三首才是三首循环），上板前把要用的改名成 `Music`，没有 `Music` 就是空库；卡上留约 1 GiB。这个做法没在板上试过，第一次上板时确认
- 实际样本库（文件数、码率、采样率）：＿＿

## 清单索引

清单按版本或区域分文件，每次上板按所测的票取用；“清单 1/2/3”的编号沿用，行号如 A4、S2、R6.1 在各自文件里。更新的 spec 把本次要测的行直接写在 spec issue 里，用本页的页首与结果词。

- [清单 1：播放后端](board-test/playback-backend.md)：测播放链路（出声、时序、长跑、故障注入、拔插卡、打开耗时 O 组）时用。
- [清单 2：音乐页播放交互](board-test/music-page.md)：测音乐页命令、进度与唱盘、状态行、提示时长、跳转（S 组）时用。
- [清单 3：0.10.0 架构](board-test/arch-0.10.0.md)：测 0.10.0 架构迁移各次上板（R 行、回归范围）时用。
- [清单 4：0.12.0 Settings](board-test/settings-0.12.0.md)：测 0.12.0 Settings 一次集中板级验收（冷启动追平、双槽断电保留、实屏触控与自动锁屏、2 s 结温采样、边播边改零欠载与 Release 对照）时用。

## 汇总

- 超出阈值的项：
- 需要新建的票 / 需要调整的参数：
- 结论：☐ 通过　☐ 有条件通过　☐ 不通过（仅 通过 行有效；部分 / 未测 保留 `hw:pending`）

### 未测项清单

- 每个 部分 / 未测 行一条，写缺什么（样本、仪器、时长）。
