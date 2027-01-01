# Books 内容页

[view](../../view/README.md) 在 Main 的 Books 页创建固定标题、状态文字和三列滚动区，沿用主题共享颜色与曲名 12 px 字体。此模块只在 GUI 任务中经句柄绑定下标、更新文本、绘制封面和处理手势，既不访问文件，也不包含 APP 头。

- 阅读菜单、输入、排版和存档校验共用 `Service_GUI_ReaderPixels` 和 `Service_GUI_ReaderSizeValid`。
- `Service_GUI_BooksApply` 接受一整份书名、说明、计数和状态文本。标签拷贝内容，应用可复用源缓冲。换架清选中并滚回起点。手指仍按住旧封面时忽略本次按压直到松手，避免快速换卡后误选同位置的新书。控件最多 30 组，常驻于 Main。
- 有匹配记录时，在三列书架前显示 Continue 卡片，含 44 × 62 缩略图、书名、单行章名或状态、全书百分比与进度条。卡片和首本封面共用短按与长按规则，随网格纵滑。已读书显示进度，子目录书追加父目录。没有匹配记录时，三列书架首行紧跟标题。
- 64 × 88 的封面左侧有书脊，上方书名最多两行。下方图案由 [插画绘制](gui_service_book_cover.c) 在 LVGL 重画可见封面时组合图元，复用圆角遮罩，不创建图元对象或整架位图。网格和缩略图各按可绘制的位置保存一个 32 位散列。按 UTF-8 主名和小写 .txt 计算 FNV-1a，以右移 3 位对 12 取余选[配色](../../theme/README.md)，右移 7 位对 8 取余选图案。目录、排序和系统外观不参与，散列不用于选书。
- 只有一个全名提示标签。长按时先让 LVGL 还原标题中的省略号，复制全名后恢复两行排版，提示放在手指对侧，特长标题居中。松手、拖动、按压丢失或换架均收起。内容不足一屏时也按 LVGL 的滑动阈值过滤短按。
- 纵滑由书架处理，横滑由 Main 翻页。短按经输入单槽发 `SERVICE_GUI_INPUT_BOOK_SELECT`，参数为显示项携带的原始架内零基下标。应用把下标结合已显示的快照转换为选书路径。

## 阅读层

`Service_GUI_ReaderApply` 接收打开中、空书、失败、正文或关闭状态。打开时复制原文书名供底部菜单显示。排版前调用 `Service_GUI_ReaderMeasure` 绑定真实字体，按行高与行距返回可用行数、行宽与字形前进量函数。正文由 Label 复制带显式换行的 UTF-8 串，使用 LONG_CLIP，避免再次折行。默认 16 px，解码与回退遵守[字库生命周期](../../font/README.md)。没有可用正文时以常驻字体显示英文提示和 Books。

底行的 Font 显示实际字号，轻点展开或收起四个选项。选中档位保持高亮，短按后保留菜单。Night / Day 显示下次点按的动作。应用接收 `BOOK_SIZE` 的像素或 `BOOK_NIGHT` 的目标开关。`Service_GUI_ReaderNight` 独立切换阅读样式，不改变字库或页面。服务只在主循环处理这些请求，不在绘制或输入回调内解码。

`Service_GUI_ReaderMeasure` 的 pixels 参数输入请求值，成功时输出实际值。14、16、18、20 px 对应 4、5、6、7 px 行距。当前字体行高为 19、21、23、26 px，290 px 高度容纳 12、11、10、9 行。切换成功先隐藏旧断行，待完整新页提交才一起显示正文和章名。目标不可用时保留可用字库和原排版，应用提示用户。菜单的书名沿用常驻 12 px 曲名字体。

章首页用 `Service_GUI_ReaderOpening` 同步提交章名、实际行数与正文。标题标签与正文一起切换字体，按相同行距居中显示，正文下移相应的行数。切回普通页时隐藏标题并恢复正文位置。

阅读层是 Main 横滑视口的同级对象，盖住圆点和书架，沿用状态栏。短按中央 40% 同时显示顶部导航与底部菜单，点空白处或 Done 收起。正文左 30% 或右滑发上一页，右 30% 或左滑发下一页。按下时锁定目标，松手时只判一次，横移需达到 LVGL 手势门限且超过纵移。垂直拖动、长按不翻页。按钮与菜单独立命中，拖动不下传。返回按钮发 `SERVICE_GUI_INPUT_BOOK_BACK`，应用使旧需求失效，关闭阅读层。状态栏的 USER_1 状态随阅读层切换，未复制系统信息。

`Service_GUI_ReaderNavigation` 保存可见页的千分比、当前章号和只读查询回调。标题按 1 到总章数取用并立即复制，零表示前言或无章。离开阅读或显示错误时撤销回调。Chapters 打开目录，Reader 收起并保留原页，按目录行或前后章发送 `BOOK_CHAPTER`。第一章之前存在前言时 Start 返回书首。禁用按钮仍独占触摸。目录只创建五行加一条拖动备用行，纵向移动使用 32 位逻辑像素，向右侧 24 px 区域拖动可快速定位。标题和工具栏使用常驻字体。

全书进度在顶栏显示可见页，底部显示当前章或索引状态。按下滑块发 `BOOK_SEEK_PRESS` 取消前次未完成定位。拖动仅在底部预览目标百分比和章节，松手发 `BOOK_SEEK` 交付最终千分比。目录尚无可用条目时也能拖动，整书只有一页时不提供跳转。

应用通过 `Service_GUI_ReadingNotice` 同步传入英文保存或换档提示，传空指针收起。书架与阅读层各有一个常驻隐藏标签，提示不重排正文，阅读提示位于导航下方，点按不穿透。提示期限由应用按 GUI 步维护。

用 [模拟器](../../../../Tools/gui_simulator/README.md) 的 books、books_hold、books_continue、books_recent、books_title、reader、reader_turns、reader_size、reader_preferences、reader_chapters、reader_navigation、reader_directory、reader_seek、reader_seek_pending、reader_resume、reader_resume_chapter、reader_errors、reader_no_font、pager 场景验证。模拟器 H 键查看堆余量，真实触摸、拖动帧耗时和并发播放由板测验证。
