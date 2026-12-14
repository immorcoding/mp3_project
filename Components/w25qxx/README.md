# W25Qxx Component

本 Module 是 W25Q 系列串行 NOR Flash 的可复用芯片协议与状态机。当前已实现阻塞式 JEDEC ID 识别、实例注入式兼容性校验、SFDP 签名探测、SR1/SR2 的同步读取与 WIP/WEL/QE 位解析、启动期 QE 的安全置位与回读核验，以及 W25Q256 固定 4-byte Quad I/O 的同步/非阻塞原始读取、非阻塞 Quad 页编程和 4 KiB Sector Erase。页编程与擦除命令送达后，Component 通过自身拥有的状态匹配 Bus Ops 等待 `(SR1 & WIP) == 0`；具体硬件自动轮询由 Adapter 实现。它还能把当前已识别器件的固定数组读取协议作为纯描述返回给 Platform；Adapter 据此配置 H7 内存映射。DMA、自动轮询和映射窗口的实际生命周期均不属于 Component；已实现的 Flash FTL 只经跨 Component Bridge 使用本 Module 的公开 Interface。

## 公开 Interface

- `W25Qxx_ResetAndWaitIdle()`（#226）：开机软复位并等待空闲，在 `W25Qxx_Init()` 之前调用。先以 `0x05` 轮询 SR1 直到 WIP 清零（上限 `W25QXX_IDLE_WAIT_TIMEOUT_MS`，不在擦写中途发复位，Winbond 手册提示那样可能破坏数据；这一段超时不算失败，芯片状态未知时复位正是补救，只在报告里标 `PreResetTimedOut`），再发 `0x66`、`0x99`，经总线 `DelayMs` 等 `W25QXX_RESET_RECOVERY_DELAY_MS`（tRST 约 30 µs，取 1 ms），然后再轮询 WIP 清零；复位后在上限内仍忙则返回错误（`W25QXX_ERROR_IDLE_WAIT_TIMEOUT`），复位命令送不出去返回 `W25QXX_ERROR_RESET`。可选的 `W25Qxx_ResetReportTypeDef` 带回是否观察到 WIP、忙轮询次数和等待毫秒数，供 Platform 留作板测证据。上限 2000 ms 取自 W25Q256JV 手册 AC 特性 tBE2（64 KB 块擦除最大值；本固件只用 4 KiB 擦除，tSE 最大 400 ms），常量在 `w25qxx_config.h`。成功时不改变 Device 状态（仍是 RESET），由随后的 `W25Qxx_Init()` 接管；失败进入 ERROR。阻塞，只在调度器启动前调用。
- `W25Qxx_Init()`：读取并缓存三字节 JEDEC ID，并比较实例注入的制造商、容量期望值；
- `W25Qxx_GetJedecID()`：读取初始化成功后缓存的 JEDEC ID，不重新访问总线；
- `W25Qxx_ProbeSFDP()`：以 `0x5A` 读取地址 0 的 SFDP 签名，验证带地址的间接读取路径；
- `W25Qxx_ReadStatusRegisters()`：以 `0x05`、`0x35` 读取 SR1、SR2，返回原始值及 WIP/WEL/QE 解析结果；
- `W25Qxx_EnsureQuadEnabled()`：启动期先读 QE；已开启时不改写，未开启时依次执行 `0x06`、WEL 回读、`0x31` 写 SR2、WIP 有界轮询和 QE 回读核验；
- `W25Qxx_GetArrayReadProtocol()`：在当前已识别并 READY 的 W25Q256 上返回固定 `0xEC`、32-bit 地址、`1-4-4`、四线 `0xFF` 模式字节和 4 dummy clock 的只读事务描述；不发送命令、不改变 Device 状态，也不打开任何映射窗口；
- `W25Qxx_Read()`：仅对当前 W25Q256 以 `0xEC` 执行固定 4-byte、`1-4-4` Quad I/O 原始读取。起始地址必须 4-byte 对齐；该限制来自 W25Q256 的 `0xEC` 命令，而非 QSPI 外设限制；
- `W25Qxx_StartRead()`：以同一 `0xEC` 协议启动非阻塞原始读取；Adapter 在 IRQ 后仅更新完成状态，调用者必须在普通上下文调用 `W25Qxx_Process()` 完成 Cache 收尾和 Device 状态转换；
- `W25Qxx_ProgramPageStart()`：仅对当前 W25Q256 以 `0x34` 启动固定 4-byte、`1-1-4` Quad 页编程；仅接受未跨页的 `1..256` 字节请求，成功时只表示命令数据已送入 Flash；
- `W25Qxx_SectorEraseStart()`：仅对当前 W25Q256 以 `0x21` 启动固定 4-byte、`1-1` 的 4 KiB 扇区擦除；地址必须按 4 KiB 对齐，成功时只表示擦除命令已送入 Flash；
- `W25Qxx_Process()`：对异步数组读取查询 Adapter 状态；对已启动页编程/扇区擦除只查询由 Status Match IRQ 更新的自动轮询结果。它返回 `BUSY`、完成的 `OK`，或数组读 100 ms / 页编程 5 ms / 扇区擦除 500 ms 的有界超时；写擦超时会中止控制器轮询但不试图中止 NOR 内部操作；不循环等待 DMA、`tPP` 或 `tSE`；**每次调用先读一次墙钟（`GetTickMs`）、再读一次 Adapter 锁存的完成状态，只有“墙钟已过时限且随后读到的状态仍是 BUSY”才判超时**（#220）。顺序不能颠倒：先读状态、再读墙钟时，任务在两次读取之间被更高优先级任务抢占几毫秒，芯片这时恰好完成、中断已锁存 OK，回来按墙钟却判超时，一次成功的页编程（时限 5 ms，`tPP` 上限 4 ms）被中止、Device 进入 ERROR（第 6 次上板后台任务降到优先级 1 之后出现：`raw=timeout hw=19/3`）。先读墙钟时，状态是在墙钟之后读的，仍是 BUSY 就是真超时；被抢占最坏只是晚一次发现。新的 Bus 实现和新的调用路径都按这个顺序；
- 由本 Component 拥有的 `W25Qxx_BusOps`：提供无地址读/写/控制（控制含 `0x06` 写使能与 `0x66`/`0x99` 软复位）、带地址的同步和非阻塞读取、带地址的无数据控制、可配置地址/交替字节/dummy/线数的带地址写、状态匹配轮询启动/查询/中止，以及毫秒时间源与毫秒延时（`DelayMs`，只供开机软复位后的恢复间隔，未提供时仅 `W25Qxx_ResetAndWaitIdle()` 拒绝）；Component 决定命令语义，Adapter 只映射事务。

公开头文件集中提供 W25Q 常用容量的 `W25QXX_CAPACITY_ID_*MBIT` 常量，供 JEDEC 识别和 Platform 选择使用。当前固定四字节数组 API 只支持容量码 `19` 的 W25Q256；若 Platform 以后选择较小容量，初始化可正常识别，但必须先增加与该器件相符的三字节读写命令描述，不能复用 `0xEC/0x34`。`MemoryType` 不作为兼容性条件，因此同容量的 `EF 40 19` 与 `EF 70 19` 都可表示当前 W25Q256。

## 编译期依赖

- ISO C 与本 Module 的私有配置；
- 注入的 `W25Qxx_BusOps` 与配套 Context。

本 Component 不包含 STM32 HAL、CubeMX QSPI Handle、FTL、FatFs、USB MSC、FreeRTOS 或 Platform 头文件。

## 运行时请求路径

W25Qxx Device 经自身拥有的 Bus Ops 发起 JEDEC ID、SR1/SR2、SFDP 和数组读写/擦除事务。`SR1.WIP` 即 Write In Progress，只在页编程、擦除或状态寄存器写入等 NOR 内部改写期间有效；普通 `0xEC` 数组读取不会改变该位。读取期间 Device 的 `BUSY`、QSPI 接收忙和 MDMA 传输中是不同层次的状态，不能被解释为 WIP。启动期 QE 为 0 时，Component 在确认 WIP=0 后发送 `0x06`、回读 WEL、以 `0x31` 写入保留原值的 `SR2 | QE`，并在 20 ms 内轮询 WIP 再核验 QE；`Adapters/stm32_hal/w25qxx_qspi` 实现这组 Ops。`0xEC` 读取在 32-bit 四线地址之后以四线发送模式字节 `0xFF`，再发送 4 个 dummy clock；`0x34` 页编程以 32-bit 单线地址和四线数据输入传输，`0x21` 以 32-bit 单线地址发起 4 KiB 扇区擦除。`W25Qxx_GetArrayReadProtocol()` 复用同一固定协议常量，只返回描述以避免 Adapter 重复硬编码 W25Q 指令。非阻塞 `0xEC` 不访问状态寄存器：Adapter 的完成 IRQ 先把读取状态从 `BUSY` 改为成功或失败，调用者再于普通上下文调用 `W25Qxx_Process()`；成功路径在 Adapter 内失效 D-Cache 后才让 CPU 消费缓冲。页编程和擦除提交后，Component 要求 Adapter 自动轮询 `0x05` 的 WIP 位；Status Match IRQ 只更新 Adapter 私有结果，`Process()` 在普通上下文查询结果并置 Device 为 READY，绝不反复发出 `0x05`。H7 内存映射属于已接入的 Adapter/Platform 生命周期能力：它不能与自动轮询并存，且只能由 Platform 在确认 WIP=0 时开放。目标字节擦除判定、任意长度拆页、掉电一致性与逻辑地址映射由已实现但仍待真实掉电验收的 Flash FTL 负责；它只能经 `Adapters/bridge/flash_ftl_w25qxx` 调用本 Component 的公开 Interface。

## 生命周期与约束

- W25Qxx Handle、其 `ExpectedJedecID` 和 QSPI Adapter Context 均由 `Platform/flash` 长期持有并完成装配；
- 本 Module 只表达芯片协议与归一化设备状态，不拥有本 PCB 的 QSPI 实例、引脚、时钟参数或启动策略；
- `0xEC` 的同步/非阻塞协议、`0x34` 与 `0x21` 均在主机 Fake Bus 中验证了命令和状态机；破坏性擦写仍须只在 Platform Flash 的 ADR-0009 保留首尾自检扇区板上验证，不能把该能力误用于普通数组；
- 不直接实现逻辑扇区、磨损均衡、FatFs 卷、USB MSC 或媒体业务。
