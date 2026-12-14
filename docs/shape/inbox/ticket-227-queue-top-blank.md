# Inbox: ticket-227-queue-top-blank

- 2026-12-14 · gui · cite · GUI-4 · #227 修 Queue 拔插卡后顶部空白（`Service/gui/main/queue/gui_service_main_queue.c`：从空窗重填时滚回顶部）。现有 42 个场景 213 帧哈希全部不变；新增 `queue_remount_top`（4 帧）逐帧看过：`remount_drag`、`remount_fling` 两帧重扫后第 1 首画在顶部，修复前两帧都是整屏空白（同一哈希 `82152947`）。
- 2026-12-14 · gui · friction · GUI-16 · LVGL 8.3 在内容为空的滚动对象上结束滚动手势（拖动松手或惯性结束）时，按“下沿越界”回弹，把 `scroll_y` 置为 −视口高度；之后补回内容不会自动校正。凡是“清空列表再重填”的滚动容器都要在重填时显式定位，不能只靠增量补偿。
