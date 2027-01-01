# Inbox: books-233-review

- 2027-01-01 · gui/ownership · cite · GUI-4 · 按已确认的 D 版章首页规则，目录生成中也把独立章名居中、下接正文，上一章到此截断。保留导航的真实索引状态与原文锚点。用 1da2921b 比较所有模拟器帧，重点核对 reader_music 首两页。
- 2027-01-01 · architecture/apps · cite · ARC-23 / ARC-24 / ARC-26 / ARC-27 · GUI 只读无锁卷代次和当前 Books 可见性，退出或锁屏取消书架候选取样、正文与预取的跨步 SD 占用。待保存的身份核验保留，离开前台后按一次短读处理。设备上的深定位等待和音频欠载留待 #249。
- 2027-01-01 · architecture/apps · approved · ARC-22 / ARC-27 · 经用户授权，仅 Books 后台读取或提交机内盘记录和偏好的一次事务可临时跨步持一枚独立 Flash 文件令牌，每步最多一次耗时文件调用，忙时 10 ms 后再试。完成、失败或换卷清理，关闭失败保留令牌仅用于重试关闭。SD 和音频不变。
- 2027-01-01 · gui/ownership · cite · GUI-4 · 全部 435 帧终比只有 reader_music 的 opening、turned、directory 改变。逐帧检查首章和第二章分别居中、下接正文、目录高亮第二章。末块慢读替身兼容回看一字节，拖动中不被迟到定位覆盖。
