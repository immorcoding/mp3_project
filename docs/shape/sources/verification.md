# 验证入口与结果

规则见 [Harness](../harness.md)，路径选择以 [verification.psd1](../../../scripts/rules/verification.psd1) 为准；本页只提供命令和结果释义。

| 入口（仓库根执行） | 覆盖范围 |
| --- | --- |
| `./scripts/install-git-hooks.ps1` | 安装 pre-commit/commit-msg/pre-push |
| `./scripts/check-docs.ps1` | shape结构、分支 inbox 行格式及自维护Markdown本地链接/锚点（领域文件里 inbox `link` 行已登记的断链放行）；支持 `-Snapshot Index`，不检查外网或代替内容审阅 |
| `./scripts/check-ps1-encoding.ps1` | 含非 ASCII 字节的 `.ps1` 须带 UTF-8 BOM（Windows PowerShell 5.1 否则按 ANSI 解析，中文注释与弯引号会让解析在别处报错）；FAST 运行，跳过 `build/`、`.claude/` |
| `./scripts/capture-verification.ps1 -Mode FULL`（或 `GUI`） | 运行既有入口，每次独立保存metadata.json、stdout.log、stderr.log；默认build/evidence，可用-OutputDirectory指定归档位置 |
| `./scripts/check-doxygen.ps1` | 自维护 C/H 中新增或修改的函数定义须有紧邻中文 Doxygen（STY-2 机械项）；支持 `-Snapshot Index`、`-BaseRef/-HeadRef`，`-Report` 只打印全仓库存量计数、不失败；盲区见脚本头注释 |
| `./scripts/check-test-paths.ps1` | 核对 `verification.psd1` 中每个主机模块的 `PathPatterns` 覆盖其测试工程实际编译的全部仓库头文件与源文件（需 cmake、ninja、主机 GCC）；盲区见脚本头注释 |
| `./scripts/check_fast.ps1` | 含文档机械检查、Doxygen 与主机测试路径覆盖的工作树 FAST；pre-commit 使用 `-Snapshot Index` 检查暂存快照 |
| `./scripts/verify_changed.ps1` | FAST 和命中路径的 host 测试；pre-push 在待推送 SHA 的临时 worktree 执行 |
| `./scripts/verify.ps1` | FULL：FAST、Debug/Release 固件、全部 host 模块和 GUI 模拟器场景；兼容参数 `-Module` 不缩小范围 |
| `./Tools/gui_simulator/run-scenarios.ps1` | GUI 场景/帧哈希；FULL 与命中 GUI 路径的 CHANGED 都会运行，单独运行用于看图和 `-Update` 重写基线（GUI-4），使用方法见 [模拟器](../../../Tools/gui_simulator/README.md) |
| `./scripts/sync-agent-config.ps1 -Check` | `.agents` 与生成包装一致性；去掉 `-Check` 生成包装 |

| 顶层 `HARNESS_STATUS` | 解释 |
| --- | --- |
| `PASS` | FAST/CHANGED 通过，未命中需板测路径 |
| `PASS_HOST_ONLY` | FULL 软件证据通过，未执行上板 |
| `NEEDS_HARDWARE_VALIDATION` | 软件检查通过，本次路径仍需板级证据 |
| `FAIL` | 检查、构建或测试失败，阻止提交/推送 |

**长路径工作树。** `verify.ps1`（FULL；`capture-verification.ps1 -Mode FULL` 经它运行）先看仓库根长度：超过 56 个字符时自动 `subst` 到 E–Z 中的空闲盘符，在盘符路径下运行 FULL，结束（含失败）卸载；证据目录与 `metadata.json` 仍按真实路径写，`stderr.log` 记一行“路径过长……已 subst X: -> 真实路径”。盘符由根路径哈希决定，同一工作树每次相同（CMake 缓存记着源目录的绝对路径，换盘符会使它失效）；被占用则顺延，E–Z 全占用时报错。路径正常时行为不变。进程被强杀可能残留映射：`subst` 查看，`subst X: /D` 卸载。机制在 [short_root.ps1](../../../scripts/short_root.ps1)，自测 `short_root.Tests.ps1`（FAST）。不再需要手动 `subst`。

**样本卡 Python 测试。** `Tools/board_test_card/test_*.py` 登记为主机模块 `board_test_card`（`verification.psd1`，`Kind = 'Python'`，由 `test-host.ps1` 用 `python -m unittest` 运行，需要 `python`）：FULL 全跑；改 `Tools/board_test_card/` 或 Xing 精度夹具时 CHANGED 选中，带 `-SkipSlow` 跳过整文件确定性的慢用例（`MP3_SKIP_SLOW_TESTS=1`）。依赖 `lameenc` 的用例缺包时 skip，输出写明，不算失败。详见 [样本卡 README](../../../Tools/board_test_card/README.md#测试)。

**资源打包 Python 测试。** FULL 运行 `package_maker` 主机模块（`Tools/package_maker/tests`）。CHANGED 按打包器、字体、图片及 CP936 表的变化选中。单独运行用 `./scripts/test-host.ps1 -Module package_maker`。GUI 字体模块还用 Python 3.10+ 运行独立样包的打包、资源校验和 LVGL 解码。

**低优先级。** `verify_changed.ps1`（含 pre-push）与 `verify_full.ps1` 入口先调 `Set-HarnessLowPriority` 把自身降到 BelowNormal；Windows 子进程继承父进程优先级类，其后的 cmake/ninja/gcc/ctest/模拟器同为低优先级，推送时从零编译不再吃满 CPU、卡住编辑器界面（尽力而为，失败不影响验证；自测在 `harness_helpers.Tests.ps1`）。

Hook 成功时只打印汇总与 `HARNESS_STATUS`，失败时输出完整细节（`Invoke-HarnessQuietStep` 缓冲子进程输出）。以 `2>&1` 合并 stderr 调用与重定向到文件等价，由 `capture-verification.MergedStderr.Tests.ps1`（FAST）覆盖，无需 `cmd /c` 变通；构建入口经 `Invoke-ExternalCommand` 调用原生命令，只以退出码判定成败，同一行为由 `build_helpers.Tests.ps1`（FAST）覆盖。

Hook 实现分别见 [guard](../../../scripts/hooks/guard.ps1)、[check-edited](../../../scripts/hooks/check-edited.ps1)、[session-brief](../../../scripts/hooks/session-brief.ps1)。生成/分层/writer 边界直接查对应检查器，外部下载器证据范围见 [loader](../../../Tools/external_loader/README.md)。

证据提交时选用同一SHA且工作树状态可解释的运行记录，将metadata与完整日志归档到PR附件、证据评论或制品位置；build/evidence是本机收集目录，不能替代交付归档。shape规则的职责、来源与语义由未参与编写者按根 AGENTS「完成前」审阅，规范来源见 [CODING_STANDARDS](../../../CODING_STANDARDS.md)，自动检查只覆盖结构和本地引用。
