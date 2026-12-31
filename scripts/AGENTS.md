# Harness 脚本工作约定

继承根入口。修改前读 [harness](../docs/shape/harness.md)、[验证正文](../docs/shape/sources/verification.md)、目标脚本及对应 `*.Tests.ps1`；命令和状态查验证表，快照实现与路径映射查目标脚本及 `rules/verification.psd1`。

- 嵌套入口抑制自己的 `HARNESS_STATUS=`，只由顶层入口输出一次。
- 保持 Windows PowerShell 5.1 兼容；规则读取与 Hook 只依赖 FULL 本就需要的工具（cmake、ninja、主机 GCC），不引入其他依赖。
- 已接受（用户，2026-11-01）：FULL 需要 `python`；pre-push CHANGED 在变化命中 `rules/verification.psd1` 登记的 Python 主机模块（`board_test_card`、`package_maker`）时需要；缺 `lameenc` 时依赖它的用例跳过，不算失败。
- 行为变化同步脚本自测；路径路由变化同步 `harness_helpers.Tests.ps1`。
- 除正向用例外，覆盖相关的索引/工作树不一致、推送提交/脏工作树不一致与失败状态场景。
- 验证后按根入口审阅；硬件分类变化按嵌入式清单核对验证边界。
