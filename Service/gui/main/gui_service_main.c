/**
  ******************************************************************************
  * @file    gui_service_main.c
  * @brief   Main Screen 运行时 Module 编排入口。
  *
  * @details
  *          本 Module 只定义 Main Screen 运行时准备的稳定顺序：先由 Pager 完成
  *          布局、初始 Music 页面定位和循环分页事件绑定，再由 Queue 打开
  *          QueueTab 滚动（可见行由后续 QueueApply 按 Length 填入），
 *          再绑定 Now Playing 三键，再把假唱盘第一帧绑到 Image，最后由 Background 根据已稳定的对象坐标
 *          构建局部毛玻璃。具体分页状态、Queue 行、三键命令、唱盘像素和图像资源均由各自子 Module
 *          私有持有；本文件不直接操作界面对象或 Canvas 缓冲。
  ******************************************************************************
  */

#include "Service/gui/main/gui_service_main.h"

#include "Service/gui/main/background/gui_service_main_background.h"
#include "Service/gui/main/pager/gui_service_main_pager.h"
#include "Service/gui/main/queue/gui_service_main_queue.h"
#include "Service/gui/main/settings/gui_service_main_settings.h"
#include "Service/gui/main/title/gui_service_main_title.h"
#include "Service/gui/main/transport/gui_service_main_transport.h"
#include "Service/gui/main/vinyl/gui_service_main_vinyl.h"

/**
 * @brief 准备 Main Screen 的运行时分页、Queue 行、三键、假唱盘与局部毛玻璃效果。
 * @param clear_wallpaper 当前清晰系统壁纸。
 * @retval SERVICE_OK Main Pager、Queue、Transport、Vinyl 与 Background Module 均已完成初始化。
 * @retval SERVICE_NOT_READY Main 对象、QueueTab、三键、唱盘 Image 或布局尚未就绪。
 * @retval SERVICE_ERROR Background 生成毛玻璃或裁剪失败。
 * @retval SERVICE_INVALID_PARAM 壁纸图片、局部裁剪区域、唱盘尺寸或 Canvas 参数不满足约束。
 * @note 必须在 view/ 创建界面后、Boot 背景准备前由 GUI Service 调用一次。先初始化
 *       Pager 可保证 Background 的首帧裁剪以居中的 MusicPage 实际坐标为准；Queue
 *       在 Pager 之后打开 QueueTab 滚动，Transport 绑定三键，Title 写入初始 `--`，Vinyl 绑假唱盘第一帧，Background 最后。可见行由
 *       GUI Task 经 QueueApply 填入。调用者不得直接调用任何 Main 子 Module。
 */
Service_StatusTypeDef service_gui_main_prepare(
    const lv_img_dsc_t *clear_wallpaper)
{
    Service_StatusTypeDef status;

    status = service_gui_main_pager_prepare();

    if (status != SERVICE_OK)
    {
        return status;
    }

    status = service_gui_main_queue_prepare();

    if (status != SERVICE_OK)
    {
        return status;
    }

    status = service_gui_main_transport_prepare();

    if (status != SERVICE_OK)
    {
        return status;
    }

    status = service_gui_main_title_prepare();

    if (status != SERVICE_OK)
    {
        return status;
    }

    status = service_gui_main_vinyl_prepare();

    if (status != SERVICE_OK)
    {
        return status;
    }

    status = service_gui_main_settings_prepare();

    if (status != SERVICE_OK)
    {
        return status;
    }

    return service_gui_main_background_prepare(clear_wallpaper);
}

/**
 * @brief 按当前外观更新 Main 的运行时外观（MusicModeTabs 毛玻璃或薄层）。
 * @retval SERVICE_OK 成功。
 * @retval SERVICE_NOT_READY Main 尚未 prepare。
 * @retval SERVICE_INVALID_PARAM 首次生成毛玻璃失败。
 * @note 只能由 GUI Task 在 service_gui_main_prepare() 成功后调用。
 */
Service_StatusTypeDef service_gui_main_apply_theme(void)
{
    return service_gui_main_background_apply();
}

/**
 * @brief 查询 Main Screen 当前逻辑活动页是否为 Settings 页。
 * @retval true 当前活动页是 Settings 页。
 * @retval false Main 尚未准备或当前停在 Music / Books 页。
 */
bool service_gui_main_is_settings_active(void)
{
    return service_gui_main_pager_is_settings_active();
}
