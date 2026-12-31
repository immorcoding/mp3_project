# Inbox: books-236

- 2026-12-31 · gui/navigation · approved · #233 已确认 D 版 Books。沿用 Main 状态栏、壁纸与圆点，标题行显示 Books 和在架数量，纵向滚动区域横滑交还 Main。无阅读记录时不留卡片空位。基础选书先按文件名展示，三列生成封面沿用同一选书语义。系统控件英文，书名保留原文。
- 2026-12-31 · routes · route · APP/apps/* 的目标应用增加 APP/apps/books/README.md。书架遵守 GUI、ARC-22 至 ARC-28 与 STOR-8，Service/gui/main/books 由 Service/gui/README.md 指向。
- 2026-12-31 · architecture/apps · cite · ARC-25 的约 8 KiB 交接上限足以容纳 30 条 256 字节路径和书架状态，编译时检查总量，后续扩展书架元数据时需重新核算。
