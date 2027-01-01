/**
 ******************************************************************************
 * @file    resource_service.c
 * @brief   当前产品 RPKC1 映射、校验和 SDRAM 启动加载实现。
 ******************************************************************************
 */

#include "Service/resource/resource_service.h"
#include "Service/resource/resource_service_config.h"

#include <stddef.h>
#include <string.h>

#include "Adapters/cortex/cache/cortex_m7_dcache_adapter.h"
#if SERVICE_RESOURCE_LOG_ENABLE && SERVICE_RESOURCE_LOG_TIMING_ENABLE
#include "Adapters/cortex/cycle_counter/cortex_m7_cycle_counter_adapter.h"
#endif
#include "Components/log/log.h"
#include "Components/resource_pack/resource_pack.h"
#include "Platform/flash/platform_flash.h"

/** @brief 链接器为 CP936 Unicode 到 OEM 表预留的 SDRAM 起点。 */
extern uint8_t __external_resource_uni2oem_start__[];
/** @brief 链接器为 CP936 Unicode 到 OEM 表预留的 SDRAM 终点。 */
extern uint8_t __external_resource_uni2oem_end__[];
/** @brief 链接器为 CP936 OEM 到 Unicode 表预留的 SDRAM 起点。 */
extern uint8_t __external_resource_oem2uni_start__[];
/** @brief 链接器为 CP936 OEM 到 Unicode 表预留的 SDRAM 终点。 */
extern uint8_t __external_resource_oem2uni_end__[];
/** @brief 链接器为默认壁纸数据预留的 SDRAM 起点。 */
extern uint8_t __external_resource_wallpaper_start__[];
/** @brief 链接器为默认壁纸数据预留的 SDRAM 终点。 */
extern uint8_t __external_resource_wallpaper_end__[];
/** @brief 链接器为唱盘底图数据预留的 SDRAM 起点。 */
extern uint8_t __external_resource_vinyl_start__[];
/** @brief 链接器为唱盘底图数据预留的 SDRAM 终点。 */
extern uint8_t __external_resource_vinyl_end__[];
/** @brief 链接器为可选 FONT 载荷预留的 SDRAM 起点。 */
extern uint8_t __external_resource_font_start__[];
/** @brief 链接器为可选 FONT 载荷预留的 SDRAM 终点。 */
extern uint8_t __external_resource_font_end__[];

/* 四档正文各有独立的 Cache 行范围，一项失败不影响其余字号。 */
extern uint8_t __external_resource_reader_14_start__[], __external_resource_reader_14_end__[];
extern uint8_t __external_resource_reader_16_start__[], __external_resource_reader_16_end__[];
extern uint8_t __external_resource_reader_18_start__[], __external_resource_reader_18_end__[];
extern uint8_t __external_resource_reader_20_start__[], __external_resource_reader_20_end__[];

/** @brief 单个启动资源的产品约束和 SDRAM 目标。 */
typedef struct
{
    uint32_t ResourceID;
    uint16_t ExpectedType;
    uint8_t *DestinationStart;
    uint8_t *DestinationEnd;
    bool Required;          /**< 为假时失败只记 WARN 并继续，不写诊断快照。 */
    uint8_t FontPixels;     /**< 字体的标称高度，非字体为零。 */
    Service_ResourceFontTypeDef *Font; /**< 校验成功后发布的只读载荷。 */
} Service_ResourceTargetTypeDef;

/** @brief 单项资源加载失败的位置；成功时 Stage 为 NONE。 */
typedef struct
{
    Service_ResourceStageTypeDef Stage;
    ResourcePack_StatusTypeDef ComponentStatus;
    uint32_t DataLength;    /**< 成功时为已复制到目标区的字节数。 */
} Service_ResourceLoadResultTypeDef;

/** @brief 当前资源包物理位置和产品身份。 */
typedef struct
{
    uint32_t FlashOffset;
    uint32_t MaximumSize;
    uint32_t VendorID;
    uint32_t ProductID;
} Service_ResourceSourceConfigTypeDef;

/** @brief 当前产品只允许从预留的 NOR 资源分区打开 RPKC1。 */
static const Service_ResourceSourceConfigTypeDef resource_source_config = {
    .FlashOffset = SERVICE_RESOURCE_FLASH_OFFSET,
    .MaximumSize = SERVICE_RESOURCE_MAXIMUM_SIZE,
    .VendorID = SERVICE_RESOURCE_VENDOR_ID,
    .ProductID = SERVICE_RESOURCE_PRODUCT_ID
};

/** @brief 五个只读副本的发布状态，曲名常驻，正文按标称字号查询。 */
static Service_ResourceFontTypeDef resource_font;
static Service_ResourceFontTypeDef reader_fonts[4];

/**
 * @brief 启动前加载的资源：四项必需资源在前，可选 FONT 在最后。
 * @note  可选项排在最后，必需项任一失败时不会先占用或改写可选项的状态。
 */
static const Service_ResourceTargetTypeDef resource_targets[] = {
    {
        .ResourceID = SERVICE_RESOURCE_ID_CP936_UNI2OEM,
        .ExpectedType = RESOURCE_PACK_TYPE_BINARY,
        .DestinationStart = __external_resource_uni2oem_start__,
        .DestinationEnd = __external_resource_uni2oem_end__,
        .Required = true
    },
    {
        .ResourceID = SERVICE_RESOURCE_ID_CP936_OEM2UNI,
        .ExpectedType = RESOURCE_PACK_TYPE_BINARY,
        .DestinationStart = __external_resource_oem2uni_start__,
        .DestinationEnd = __external_resource_oem2uni_end__,
        .Required = true
    },
    {
        .ResourceID = SERVICE_RESOURCE_ID_DEFAULT_WALLPAPER,
        .ExpectedType = RESOURCE_PACK_TYPE_IMAGE,
        .DestinationStart = __external_resource_wallpaper_start__,
        .DestinationEnd = __external_resource_wallpaper_end__,
        .Required = true
    },
    {
        .ResourceID = SERVICE_RESOURCE_ID_VINYL_DISC,
        .ExpectedType = RESOURCE_PACK_TYPE_IMAGE,
        .DestinationStart = __external_resource_vinyl_start__,
        .DestinationEnd = __external_resource_vinyl_end__,
        .Required = true
    },
    {
        .ResourceID = SERVICE_RESOURCE_ID_FONT,
        .ExpectedType = RESOURCE_PACK_TYPE_FONT,
        .DestinationStart = __external_resource_font_start__,
        .DestinationEnd = __external_resource_font_end__,
        .Required = false,
        .FontPixels = SERVICE_RESOURCE_FONT_PIXEL_HEIGHT,
        .Font = &resource_font
    },
    {
        .ResourceID = SERVICE_RESOURCE_ID_READER_14,
        .ExpectedType = RESOURCE_PACK_TYPE_FONT,
        .DestinationStart = __external_resource_reader_14_start__,
        .DestinationEnd = __external_resource_reader_14_end__,
        .Required = false,
        .FontPixels = 14U,
        .Font = &reader_fonts[0]
    },
    {
        .ResourceID = SERVICE_RESOURCE_ID_READER_16,
        .ExpectedType = RESOURCE_PACK_TYPE_FONT,
        .DestinationStart = __external_resource_reader_16_start__,
        .DestinationEnd = __external_resource_reader_16_end__,
        .Required = false,
        .FontPixels = 16U,
        .Font = &reader_fonts[1]
    },
    {
        .ResourceID = SERVICE_RESOURCE_ID_READER_18,
        .ExpectedType = RESOURCE_PACK_TYPE_FONT,
        .DestinationStart = __external_resource_reader_18_start__,
        .DestinationEnd = __external_resource_reader_18_end__,
        .Required = false,
        .FontPixels = 18U,
        .Font = &reader_fonts[2]
    },
    {
        .ResourceID = SERVICE_RESOURCE_ID_READER_20,
        .ExpectedType = RESOURCE_PACK_TYPE_FONT,
        .DestinationStart = __external_resource_reader_20_start__,
        .DestinationEnd = __external_resource_reader_20_end__,
        .Required = false,
        .FontPixels = 20U,
        .Font = &reader_fonts[3]
    }
};

/** @brief Service 生命周期内保留的最终状态和最近失败信息；只记录必需资源与包级失败。 */
static Service_ResourceDiagnosticsTypeDef resource_diagnostics;

#if SERVICE_RESOURCE_LOG_ENABLE
/**
 * @brief 将无符号 64 位整数转换为十进制字符串。
 * @param value 待转换数值。
 * @param text 接收字符串的缓冲区。
 * @param text_size 缓冲区字节数，包含字符串结束符。
 * @retval true 转换成功。
 * @retval false 参数无效或缓冲区空间不足。
 */
static bool resource_format_u64(uint64_t value, char *text, uint32_t text_size)
{
    char reversed_digits[20];
    uint32_t digit_count = 0U;

    if ((text == NULL) || (text_size == 0U))
    {
        return false;
    }

    do
    {
        reversed_digits[digit_count] = (char)('0' + (value % 10U));
        digit_count++;
        value /= 10U;
    } while (value != 0U);

    if (text_size <= digit_count)
    {
        return false;
    }

    for (uint32_t index = 0U; index < digit_count; index++)
    {
        text[index] = reversed_digits[digit_count - index - 1U];
    }

    text[digit_count] = '\0';
    return true;
}
#endif

/**
 * @brief 记录初始化失败的资源、阶段和 Component 状态。
 * @param resource_id 失败资源 ID；包级失败使用零。
 * @param stage 失败阶段。
 * @param component_status 最接近失败原因的 Component 状态。
 * @return 固定返回 SERVICE_ERROR，便于调用者直接上抛。
 */
static Service_StatusTypeDef resource_fail(
    uint32_t resource_id,
    Service_ResourceStageTypeDef stage,
    ResourcePack_StatusTypeDef component_status)
{
    resource_diagnostics.IsReady = false;
    resource_diagnostics.FailedResourceID = resource_id;
    resource_diagnostics.FailedStage = stage;
    resource_diagnostics.ComponentStatus = component_status;
    return SERVICE_ERROR;
}

/**
 * @brief 校验当前产品对 CP936 BINARY Metadata 的额外约束。
 * @param entry 当前 BINARY Entry。
 * @param view 当前包内 View。
 * @return Component 风格的约束校验状态。
 */
static ResourcePack_StatusTypeDef resource_validate_cp936_metadata(
    const ResourcePack_EntryTypeDef *entry,
    const ResourcePack_EntryViewTypeDef *view)
{
    ResourcePack_BinaryMetadataTypeDef metadata;
    ResourcePack_StatusTypeDef status = ResourcePack_DecodeBinaryMetadata(
        entry,
        view,
        &metadata);

    if (status != RESOURCE_PACK_OK)
    {
        return status;
    }

    if ((metadata.ElementFormat != RESOURCE_PACK_ELEMENT_FORMAT_UINT16) ||
        (metadata.ByteOrder != RESOURCE_PACK_BYTE_ORDER_LITTLE_ENDIAN) ||
        (metadata.ElementSize != 2U) ||
        (metadata.ElementCount != SERVICE_RESOURCE_CP936_ELEMENT_COUNT) ||
        (entry->DataLength != SERVICE_RESOURCE_CP936_TABLE_BYTES))
    {
        return RESOURCE_PACK_FORMAT_ERROR;
    }

    return RESOURCE_PACK_OK;
}

/**
 * @brief 校验当前产品对 LVGL TRUE_COLOR_ALPHA 图片 Metadata 的额外约束。
 * @param entry 当前 IMAGE Entry。
 * @param view 当前包内 View。
 * @param width 期望宽度，单位为像素。
 * @param height 期望高度，单位为像素。
 * @param stride_bytes 期望一行字节数。
 * @param data_bytes 期望载荷字节数。
 * @return Component 风格的约束校验状态。
 */
static ResourcePack_StatusTypeDef resource_validate_true_color_alpha_image(
    const ResourcePack_EntryTypeDef *entry,
    const ResourcePack_EntryViewTypeDef *view,
    uint32_t width,
    uint32_t height,
    uint32_t stride_bytes,
    uint32_t data_bytes)
{
    ResourcePack_ImageMetadataTypeDef metadata;
    ResourcePack_StatusTypeDef status = ResourcePack_DecodeImageMetadata(
        entry,
        view,
        &metadata);

    if (status != RESOURCE_PACK_OK)
    {
        return status;
    }

    if ((metadata.ImageFormat != RESOURCE_PACK_IMAGE_FORMAT_LVGL_NATIVE) ||
        (metadata.PixelFormat != RESOURCE_PACK_PIXEL_FORMAT_TRUE_COLOR_ALPHA) ||
        (metadata.Width != width) ||
        (metadata.Height != height) ||
        (metadata.StrideBytes != stride_bytes) ||
        (metadata.FrameCount != 1U) ||
        (metadata.ColorSpace != RESOURCE_PACK_COLOR_SPACE_SRGB) ||
        (metadata.AlphaMode != RESOURCE_PACK_ALPHA_MODE_STRAIGHT) ||
        (entry->DataLength != data_bytes))
    {
        return RESOURCE_PACK_FORMAT_ERROR;
    }

    return RESOURCE_PACK_OK;
}

/**
 * @brief 校验当前产品对 FONT Metadata 的额外约束。
 * @param[in] pixels 该资源 ID 的标称像素高度。
 * @param[in] entry 当前 FONT Entry。
 * @param[in] view 当前包内 View。
 * @return Component 风格的约束校验状态。
 * @note  Component 已核对 bin 分段与 Metadata 一致、位图总量小于 2 MiB；这里核对字号与位深。字形表由 GUI 字体子模块解析。
 */
static ResourcePack_StatusTypeDef resource_validate_font_metadata(
    uint8_t pixels,
    const ResourcePack_EntryTypeDef *entry,
    const ResourcePack_EntryViewTypeDef *view)
{
    ResourcePack_FontMetadataTypeDef metadata;
    ResourcePack_StatusTypeDef status = ResourcePack_DecodeFontMetadata(
        entry,
        view,
        &metadata);

    if (status != RESOURCE_PACK_OK)
    {
        return status;
    }

    ResourcePack_FontBinLayoutTypeDef layout;
    if ((metadata.NominalPixelHeight != pixels) ||
        (ResourcePack_LocateFontBin(view->Data, entry->DataLength, &layout) != RESOURCE_PACK_OK) ||
        (layout.BitsPerPixel != 4U))
    {
        return RESOURCE_PACK_FORMAT_ERROR;
    }

    return RESOURCE_PACK_OK;
}

/**
 * @brief 依据目标 ID 和类型执行当前产品的 Metadata 约束校验。
 * @param[in] target 当前目标配置。
 * @param[in] entry 匹配 Entry。
 * @param[in] view 匹配包内 View。
 * @return Metadata 校验状态。
 */
static ResourcePack_StatusTypeDef resource_validate_target_metadata(
    const Service_ResourceTargetTypeDef *target,
    const ResourcePack_EntryTypeDef *entry,
    const ResourcePack_EntryViewTypeDef *view)
{
    if ((target->ResourceID == SERVICE_RESOURCE_ID_CP936_UNI2OEM) ||
        (target->ResourceID == SERVICE_RESOURCE_ID_CP936_OEM2UNI))
    {
        return resource_validate_cp936_metadata(entry, view);
    }

    if (target->ResourceID == SERVICE_RESOURCE_ID_DEFAULT_WALLPAPER)
    {
        return resource_validate_true_color_alpha_image(
            entry,
            view,
            SERVICE_RESOURCE_WALLPAPER_WIDTH,
            SERVICE_RESOURCE_WALLPAPER_HEIGHT,
            SERVICE_RESOURCE_WALLPAPER_STRIDE_BYTES,
            SERVICE_RESOURCE_WALLPAPER_BYTES);
    }

    if (target->ResourceID == SERVICE_RESOURCE_ID_VINYL_DISC)
    {
        return resource_validate_true_color_alpha_image(
            entry,
            view,
            SERVICE_RESOURCE_VINYL_WIDTH,
            SERVICE_RESOURCE_VINYL_HEIGHT,
            SERVICE_RESOURCE_VINYL_STRIDE_BYTES,
            SERVICE_RESOURCE_VINYL_BYTES);
    }

    if (target->Font != NULL)
    {
        return resource_validate_font_metadata(target->FontPixels, entry, view);
    }

    return RESOURCE_PACK_UNSUPPORTED_TYPE;
}

/**
 * @brief 记录单项加载失败的阶段与 Component 状态。
 * @param[out] result 接收失败位置。
 * @param[in] stage 失败阶段。
 * @param[in] component_status 最接近失败原因的 Component 状态。
 * @return 固定返回 false，便于调用者直接上抛。
 */
static bool resource_load_failed(
    Service_ResourceLoadResultTypeDef *result,
    Service_ResourceStageTypeDef stage,
    ResourcePack_StatusTypeDef component_status)
{
    result->Stage = stage;
    result->ComponentStatus = component_status;
    result->DataLength = 0U;
    return false;
}

/**
 * @brief 查找、校验并加载一项目标资源到链接器预留的 SDRAM。
 * @param[in] handle 当前启动期资源包句柄。
 * @param[in] target 产品目标配置。
 * @param[out] result 接收失败阶段与 Component 状态，成功时接收复制字节数。
 * @retval true 已复制、校验目标 CRC 并 Clean Cache。
 * @retval false 失败；本函数不写诊断快照，由调用者按必需/可选决定处理方式。
 */
static bool resource_load_target(
    const ResourcePack_HandleTypeDef *handle,
    const Service_ResourceTargetTypeDef *target,
    Service_ResourceLoadResultTypeDef *result)
{
    ResourcePack_EntryTypeDef entry;
    ResourcePack_EntryViewTypeDef view;
    ResourcePack_StatusTypeDef component_status;
    uint32_t destination_size;
#if SERVICE_RESOURCE_LOG_ENABLE && SERVICE_RESOURCE_LOG_ENTRY_ENABLE && \
    SERVICE_RESOURCE_LOG_TIMING_ENABLE
    const uint32_t start_cycles = CortexM7CycleCounter_Read();
#endif

    component_status = ResourcePack_FindEntry(handle, target->ResourceID, &entry);
    if (component_status != RESOURCE_PACK_OK)
    {
        return resource_load_failed(result,
                                    SERVICE_RESOURCE_STAGE_FIND_ENTRY,
                                    component_status);
    }

    if (entry.ResourceType != target->ExpectedType)
    {
        return resource_load_failed(result,
                                    SERVICE_RESOURCE_STAGE_CHECK_TYPE,
                                    RESOURCE_PACK_FORMAT_ERROR);
    }

    component_status = ResourcePack_GetEntryView(handle, &entry, &view);
    if (component_status != RESOURCE_PACK_OK)
    {
        return resource_load_failed(result,
                                    SERVICE_RESOURCE_STAGE_CHECK_METADATA,
                                    component_status);
    }

    component_status = resource_validate_target_metadata(target, &entry, &view);
    if (component_status != RESOURCE_PACK_OK)
    {
        return resource_load_failed(result,
                                    SERVICE_RESOURCE_STAGE_CHECK_METADATA,
                                    component_status);
    }

    destination_size = (uint32_t)(target->DestinationEnd - target->DestinationStart);
    if ((destination_size < entry.DataLength) ||
        (((uintptr_t)target->DestinationStart % CORTEX_M7_DCACHE_LINE_SIZE) != 0U))
    {
        return resource_load_failed(result,
                                    SERVICE_RESOURCE_STAGE_CHECK_DESTINATION,
                                    RESOURCE_PACK_FORMAT_ERROR);
    }

    memcpy(target->DestinationStart, view.Data, entry.DataLength);

    if (ResourcePack_VerifyBuffer(target->DestinationStart,
                                  entry.DataLength,
                                  entry.DataCRC32) != RESOURCE_PACK_OK)
    {
        return resource_load_failed(result,
                                    SERVICE_RESOURCE_STAGE_VERIFY_DATA,
                                    RESOURCE_PACK_CRC_ERROR);
    }

    if (!CortexM7DCache_Clean_Rounded(target->DestinationStart, entry.DataLength))
    {
        return resource_load_failed(result,
                                    SERVICE_RESOURCE_STAGE_CLEAN_CACHE,
                                    RESOURCE_PACK_INVALID_PARAM);
    }

    result->Stage = SERVICE_RESOURCE_STAGE_NONE;
    result->ComponentStatus = RESOURCE_PACK_OK;
    result->DataLength = entry.DataLength;
    /* 启动日志核心只保留最后五行，字体合并到加载末尾的一条汇总，避免挤掉原有记录。 */
    if (target->Font != NULL)
    {
        return true;
    }

#if SERVICE_RESOURCE_LOG_ENABLE && SERVICE_RESOURCE_LOG_ENTRY_ENABLE
    char version_text[21] = "?";

    (void)resource_format_u64(entry.ResourceVersion,
                              version_text,
                              sizeof(version_text));

    /* 可选的耗时片段只构造一次：未启用计时时三段都为空串，日志格式随之回到不含 time= 的形式。 */
    const char *time_label = "";
    const char *time_value = "";
    const char *time_unit = "";
#if SERVICE_RESOURCE_LOG_TIMING_ENABLE
    /* 单项耗时含 Metadata 校验、复制、目标 CRC 与 Clean，供板测核对各必需条目的启动开销。 */
    char elapsed_us_text[21] = "?";
    const uint32_t elapsed_cycles = CortexM7CycleCounter_Read() - start_cycles;
    const uint32_t frequency_hz = CortexM7CycleCounter_GetFrequencyHz();

    if (frequency_hz != 0U)
    {
        (void)resource_format_u64(
            (uint64_t)elapsed_cycles * 1000000ULL / frequency_hz,
            elapsed_us_text,
            sizeof(elapsed_us_text));
    }
    time_label = ", time=";
    time_value = elapsed_us_text;
    time_unit = " us";
#endif

    (void)LOG_Printf(LOG_LEVEL_INFO,
                     "RESOURCE",
                     "Loaded id=%lu, type=%u, version=%s, bytes=%lu%s%s%s.",
                     (unsigned long)entry.ResourceID,
                     (unsigned int)entry.ResourceType,
                     version_text,
                     (unsigned long)entry.DataLength,
                     time_label,
                     time_value,
                     time_unit);
#endif

    return true;
}

/**
 * @brief 可选资源加载失败：记一条带 ResourceID、阶段与 Component 状态的 WARN 后继续。
 * @param[in] target 失败的可选目标。
 * @param[in] result 失败阶段与 Component 状态。
 * @note  不写诊断快照，必需资源的最近失败信息不被覆盖；调度器启动前调用，直接用 LOG_Printf。
 */
static void resource_skip_optional(
    const Service_ResourceTargetTypeDef *target,
    const Service_ResourceLoadResultTypeDef *result)
{
#if SERVICE_RESOURCE_LOG_ENABLE
    (void)LOG_Printf(LOG_LEVEL_WARN,
                     "RESOURCE",
                     "Optional resource unavailable: id=%lu, stage=%lu, component=%lu.",
                     (unsigned long)target->ResourceID,
                     (unsigned long)result->Stage,
                     (unsigned long)result->ComponentStatus);
#else
    (void)target;
    (void)result;
#endif
}

/**
 * @brief 在任务启动前打开 RPKC1，加载当前产品全部必需资源与可选字体。
 * @retval SERVICE_OK 四项必需资源已校验并加载到 SDRAM；可选字体按曲名或阅读字号分别查询。
 * @retval SERVICE_ERROR 映射、协议、身份、必需资源或其目标校验失败。
 * @note 初始化成功后不保留或向外发布 NOR 映射 View。可选 FONT 的任何失败只记 WARN，
 *       不改变返回值与诊断快照。
 */
Service_StatusTypeDef Service_Resource_Init(void)
{
    const uint8_t *mapped_base;
    uint32_t mapped_size;
    const uint8_t *pack;
    ResourcePack_HandleTypeDef handle = {0};
    ResourcePack_InfoTypeDef info;
    ResourcePack_StatusTypeDef component_status;
#if SERVICE_RESOURCE_LOG_ENABLE && SERVICE_RESOURCE_LOG_TIMING_ENABLE
    uint32_t start_cycles;
    uint32_t elapsed_cycles;
    uint32_t frequency_hz;
#endif

    memset(&resource_diagnostics, 0, sizeof(resource_diagnostics));
    memset(&resource_font, 0, sizeof(resource_font));
    memset(reader_fonts, 0, sizeof(reader_fonts));

#if SERVICE_RESOURCE_LOG_ENABLE && SERVICE_RESOURCE_LOG_TIMING_ENABLE
    /* 计数器由 app_init() 在调用本函数前启动；这里只读。 */
    start_cycles = CortexM7CycleCounter_Read();
#endif

    if (Platform_Flash_EnableMemoryMappedMode(&mapped_base, &mapped_size) != PLATFORM_OK)
    {
        return resource_fail(0U,
                             SERVICE_RESOURCE_STAGE_MAP_FLASH,
                             RESOURCE_PACK_NOT_OPEN);
    }

    if ((resource_source_config.FlashOffset > mapped_size) ||
        (resource_source_config.MaximumSize >
         mapped_size - resource_source_config.FlashOffset))
    {
        return resource_fail(0U,
                             SERVICE_RESOURCE_STAGE_MAP_FLASH,
                             RESOURCE_PACK_FORMAT_ERROR);
    }

    pack = mapped_base + resource_source_config.FlashOffset;
    component_status = ResourcePack_Open(pack,
                                         resource_source_config.MaximumSize,
                                         &handle);
    if (component_status != RESOURCE_PACK_OK)
    {
        return resource_fail(0U,
                             SERVICE_RESOURCE_STAGE_OPEN_PACKAGE,
                             component_status);
    }

    component_status = ResourcePack_GetInfo(&handle, &info);
    if (component_status != RESOURCE_PACK_OK)
    {
        return resource_fail(0U,
                             SERVICE_RESOURCE_STAGE_OPEN_PACKAGE,
                             component_status);
    }

    resource_diagnostics.VendorID = info.VendorID;
    resource_diagnostics.ProductID = info.ProductID;
    resource_diagnostics.PackageVersion = info.PackageVersion;
    resource_diagnostics.EntryCount = info.EntryCount;

    if ((info.VendorID != resource_source_config.VendorID) ||
        (info.ProductID != resource_source_config.ProductID))
    {
        return resource_fail(0U,
                             SERVICE_RESOURCE_STAGE_CHECK_IDENTITY,
                             RESOURCE_PACK_FORMAT_ERROR);
    }

#if SERVICE_RESOURCE_LOG_ENABLE
    char package_version_text[21] = "?";

    (void)resource_format_u64(info.PackageVersion,
                              package_version_text,
                              sizeof(package_version_text));

    (void)LOG_Printf(LOG_LEVEL_INFO,
                     "RESOURCE",
                     "RPKC1 vendor=%lu, product=%lu, version=%s, entries=%u.",
                     (unsigned long)info.VendorID,
                     (unsigned long)info.ProductID,
                     package_version_text,
                     (unsigned int)info.EntryCount);
#endif

    for (uint32_t index = 0U;
         index < sizeof(resource_targets) / sizeof(resource_targets[0]);
         index++)
    {
        const Service_ResourceTargetTypeDef *target = &resource_targets[index];
        Service_ResourceLoadResultTypeDef result;

        if (!resource_load_target(&handle, target, &result))
        {
            if (target->Required)
            {
                return resource_fail(target->ResourceID,
                                     result.Stage,
                                     result.ComponentStatus);
            }

            resource_skip_optional(target, &result);
            continue;
        }

        if (target->Font != NULL)
        {
            target->Font->Data = target->DestinationStart;
            target->Font->Length = result.DataLength;
            target->Font->IsAvailable = true;
        }
    }

#if SERVICE_RESOURCE_LOG_ENABLE && SERVICE_RESOURCE_LOG_ENTRY_ENABLE
    (void)LOG_Printf(LOG_LEVEL_INFO, "RESOURCE",
                     "Fonts pkg=%s, px=12/14/16/18/20, bytes=%lu/%lu/%lu/%lu/%lu.",
                     package_version_text, (unsigned long)resource_font.Length,
                     (unsigned long)reader_fonts[0].Length, (unsigned long)reader_fonts[1].Length,
                     (unsigned long)reader_fonts[2].Length, (unsigned long)reader_fonts[3].Length);
#endif

    resource_diagnostics.IsReady = true;
    resource_diagnostics.FailedStage = SERVICE_RESOURCE_STAGE_NONE;
    resource_diagnostics.ComponentStatus = RESOURCE_PACK_OK;

#if SERVICE_RESOURCE_LOG_ENABLE && SERVICE_RESOURCE_LOG_TIMING_ENABLE
    elapsed_cycles = CortexM7CycleCounter_Read() - start_cycles;
    frequency_hz = CortexM7CycleCounter_GetFrequencyHz();
    if (frequency_hz != 0U)
    {
        uint64_t elapsed_us = (uint64_t)elapsed_cycles * 1000000ULL / frequency_hz;
        char elapsed_us_text[21] = "?";

        (void)resource_format_u64(elapsed_us,
                                  elapsed_us_text,
                                  sizeof(elapsed_us_text));

        (void)LOG_Printf(LOG_LEVEL_INFO,
                         "RESOURCE",
                         "Initialization time=%s us.",
                         elapsed_us_text);
    }
#endif

    return SERVICE_OK;
}

/**
 * @brief 查询当前四项必需启动资源是否全部可用；不反映可选 FONT。
 * @retval true 初始化已经完整成功。
 * @retval false 尚未初始化或初始化失败。
 */
bool Service_Resource_IsReady(void)
{
    return resource_diagnostics.IsReady;
}

/**
 * @brief 取得最近一次资源初始化结果快照。
 * @param diagnostics 接收状态、包身份和失败位置。
 * @retval SERVICE_OK 已返回快照。
 * @retval SERVICE_INVALID_PARAM 输出指针为空。
 */
Service_StatusTypeDef Service_Resource_GetDiagnostics(
    Service_ResourceDiagnosticsTypeDef *diagnostics)
{
    if (diagnostics == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }

    *diagnostics = resource_diagnostics;
    return SERVICE_OK;
}

/**
 * @brief 查询可选字体载荷是否可用及其在 SDRAM 中的位置。
 * @param[out] font 接收可用标志、载荷起点与长度；不可用时起点为 NULL、长度为 0。
 * @retval SERVICE_OK 已返回查询结果（可用与否见 IsAvailable）。
 * @retval SERVICE_INVALID_PARAM 输出指针为空。
 * @note  只发布 Resource Service 独占的 SDRAM 副本，不发布 NOR 指针或 Entry View；
 *        结果在 Service_Resource_Init() 之后不再变化，任务期可只读查询。
 */
Service_StatusTypeDef Service_Resource_GetFont(Service_ResourceFontTypeDef *font)
{
    if (font == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }

    *font = resource_font;
    return SERVICE_OK;
}

/**
 * @brief 按阅读字号查询已校验的 SDRAM 副本，启动后任务期只读，绝不访问映射窗口。
 * @param[in] pixels 14、16、18 或 20 px。
 * @param[out] font 不可用时 IsAvailable 为假，数据为空、长度为零。
 * @return 字号或输出无效时返回 SERVICE_INVALID_PARAM，正常查询返回 SERVICE_OK。
 */
Service_StatusTypeDef Service_Resource_GetReaderFont(uint8_t pixels, Service_ResourceFontTypeDef *font)
{
    if (font == NULL)
    {
        return SERVICE_INVALID_PARAM;
    }
    for (size_t i = 0U; i < sizeof(resource_targets) / sizeof(resource_targets[0]); ++i)
    {
        const Service_ResourceTargetTypeDef *target = &resource_targets[i];
        if ((target->Font != NULL) && (target->Font != &resource_font) && (target->FontPixels == pixels))
        {
            *font = *target->Font;
            return SERVICE_OK;
        }
    }
    *font = (Service_ResourceFontTypeDef){0};
    return SERVICE_INVALID_PARAM;
}
