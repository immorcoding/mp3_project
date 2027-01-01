# Books 0.11.0 集中板测

按 [#249](https://github.com/immorcoding/mp3_project/issues/249) 一次上板，依次定位资源、基础阅读和完整功能问题。所有项目初始为**未测**。本清单不授权操作其他设备，也不代表实机结果。

| 阶段 | 内部固件，以归档 manifest.json 的完整提交为准 | 对应实现 |
| --- | --- | --- |
| A | `92ffeac8d3`，启动版本 `v0.8.3-195-g92ffeac8` | #234–237，布局、字体、扫描 |
| B | `c8a9eaaf5f`，启动版本 `v0.8.3-208-gc8a9eaaf` | 再含 #238–242，书架、基本阅读、换卡 |
| C | 核对交付目录中 C 的 `commit` 和 `version`，使用包含 #248 的归档原件 | 再含 #243–248，章节、导航、续读、偏好、联测 |

三版共用 v6 资源包，5,545,984 B，SHA256 `4cd5582916b588624a5fb343a741fa18dac8862f1643ade61e441637bd71f6ee`。每段先核对归档 SHA256SUMS、构建参数、HEX、ELF、MAP 和本次构建类型。优先 Debug，所有测试钩子关闭。要复测某版，已有新布局和验证过的标记时直接换该版内部固件，保留机内盘和 SD 原件。无新布局时从首次切换开始。不可启动旧布局固件、旧槽或旧包组合。

## 在电脑上准备

选全新的本地暂存目录，不指向盘符根目录或现有卡。在仓库根运行下列命令。前两行主机回归已在同一提交 FULL 中完成时可跳过。

```powershell
./scripts/test-host.ps1 -Module books
./scripts/test-host.ps1 -Module flash_ftl
$root = Join-Path $env:TEMP ([guid]::NewGuid().ToString())
foreach ($n in 0, 1, 30, 31) {
    python Tools/board_test_card/card_books.py (Join-Path $root "set-$n") --count $n
    if ($LASTEXITCODE) { throw '样本生成失败' }
}
$tool = (Resolve-Path ./build/host/flash_ftl/flash_ftl_fatfs_tests.exe).Path
$first = New-Item -ItemType Directory (Join-Path $root 'first')
Push-Location $first.FullName
try {
    & $tool --export-books-test
    if ($LASTEXITCODE) { throw '终止首次初始化' }
    Get-ChildItem -File | Get-FileHash -Algorithm SHA256
} finally { Pop-Location }
```

- 只使用可恢复、已核准的测试卡。每套只复制其 `Books` 目录至空白测试位置，逐文件按同级 `manifest.json` 核对字节数和 SHA256。另备无 Books 目录的卡、第二张同内容卡和替换副本。空目录须实际创建。音乐选[现有测试卡](README.md)的正常长曲，记录卡号、格式、簇大小、曲名及曲目次序。禁止清空或覆盖用户 SD。
- `01`、`02`、`03` 分别为 UTF-8、带 BOM、GBK，四章正文带 S1/S2/S3、章序和行号。两本《归途》在同名1、同名2 下，标记 A 与 B。`04` 无章，`05` 长名，`06` 单页，`07` 三章且“第四回中”属于正文，`08` 的“潮”跨 4 KiB，`09` 在 L1 至 L8，`10` 为 52,428,800 B 的万章书，SHA256 `cf4b2af48103d2a1ba5b45c94640490ce513ad6078d3a6a069c47389505f374b`。31 本时排序截取前 30，超额文件本身可能在架。
- 替换副本只在独立暂存副本上制作。分别在原路径更换长度、等长改开头、等长改末尾，保留原卡。身份只取路径、长度和首尾取样，等长只改中段可能命中旧记录。
- 集中验收只用同一批 **含标记** 的两个片段。归档已有匹配片段可直接使用，核对哈希。通用 `--export-empty` 没有标记，不能混用或追加写入。[主机验证](../../Tests/flash_ftl/README.md)以真实 FTL 和 FatFs 重开镜像，不使用设备。

## 证据与停点

每次上电、DFU 或异常重启单开记录，命名 `阶段-提交前10位-构建-卡号-场景-轮次`，分别保存 .log、.mp4、.bin 与 SHA256。用 [capture-serial.ps1](capture-serial.ps1) 的 `-Port` 和 `-OutFile` 采集已核对设备，保留完整启动输出。每次烧录后按[跟踪约定](../../docs/agents/issue-tracker.md)更新板上状态。核对 `BOOT: FW`、构建、`hooks=none`（含下一行）、资源版本与挂载结果。未知版本、dirty、钩子不符、缺必要证据均停在本段。

每段结束停止应用，用匹配外部加载器**只读**回读 `0x90BFF000` 起 `0x01400000` 字节到新的本地文件，然后在电脑上运行以下命令。

```powershell
& $tool --verify-books-test .\readback.bin
if ($LASTEXITCODE) { throw '卷或标记异常，停止并保留回读文件' }
```

`BOOKTEST.TXT` 内容为 ASCII `Books 0.11.0 A/B/C` 加 CRLF，共 20 B，SHA256 `8223686f46399aefe769d482f3c9f1aa0f43096e1b5941764ecd7a5b327fac2b`。核对文件内容与卷可读性；正常保存或回收后物理镜像可能变化。异常时不得为补标记而重建卷。

## A · 唯一一次布局切换

1. 确认指定板号、稳定供电、DFU、ST-LINK/SWD、外部加载器型号与备份可恢复。拔出 SD。按[布局切换与回滚](../external_loader/README.md#布局切换与回滚)先只读备份 NOR，核对旧卷、两个新卷头候选、保留区及授权范围。仅限已授权的这一台板首次重建机内盘。已有新卷迹象或历史不明立即停，不以挂载失败为格式化理由。
2. 先用 DFU 写并校验 A 的内部 HEX，保留两个 512 KiB Bank 各自地址。用合法旧包核实启动身份、阅读字体缺失回退、Music 可用和旧卷未被自动初始化。旧包损坏不能启动时先回读核对内部固件。禁止擦整片 NOR、双槽、首尾自检区或 SD。
3. 停应用，ST-LINK 只擦对应扇区，关闭整片擦除和烧后运行，启用编程校验。分三步写入，每步完整回读比对后再继续。先共用包 `0x90401000`，核对 RPKC、+0x0C 长度和 +0x28 的 8 B 版本，再 `ftl-1-data-90C01000.bin` 至 `0x90C01000` 长 `0x013FE000`，最后 `ftl-2-headers-90BFF000.bin` 至 `0x90BFF000` 长 `0x2000`。核实保留区不变。写入中断保持停止，按加载器文档核对已写区段，数据未验完不能写卷头。
4. 复位核对 `RESOURCE` v6、四档长度、`flash ready path=mount`。插卡后检查 `BOOKS: Scan` 数量和 overflow，连续四次成功选书观察 `GUI: Reader font` 按 16、18、20、14 px 解码；A 只试解码，不要求出现正文。核对音乐出声、中文曲名、Queue、切歌。冷重启后再查挂载，回读核对预置文件。

## B · 只换内部 HEX

先核对 A 留下的文件与挂载，再依次试无卡、无目录、空架、单本、满架、超额和八层书。核对默认 Music、三列封面、长按全名、纵滑书架、横滑切页。打开三种编码及跨块样本，录首屏、状态栏、中央 40% 开合、两侧点击、横滑单页、首尾不循环、返回和拔插重扫。检查 `BOOKS: Open bytes=… ms=…`，快速换卡不显示旧书。B 不验章节、偏好或续读。结束复核文件。

## C · 只换内部 HEX

1. 同样先核对启动、挂载和文件。播放中切入 Books，观察扫描和打开万章书，目录未完成先读、翻页，再观察 `Index ready count=10000`、ms 与 capacity。首屏不等全书，补齐不跳原文。试第一章、75% 附近、第 10000 章，目录取消、上下章禁用和逆翻往返。无章书应能按进度跳转。另查短章标题居中、标题下接正文、长标题、日夜和四档清晰度。
2. 连翻、换章、换字号和保存后回 Music。录像含手指和屏幕，记录首触到显示、翻页与换字号的响应，单列可见停顿与听感。取操作前后各至少两批 [Monitor](../../APP/tasks/monitor/README.md)，同一启动内比较 Health 累计值，正常并发期间 `underrun` 增量必须为 0。若 `log_svc`、`log_core` 增长，保存原日志、修复采集并复测，缺行不能推定成功。记录 GUI、前后台、音频和 Monitor 栈水位、Heap 最小余量、`lvgl_peak`、GUI 最长帧、字体 bytes、Debug 的 FSLOCK sd/table 及前台最长步。日志时间戳只供定位，耗时用固件字段或录像。拔卡导致音源消失另测，不能计入正常窗口。
3. 用两本《归途》停在不同章，停稳超过 1.5 s 和正常退出各试一次。等 `Save page`、`Save prefs` 的 status=0，记 id、offset、ms、章号和首行；从网格、Continue、冷启动、原样换卡重开，对照各自页首、最近次序和共用偏好。替换副本从头，回原卡仍可恢复。不同档位只比原文起点。
4. 保存中断最后单测，先备份完整可读新卷，确认上一条持久记录。仅在有安全断电条件时对可恢复样本测试，记录断电触发与写入窗口的外部证据。重启核对卷、标记和原文位置，只能恢复上次完整记录或本次已完整提交的记录。无法证明命中写入窗口则记部分或未测。卷损坏立即停，不自动修复或重放初装镜像。

按[板测模板](../../docs/agents/board-test-checklist.md)每项记录阶段、提交、构建与钩子、输入、操作、可见结果、证据路径、通过／部分／未测／记录。保留首次异常版本、现场镜像和原日志。阻塞后续的故障先定位，同版同样本重放后再跨版对照，快照差异仅用于缩小范围。复测重新编号，部分和未测保持 `hw:pending`，关联 #234–248 的软件证据不抵板测。
