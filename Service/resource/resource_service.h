/**
 ******************************************************************************
 * @file    resource_service.h
 * @brief   当前产品启动期只读资源加载 Service Interface。
 ******************************************************************************
 */

#ifndef RESOURCE_SERVICE_H
#define RESOURCE_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

#include "Service/service.h"

/** @brief Resource Service 初始化失败阶段。 */
typedef enum
{
    SERVICE_RESOURCE_STAGE_NONE = 0U,          /**< 尚未失败，或尚未开始加载。 */
    SERVICE_RESOURCE_STAGE_MAP_FLASH,          /**< 开启外部 Flash 映射窗口失败。 */
    SERVICE_RESOURCE_STAGE_OPEN_PACKAGE,       /**< 打开 RPKC1 资源包失败。 */
    SERVICE_RESOURCE_STAGE_CHECK_IDENTITY,     /**< 资源包身份或版本与产品期望不符。 */
    SERVICE_RESOURCE_STAGE_FIND_ENTRY,         /**< 找不到当前必需的资源目录项。 */
    SERVICE_RESOURCE_STAGE_CHECK_TYPE,         /**< 资源类型不是当前加载路径所接受的类型。 */
    SERVICE_RESOURCE_STAGE_CHECK_METADATA,     /**< 资源元数据非法或不被支持。 */
    SERVICE_RESOURCE_STAGE_CHECK_DESTINATION,  /**< 加载目标地址、容量或对齐不满足要求。 */
    SERVICE_RESOURCE_STAGE_VERIFY_DATA,        /**< 资源载荷校验失败。 */
    SERVICE_RESOURCE_STAGE_CLEAN_CACHE         /**< 映射窗口的 Cache 维护失败。 */
} Service_ResourceStageTypeDef;

/** @brief Resource Service 最近一次初始化结果快照。 */
typedef struct
{
    bool IsReady;
    uint32_t FailedResourceID;
    Service_ResourceStageTypeDef FailedStage;
    uint32_t ComponentStatus;
    uint32_t VendorID;
    uint32_t ProductID;
    uint64_t PackageVersion;
    uint16_t EntryCount;
} Service_ResourceDiagnosticsTypeDef;

/**
 * @brief 可选字体载荷在 SDRAM 中的只读位置。
 * @note  Data 指向 Resource Service 独占的 FONT SDRAM 区，内容为资源包 FONT 条目的
 *        Data 原样字节（lv_font_conv bin），调用者只读、不写回；不是 NOR 或映射窗口地址。
 */
typedef struct
{
    bool IsAvailable;     /**< 字体载荷已复制、目标 CRC 已通过且 Cache 已 Clean。 */
    const uint8_t *Data;  /**< 载荷起点；不可用时为 NULL。 */
    uint32_t Length;      /**< 载荷字节数；不可用时为 0。 */
} Service_ResourceFontTypeDef;

Service_StatusTypeDef Service_Resource_Init(void);
bool Service_Resource_IsReady(void);
Service_StatusTypeDef Service_Resource_GetDiagnostics(
    Service_ResourceDiagnosticsTypeDef *diagnostics);
Service_StatusTypeDef Service_Resource_GetFont(Service_ResourceFontTypeDef *font);

/** @brief 只读查询 14、16、18、20 px 正文载荷，曲名仍由 GetFont 提供。 */
Service_StatusTypeDef Service_Resource_GetReaderFont(uint8_t pixels, Service_ResourceFontTypeDef *font);

#endif /* RESOURCE_SERVICE_H */
