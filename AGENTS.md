# AGENTS.md

本仓库是 STM32H743 便携式媒体播放器固件。技术文档、代码注释与用户回复使用中文；本文件是 Claude Code、Codex 与 Antigravity 共用入口，同目录 `CLAUDE.md` 只引用它。

## 开始任务

- GitHub spec/ticket：先读事项及评论，再按 [workflow](docs/shape/workflow.md) 与 [tracker](docs/agents/issue-tracker.md) 处理依赖、进度和证据；提交与 PR 读 [git](docs/shape/git.md)。implement-spec 止于 draft PR，转 ready 与合并须用户明确授权（GIT-3）；实施分支合入集成分支用 `scripts/merge-into-integration.ps1`，冲突时再派 subagent。
- 修改文件：先读路径上最近的子 `AGENTS.md`，按 [ROUTES](docs/shape/ROUTES.md) 找目标模块 README、领域规则与技术正文；其他文档从 [文档地图](docs/shape/README.md) 找。
- 跨层、边界或公开接口变化：读 [architecture](docs/shape/architecture.md) 与相关模块 README，分别判断所有权、include 和运行时路径；完成事件沿相关模块 README 核对，C 代码另读 [code-style](docs/shape/code-style.md)。
- GUI 变化：先读 [gui](docs/shape/gui.md)，更新其中受影响的规则或待决设计，再改手写 view。
- 术语按条查 [GLOSSARY](GLOSSARY.md)；长期边界决定与 ADR 读取顺序见 [domain](docs/agents/domain.md)。修改工具配置时读 [harness](docs/shape/harness.md)。

## 模型分工

Claude Code、Codex 和 Antigravity 各按对应列选择模型与 effort（Antigravity 暂只用 Carbon 与 Neon）。规划默认用 medium，困难规划用 high。

| 阶段 | Claude Code | Effort | Codex | Effort | Antigravity | Effort | 典型工作 |
|---|---|---|---|---|---|---|---|
| 规划 | Opus 5.5 | medium / high | Astra 6.3 | medium / high | Carbon | medium / high | wayfinder、grilling、写 spec、拆 ticket、边界与架构决定 |
| 实施 | Sonnet 5.5 | high | Sol 6.2 | high | Neon | high | 常规票：按 ticket 改代码与文档、跑验证、修审阅发现 |
| 稍难实施 | Opus 5.5 | medium | Astra 6.3 | high | Neon | xhigh | 原因不明、要先复现或摸清状态机与时序的票；派发时由编排会话判定 |
| 视觉实施 | Opus 5.5 | medium | Astra 6.3 | high | Neon | xhigh | 带 `visual` 标签的票整张实施（布局、外观、动效、视觉资源、GUI 基线变更） |
| 调研与探索 | Haiku 5.5 | max | Sol 6.2 | medium | Neon | medium | 查代码与文档、检索上游资料、汇总事实等重复性工作 |

派 subagent 实施票时先读 [implementer-brief](docs/agents/implementer-brief.md)。

派 subagent 时，Claude Code 按表设 `model`（`opus` / `sonnet` / `haiku`）与 `effort`，Codex 按表设 `model`（`gpt-6.3-astra` / `gpt-6.2-sol`）与 `reasoning_effort`，Antigravity 按表设 `Model`（`Gemini Carbon (Medium|High)` / `Gemini Neon (Medium|High|XHigh)`）。主会话所处阶段与当前模型或 effort 不符时，提示用户切换。Claude Code 使用 `/model`、`/effort`，Antigravity 在 Model Selection（或 CLI `/model`）切换。

## Shape 使用方式

动到哪个领域先读哪个领域，并向用户提出其中 Proposed 条目。**exploring** 照做并记录摩擦；**provisional** 打破前先问；**settled** 强制执行。规则影响改动、挡路、被违反或用户纠正时，记带日期的 Signal；长期规则决定用 `shape-your-project`。
领域文件只在 writer branch（本仓库 `main`）修改，其他分支写 inbox（HAR-8）。

## 关键保护

- CubeMX 生成文件和 Vendor 只经源工程导出或上游更新，不手改；`USER CODE` 唯一例外须先获用户确认且仅薄转发，具体边界见 ARC-2/ARC-3。`FATFS/Target/bsp_driver_user_diskio.*` 是自维护契约。
- 不绕过 Hook：不用 `--no-verify`、不强推、不设置或写入 `ALLOW_GENERATED_UPDATE`（HAR-4、GIT-4）。克隆后执行 `./scripts/install-git-hooks.ps1`。
- 只做授权范围内改动；改公开接口、词典、ADR 或生成器配置头（`lv_conf.h`、`FreeRTOSConfig.h`、`ffconf.h`）前先问用户，已有明确授权沿用。

## 完成前

按 [verification](docs/shape/sources/verification.md) 验证：声称软件验证完成前 `./scripts/verify.ps1`（FULL，含 GUI 模拟器场景）必须通过；GUI 基线变更遵守 GUI-4。
`PASS_HOST_ONLY`、`NEEDS_HARDWARE_VALIDATION` 和 PC 像素等价都不是板级验收；待上板事项标 `hw:pending`。非 trivial 变化统一用 `mattpocock-skills:code-review` 审阅（名称带插件前缀；规范轴对照 [CODING_STANDARDS](CODING_STANDARDS.md)，需求轴对照 spec/ticket），本仓库其他文档说“审阅”即指它；范围与证据要求见 [harness](docs/shape/harness.md#verification)。
