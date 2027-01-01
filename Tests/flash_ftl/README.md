# FTL 主机回归

测试仅操作进程内 Fake NOR，不访问板卡；通过公开 FTL/RawOps 接口验证行为，真实 FatFs 集成在 BSP 契约处替换硬件与 RTOS 环境。运行方法见 [主机回归操作手册](../README.md)。

## 真实容量的隔离镜像

运行 `./scripts/test-host.ps1 -Module flash_ftl`（FULL 也会执行）。`flash_ftl_fatfs_remount` 除小盘回归外还在 32 MiB Fake NOR 上切换旧、新布局，调用真实 FTL、USER DiskIO 和 FatFs。默认只操作内存。显式加 `--export-empty` 导出已验证的空盘，或加 `--export-books-test` 导出预置 BOOKTEST.TXT 的首次验收卷。两者均分两份写入当前目录，已有同名文件则失败。使用限制与切换顺序见[烧录说明](../../Tools/external_loader/README.md#布局切换与回滚)。

- 旧 24 MiB 卷写一个扇区，在新基址尝试启动后仍能按原布局读回。空盘、旧数据残片、双头损坏、正文写一半或全写完但未写头、只有 PREPARING 时均不能挂载，扫描的擦写次数不增加。
- 新盘格式化后实测 32,242 个逻辑扇区，FAT16 空间 16,474,112 B；按数据、双头的顺序恢复镜像后创建文件，丢弃 RAM 映射再打开，内容不变。用最大资源包长度的文件覆盖并关闭后 `f_getfree` 为 8,093,696 B。自检区、两槽和顶格资源区的哨兵逐字节不变。SD 位置使用独立 LUN，BSP 入口若收到该 LUN 就断言失败。
- [卷任务测试](../volume/README.md)另验证失败不发事件、不格式化。[资源测试](../resource_pack/README.md)验证旧窗口拒绝新包。这里没有执行外部写入、HAL 或旧固件，不证明真实断电时序。

[Books 集中验收](../../Tools/board_test_card/books-acceptance.md)使用 `--verify-books-test <本地 FTL 回读文件>`，按当前 FTL 映射和 FAT 目录读取标记，核对全部 20 B，并检查没有产生任何编程和擦除操作。非零退出即停止。此路径不执行常规回归或格式化。`books_probe` 在临时目录测试两种导出、已有文件、长度错误、双头损坏、内容破坏和空盘拒绝。导出时另在内存副本写入无关文件再重挂载，验证物理数据变化后标记仍可读。

## 范围

- FTL 基本读写、部分/跨组更新、首尾和溢出边界、忙时拒绝、未映射 0xFF、持久化后重建 RAM。
- 持续覆盖写入会触发前台 GC；每次最多回收一块，达到高水位后停止；旧块 GC 在写擦阶段撕裂不会误报卷损坏。
- 页编程、格式化和 GC 写擦阶段撕裂；无有效提交的数据不可见，最新已提交版本损坏会报错，虚假擦除成功由全块校验发现。
- 全 FF 数据页跳过编程；异常后 Quiesce 仍忙时，不允许新请求或复用缓冲。
- 工程实际 FatFs、USER Driver 与 Driver Link：在 `1:/` 创建、写入、同步并在清 RAM 重扫后重挂载读回比较。
- CMake 从工程实际 `ffconf.h` 复制配置，仅去除不参与 FatFs 算法的 MCU/BSP `#include`。
- MinGW PE 与 ARM ELF 对 weak 符号的处理不同：默认实现行为测试使用去掉 weak 属性的构建目录副本；ARM 强弱覆盖由实际链接确认。
- FatFs 集成（`flash_ftl_fatfs_remount`）不运行 Service、FreeRTOS 或真实 HAL。
- 默认 BSP 后端缺失时安全失败；测试显式保留 assert，不受 Release 的 `NDEBUG` 影响。
- 完成等待（`filesystem_completion_wait`，`test_filesystem_completion.c`）：真实的 Filesystem Service、SD/Flash 私有执行器、FatFs 与 USER DiskIO 胶水，加共用 FreeRTOS 桩（二值信号量、阻塞钩子、tick），只有 Platform SD/Flash 用测试内替身（Flash 替身带 RAM 盘）。阻塞钩子在“等待将要发生”时替中断调用已订阅的回调，所以能覆盖：
  - 成功：SD 读/写（含多分块）、Flash 读/写/同步/诊断操作在中断给出信号后完成；回调只用 `FromISR` 版本，并把“唤醒了更高优先级任务”交给 `portYIELD_FROM_ISR`。
  - 超时：SD 等满预算后向 Platform 提交 ERROR；Flash 预算到期先 Abort，再继续 Process 直到静止，最后报超时。
  - 错误：错误/中止/方向不符的事件，Process 报错，Start 被拒绝。
  - 迟到的旧信号：超时之后才到的完成中断，不会让下一次传输或下一次 Flash 等待白白过去。
  - 创建时机：信号量先于向 Platform 订阅创建；初始化之前传输函数失败；重复初始化不重建信号量、不丢信号。
  - 不依赖调用任务：别的任务格式化、挂载并读写 Flash 卷，磁盘状态与初始化它的任务读到同一个答案（旧实现里这里是 `STA_NOINIT`）。
  - 显式中止（#209）：超时先向 Platform 提交中止而不是 ERROR；中止期间落进来的完成中断留下的信号在中止返回后被清掉；停住后紧接着再读成功；`stuck` 之后卷保持被拒（不等待、不再中止）；`no_media`；Platform 不受理时退回提交 ERROR；错误事件、方向不符、启动被拒不触发中止；WARN 行 `FSABORT <结果> us=<微秒> <R|W> blk=<块> n=<块数>` 的内容与等级，周期计数器不可用时按 tick 算耗时。
  - 保真边界：主机单线程，桩不切换任务也不真阻塞；通过不证明真实 ISR 时序、优先级、DMA 与 Cache 行为，也不证明迟到 DMA 完成事件在板上不会覆盖 bounce buffer——主机里的“中断落进中止期间”只是脚本化的一次回调；中止的 HAL 寄存器序列（Adapter）和 `Platform_SD_AbortTransfer`（Platform）没有主机测试，靠固件构建、读 HAL 源码和第 2 次上板（R2.2）。
- 迟到 DMA 钩子（`filesystem_sd_late_dma_hook`，同一份 `test_filesystem_completion.c` 与 Service 源码，另带 `-DFILESYSTEM_HOOK_SD_LATE_DMA=1` 编成 `filesystem_sd_hook_tests`，只跑钩子用例）：启动日志只投一行 `HOOK`；每 16 次读请求探测一次，受害读只等 1 ms 并被中止，紧接着的读与探测前的读内容一致才记 `verify=ok`；用脚本让紧接着的读缓冲被“迟到的旧 DMA”改写时记 `MISMATCH`（替换掉比较后这条用例会失败）；中止停不住记 `read_failed`；第一次读就失败记 `skipped`；受害读在 1 ms 内完成记 `victim=done`；块号低于 64 与所有写请求不探测。默认构建的 `filesystem_completion_wait` 断言钩子关闭时没有 `HOOK` 行。钩子本身是开发期工具，通过只证明探测逻辑，不证明迟到 DMA 在板上不会发生。
- SD 读路径的整条链（`sd_removal_chain`，`test_sd_removal_chain.c`）：真实的 `FATFS/Target/sd_diskio.c`（原样传 `SD_TIMEOUT`）、`filesystem_sd_bsp.c`、`filesystem_sd_transfer.c`、Filesystem Service 与 FatFs、`platform_sd.c`、`Components/sd/sd.c`、卷任务的 `volume_sd.c`（含 `volume_reconcile.c`、`volume_event.c`）与 Service 的启动、刷新、闸入口；只有硬件一侧用替身（内存 FAT12 镜像的假 Port、两个 IRQ Adapter 的注册函数、[`Tests/stubs/stm32_hal/`](../stubs/stm32_hal/stm32h7xx_hal.h) 的 HAL 头与 CubeMX 句柄、Flash 传输层）；卡检测边沿与 30 ms 静默由测试直接调 `volume_sd_step()` 代替。覆盖：产品路径的等待是 500 ms 而不是 FatFs 传下来的 0xFFFFFFFF，超时后走到显式中止，紧接着再读成功；读时拔卡（中止得 `no_media`）与读时拔卡加错误事件（`FailTransfer`），两种情况读都返回 `NO_MEDIA`（不是 `ERROR`），Device 都先于 Process 变成 NOT_PRESENT，卷任务的对账仍恰好卸载一次（卷消失发布一次、卷序号加 1，文件 Token 失效，文件槽释放），无卡时文件接口立刻返回 `NOT_READY`，再插卡恰好挂载一次（序号再加 1）、文件可读；中止停不住（stuck）时卷保持 ERROR、没有边沿时卷任务不动，轻触卡槽后对账看到设备没就绪而卸载旧卷，拔插卡后重新初始化并挂载；静默拔出后卡在刷新之前插回，对账走 `remount`（序号跳 2，旧文件 Token 失效）；假抖动只开闸，卷状态字不变、已打开的文件仍可读。把 Process 的拔出判断改回按入口状态，这几条用例会失败。配置时核对 HAL 头里的 `SDMMC_DATATIMEOUT` 仍是 0xFFFFFFFF（替身头写了同一个值）。保真边界：不证明真实 ISR 与 DMA、HAL 寄存器序列（Adapter 被假 Port 替掉）、Cache、栈余量；后台任务和音频读取任务的代码没有参与（卷事件的订阅者行为靠 `Tests/music_catalog`、`Tests/background_task` 和板级验收）。
- SD Card Component 的显式中止（`sd_component_abort`，`test_sd_abort.c`）：真实的 `Components/sd/sd.c`，假 Port。覆盖：BUSY 中止成功回 READY 并可立即再读、Port 只收到一次中止且上界有限；不在 BUSY 拒绝且 Port 不被调用；卡已拔出进 NOT_PRESENT 且 Port 不被重复反初始化；上界内没停住保持 ERROR、新传输被拒、`Refresh` 不重试、显式 `Init` 或拔插卡恢复且 Port 不被重复反初始化；Port 没有安装中止操作时进 ERROR 而不是留在 BUSY。
- 入口加锁（`filesystem_lock_behavior`，`test_filesystem_lock.c`）：真实的 Filesystem Service 与 FatFs，共用 FreeRTOS 桩的互斥锁，加周期计数器与 Service Log 的替身（[`Tests/stubs/lock_env/`](../stubs/lock_env/lock_env_stub.h)），RAM 盘与传输层替身替代硬件。覆盖：
  - 每次公开调用（文件、目录、卷生命周期、Flash 诊断）对所属卷的锁拿放各一次，另一卷的锁不碰；多步函数（`FormatAndMountFlash`、`RecoverAndMountFlash`）也只拿一次；参数、路径、槽号越界的句柄在拿锁之前就被拒，不拿锁。
  - 一卷的锁被“别的任务”占着，另一卷的调用不等；入口等锁直到钩子放行；内核拿取失败（超时）时继续等。
  - 窄表锁：只有三个打开入口等表锁，等表锁时只持自己的卷锁，表锁被占时读写、关闭、删除、改名、建目录、挂载卸载、回收都不等它。
  - 槽按卷固定分配：SD 4 个文件、2 个目录，Flash 2 个文件、1 个目录，九个对象同时打开时 FatFs 锁表不满，用尽返回 `SERVICE_BUSY` 且不影响另一卷。
  - 单次读写上限 32 KiB：正好 32 KiB 可以，多一个字节返回 `SERVICE_INVALID_PARAM`，文件内容、位置都不变，也不拿锁。
  - 调用者拒绝名单：每个公开入口（共 30 个）被登记的任务进来都在等锁之前停机；没登记的任务不受影响；`GbkToUnicode` 不受限制；名单超出容量、登记空句柄停机。
  - 断言停机各在独立进程里跑（环境变量 `FILESYSTEM_LOCK_SCENARIO`）：持卷锁时（回收的下层回调里）重入同一卷、进入另一卷，持卷锁加表锁（`f_open` 读盘时）进入另一卷。
  - 持锁统计（Debug）：每把锁的最长持有、最长等待和对应操作，节拍到了才投一批 3 行，数字与格式，投递时三把锁都已放掉，长持有（超过周期计数器回绕）与计数器未启动时改用 tick。
  - Release 配置（`filesystem_lock_release_tests`，同一份测试，Service 带 `-DNDEBUG` 单独编成 OBJECT 库）：所有锁的行为不变，拒绝名单与锁序断言仍在，节拍到了也不投统计日志。
- SD 闸与卷生命周期入口（`filesystem_card_behavior`，`test_filesystem_card.c`；#210）：真实的 Filesystem Service 与 FatFs，共用 FreeRTOS 桩（含事件组和阻塞钩子），RAM 盘、卡检测脚和 Platform SD 用测试内替身。覆盖：
  - 闸：关闸时 SD 的 18 个文件与目录入口里的路径类和句柄类各自在拿锁之前等闸（等待发生时 SD 卷锁一次都没拿，开闸后拿放各一次）；闸开着不阻塞；Flash 入口连闸都不看；卷任务自己的 `InitSD/MountSD/UnmountSD/StartSD/RefreshSD` 关闸时照常；已持锁的调用（读盘中途关闸）不被打断，下一次调用才等；暂停和恢复是标志不是计数。
  - 卷没挂：路径类入口立刻 `NOT_READY`、句柄类立刻 `INVALID_HANDLE`，SD 卷锁被占着、闸关着也不等（等待次数不变）；卸载使旧句柄失效且挂回后仍无效；拿锁等待期间卷被卸载，拿到锁后放锁并返回（拿放平衡）；等闸期间卷被卸载，开闸后不去拿锁；卸载释放本卷全部槽（SD 4 文件 2 目录占满，卸载挂回再占满），另一卷不受影响。
  - `NO_MEDIA`：磁盘错误且卡检测脚显示卡不在返回 `NO_MEDIA`（脚在 SD 卷锁内读，替身断言），卡在仍是 `ERROR`；成功和其他失败（已存在、路径非法）不读脚；Flash 失败不读脚。
  - 启动与刷新入口：在 SD 卷锁内调 Platform，回调与上下文原样交给 Platform，容量、`Present/Ready/Reinitialized`、诊断逐项回报；无卡成功；初始化或刷新失败返回 `ERROR` 且仍回报现状；空指针在拿锁之前被拒；被拒名单里的任务调用在等锁之前停机；失败分类函数的真值表。
  - 持锁等闸断言：持 SD 卷锁时（读盘钩子里）关闸再进另一个 SD 入口，在开始等闸**之前**断言停机。
  - 保真边界：主机单线程，桩不切换任务也不真阻塞，“闸关着时有人在等”靠阻塞钩子替卷任务开闸或卸载来脚本化；**只证明分支走对了**，不证明真实多任务交错（开闸时多个等待者按优先级怎样醒）、事件组在真实内核里的阻塞和放行、优先级继承、等闸的真实时长；Platform 是替身，不证明 `Platform_SD_Process` 在真实硬件上的行为，也不证明数据脚比检测脚先断时的分类（已知漏洞）。FatFs 的扇区窗口缓存目录扇区，所以 `NO_MEDIA` 用例用文件数据读制造磁盘错误；`OpenFileByLocator` 的闸与卷没挂用例在 `Tests/filesystem_locator`。
- 共用 FreeRTOS 桩 [`Tests/stubs/freertos/`](../stubs/freertos/README.md) 的自测（`freertos_stub_behavior`）：互斥锁、二值信号量、事件组（置位、清位、读位、等待与阻塞钩子）和任务通知的行为，中断里 Give 的单独计数与“唤醒了更高优先级任务”的脚本化、`portYIELD_FROM_ISR` 的让出计数、`vTaskDelay`，以及“拿不到锁”“关闸时等待”的脚本化；文件基准用它的假 tick。

入口加锁测试的保真边界：主机是单线程的，桩不切换任务也不真的阻塞，“别的任务占着锁”靠脚本化模拟（直接拿走互斥锁、让拿取失败、在将要等待时由钩子放锁）。PASS 证明每个分支走对、锁拿放平衡、顺序与断言符合规则；不证明真实的并发交错、优先级继承、两卷同时进行的 DMA/QSPI、窄表锁在真实交错下的正确性（它还取决于 `ff.c` 的 `dec_lock` 先写 `ctr` 后写 `fs`，由 Release 反汇编核对，不在主机测试范围）、持锁与等锁的真实时长，这些留给板级验收。

测试结果不证明任意欠压、电气损坏或 CRC 碰撞可恢复，也不提供 FatFs 文件事务原子性。

上板测试清单与结果见 [Flash FTL 设计](../../docs/shape/storage.durability.md)。
