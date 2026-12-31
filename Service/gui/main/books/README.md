# Books 内容页

[view](../../view/README.md) 在 Main 的 Books 页创建固定标题、状态文字和三列滚动区，沿用主题共享颜色与曲名 12 px 字体。此模块只在 GUI 任务中经句柄绑定下标、更新文本和选中态，既不访问文件，也不包含 APP 头。

- `Service_GUI_BooksApply` 接受一整份书名、说明、计数和状态文本。标签拷贝内容，应用可复用源缓冲。换架清选中并滚回起点。控件最多 30 组，常驻于 Main。
- 纵滑由书架处理，横滑由 Main 翻页。短按经输入单槽发 `SERVICE_GUI_INPUT_BOOK_SELECT`，参数为当前架内零基下标。应用把下标结合已显示的快照转换为选书路径。
- `Service_GUI_BookSelect` 根据前台核对结果高亮对应书或显示读取错误。应用过滤已经过期的结果。

用 [模拟器](../../../../Tools/gui_simulator/README.md) 的 books、pager 场景验证入口与返回。
