# W25Q256JV STM32H743ZG 外部烧录算法

此目录提供可由 STM32CubeProgrammer 加载的 W25Q256JV 外部 QSPI NOR 烧录算法。它以官方 `STM32H743I-EVAL` 外部 loader 的 ABI、RAM 链接布局和 HAL 使用方式为参考，但按本工程实际硬件重写：STM32H743ZG、25 MHz HSE、PE2/PF6/PF8/PF9/PF10/PG6，以及单颗 32 MiB W25Q256。

## 能力与边界

- `Init()` 将核心配置为 480 MHz、D1HCLK 为 240 MHz；QSPI 使用分频 1，即 120 MHz。
- 启动时复位 NOR、检查 JEDEC `EF xx 19`，并在必要时设置 SR2.QE。
- `Write()` 用 `0x34` 以四线数据编程，自动按 256 B 页拆分并等待 WIP 清零。
- `SectorErase()` 用 `0x21` 擦除覆盖请求闭区间的全部 4 KiB 扇区；`MassErase()` 用 `0xC7` 擦除全片。
- `StorageInfo` 声明地址窗口 `0x90000000–0x91FFFFFF`、容量 32 MiB、页 256 B、扇区 4 KiB。
- 擦写时临时退出内存映射，完成后恢复 `0xEC` 四线读映射，供 CubeProgrammer 的 `CheckSum()` 与 `Verify()` 读取。
- `SystemInit()` 后先按 64 MHz HSI 建立 DWT 毫秒时基，PLL 切换完成后再按 480 MHz 重新建立换算基准，避免 HAL 在等待 HSE/PLL 时因虚假 tick 提前超时。

它是独立的烧录工具，不使用主固件的 FreeRTOS、FTL、Service 或 MDMA 异步路线。它会访问整片物理 Flash；加载到 CubeProgrammer 后应谨慎选择擦写范围，避免覆盖既有分区。

`.stldr` 不是需要永久烧进 STM32 内部 Flash 的固件。CubeProgrammer 在每次外部存储操作前把它临时下载到 MCU 的 AXI SRAM，调用 `Init()` 建立 QSPI 映射，再调用擦除、写入和校验入口。主固件仍单独烧录到 `0x08000000`。

## 构建

在本目录执行：

```powershell
cmake -S . -B build/arm-gcc -G Ninja "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=$PWD/cmake/arm-none-eabi-gcc.cmake"
cmake --build build/arm-gcc
```

地址范围的主机单元测试不参与交叉编译，可单独执行：

```powershell
gcc -std=c11 -Wall -Wextra -Werror -I include tests/loader_geometry_test.c src/loader_geometry.c -o build/loader_geometry_test
.\build\loader_geometry_test.exe
```

输出文件为 `build/arm-gcc/W25Q256_STM32H743ZG.stldr`。这是带 `.info` 段的 ELF loader；代码和可写数据链接至 AXI SRAM `0x24000004`，存储描述表位于 `0x00000000`，符合 STM32CubeProgrammer 外部 loader 约定。

## CubeProgrammer 使用

板测时的勾选项速查（DFU 写固件、ST-LINK 加本 Loader 写资源包）见 [板级验收清单](../../docs/agents/board-test-checklist.md#烧录与日志)；以下是首次安装与参数细节。

1. 完全退出 STM32CubeProgrammer。
2. 把 `build/arm-gcc/W25Q256_STM32H743ZG.stldr` 复制到 CubeProgrammer 安装目录的 `bin/ExternalLoader/`。
3. 重新打开 CubeProgrammer，用 ST-LINK/SWD 连接目标板。
4. 打开 **External loaders**，勾选 `W25Q256_STM32H743ZG`；右侧连接信息应显示该 External loader。
5. 在 **Memory & File editing** 中读取 `0x90000000`、长度 `0x10`。能读出数据或全 `0xFF`，表示 Loader 初始化和内存映射成功。
6. 烧录文件时填写外部映射地址，勾选写后校验，不使用 **Full chip erase**，也不使用 **Run after programming**。

CubeProgrammer 会缓存已经装载的算法。替换 `.stldr` 后必须重启 CubeProgrammer，仅覆盖磁盘文件不足以让当前会话使用新版本。

### 布局切换与回滚

**第一次写新包就会覆盖旧机内盘的双卷头。** [ADR-0025](../../docs/adr/0025-resource-pack-and-ftl-resize.md) 的首次切换只适用于获准清空机内盘的指定开发板，限集中板测一次。其他设备先停在只读核对，保全需要的文件和可恢复的旧布局副本，另行决定迁移或清空。本流程不做数据迁移。旧卷未挂载、没有有效卷头、板子能开机，都不能作为清空许可。

[布局表](../../docs/shape/sources/storage-media.md)使用物理偏移。下表均为加上 `0x90000000` 后的映射地址，范围含端点。

| 顺序 | 文件 | 起点 | 长度 | 最后一个字节 |
| --- | --- | --- | --- | --- |
| 1 | `resource_pack.bin` | `0x90401000` | `0x00400000` 到 `0x007FE000`，以清单为准 | 最高 `0x90BFEFFF` |
| 2 | `ftl-1-data-90C01000.bin` | `0x90C01000` | `0x013FE000` | `0x91FFEFFF` |
| 3 | `ftl-2-headers-90BFF000.bin` | `0x90BFF000` | `0x00002000` | `0x90C00FFF` |

**准备。** 在仓库根运行 `python Tools/package_maker/main.py`。核对 `build/external-resources/resource_pack_manifest.json` 的 `pack_size` 等于文件长度、`deployment.mapped_address` 与 `mapped_end_inclusive` 符合表中起止范围、`ftl_mapped_address` 为 `0x90BFF000`。每个部署包至少 4 MiB，含尾部 FF。独立协议样本、早期小包不能直接烧录。准备同一提交的普通固件，关闭破坏性诊断和压力钩子。

只有首次切换需要第 2、3 行的文件。按[隔离镜像测试](../../Tests/flash_ftl/README.md)运行主机测试，再在**新建的空目录**中执行下列命令导出。此操作只写电脑文件，不访问设备。任一命令失败就停止，不能混用不同批次的片段。

```powershell
# 从仓库根启动，使用 FULL 已构建的主机程序
$tool = (Resolve-Path ./build/host/flash_ftl/flash_ftl_fatfs_tests.exe).Path
$dir = New-Item -ItemType Directory -Path (Join-Path $env:TEMP ([guid]::NewGuid().ToString()))
Push-Location $dir.FullName
try {
    & $tool --export-empty
    if ($LASTEXITCODE -ne 0) { throw "空卷导出失败" }
    Get-ChildItem -File | Select-Object FullName,Length
    Get-ChildItem -File | Get-FileHash -Algorithm SHA256
} finally { Pop-Location }
```

**首次切换。**

1. 拔出 SD 卡，核实板号和授权，先用 ST-LINK 只读保存原始 NOR 快照及其校验值。按原布局核实 `0x907FF000` 旧卷起点和 `0x90BFF000` 新起点。若新位置两块中任一块的页 0 或页 1 已有 `VOL1`、已有新盘文件、布局或历史不明，停止并查明状态。不得将此流程用于修复损坏的新卷。
2. **先写并校验内部新固件**，只用 DFU 写内部 Flash。保留旧包试启动时核对 `BOOT: FW` 为目标提交。新固件能读合法旧包，旧卷在新位置找不到时只报告 `flash boot failed path=mount`，没有自动格式化。此时不应有新卷就绪事件。如旧包损坏无法启动，必须通过内部程序回读校验确认固件版本后才可继续。
3. 保持应用停止，用 ST-LINK 和本 Loader 按表逐行写 BIN 文件，每行都开启 **Verify programming**，只擦对应扇区，关闭 **Full chip erase** 和 **Run after programming**。禁用跳过擦除，完整覆盖 FF 区间。逐行回读全长到文件并比对 SHA256，相同才可进行下一行。写包后再核对 `0x90401000` 的 `RPKC`、`0x9040100C` 的小端 PackSize 和 `0x90401028` 的 8 B PackageVersion。数据文件完整校验后才写双头，不能提前暴露 READY。两个 FTL 文件合计恰好 20 MiB。
4. 对照快照核实 `0x90000000–0x90400FFF` 的首自检区与固件双槽、`0x91FFF000–0x91FFFFFF` 的尾自检区完全未变。复位后核对资源初始化成功和 `flash ready path=mount`，保存一份记录，断电重启后核对内容。以后同布局更新只写有变化的固件或合规资源包，**不重放第 2、3 行**。

**中断与回滚边界。** 旧固件以 `0x003FE000` 为窗口上限，遇到新部署包会在 `ResourcePack_Open` 失败，由 `app_init` 进入错误处理，无法启动卷任务，因而不会从旧基址擦写资源区。该保护依赖包头仍在。写包中断时旧头可能尚有效，重写旧小包也会撤销保护；此时旧固件仍可能误格式化。只允许同布局固件回退，不能换回旧包或启动旧固件、旧槽。需旧版资源内容时用新打包器重新生成受保护包。裸 SWD 或整套旧固件加旧包无法由应用本身拦截，后续 Bootloader 须在跳转前检查布局。

任一步中断都保持应用停止，核对内部固件和已写区间，保留现场。包不完整时只用已核验的新布局固件与受保护包恢复。数据文件未完整校验不得写双头；双头写入中断可能只剩 PREPARING，也可能已有一份有效 READY，不能把启动结果当成全长写入成功。重新回读比对并确认仍处于本次初始化，才补完未完成的步骤；已经投入使用的盘禁止重放初始化镜像。

### 读取失败排查

若内部 Flash `0x08000000` 可以读取，而外部窗口 `0x90000000` 报 `Data read failed`，按以下顺序检查：

1. 确认 External loader 已勾选，右侧连接信息显示 `W25Q256_STM32H743ZG`。
2. 若刚替换 `.stldr`，完全退出并重启 CubeProgrammer。
3. 确认使用 ST-LINK/SWD；普通 ROM DFU 不会执行这个 SWD External Loader。
4. 把日志详细度调到 3，区分连接失败与 Loader `Init()` 返回失败。
5. 检查启动时基是否在 `HAL_RCC_OscConfig()` 前已经建立。错误地让 `HAL_GetTick()` 每调用一次就增加 1，会把 HSE 的毫秒超时压缩成极短的循环次数，导致 Loader 无法进入 QSPI 初始化。

## 第三方来源

`third_party/` 中的 CMSIS 和 STM32H7 HAL 文件复制自 STMicroelectronics `stm32-memory-loaders` 的 `MT25TL01G_STM32H743I-EVAL` 官方例程，保留原始文件头中的 BSD-3-Clause 许可说明。`src/`、`include/`、构建脚本和本文档是本工程的自维护代码，注释遵循母工程中文规范。
