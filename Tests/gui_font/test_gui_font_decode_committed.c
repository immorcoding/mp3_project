/**
 ******************************************************************************
 * @file    test_gui_font_decode_committed.c
 * @brief   用已入库的真实字体 bin 验证解码结果与独立参照一致。
 *
 * 期望值来自独立脚本对同一份 bin 的解析（按位串整体移位重排位图、按 font_spec 的精确语义建立码点表，
 * 不共用解码器的任何代码），脚本输出的字面量写在本文件；脚本未入库，口径见模块 README。
 ******************************************************************************
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "Components/resource_pack/resource_pack.h"
#include "Service/gui/font/gui_service_font_decoder.h"
#include "gui_font_test_support.h"

#define TEST_FONT_BIN_CAPACITY  (2U * 1024U * 1024U)
#define TEST_GUARD_BYTES        64U
#define TEST_GUARD_PATTERN      0xA5U

static uint8_t test_bin[TEST_FONT_BIN_CAPACITY];
static uint64_t test_region_storage[(2U * 1024U * 1024U) / 8U];

/**
 * @brief 把真实字体 bin 或独立样包读入测试缓冲。
 * @param[in] path 文件路径。
 * @return 文件长度。
 */
static uint32_t test_load_font_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    size_t length;

    assert(file != NULL);
    length = fread(test_bin, 1U, sizeof(test_bin), file);
    assert(feof(file) != 0);
    assert(fclose(file) == 0);
    return (uint32_t)length;
}

/**
 * @brief 把字形表按小端字段序列化后算 CRC，口径同独立脚本的 struct.pack('<HBBbbI')。
 * @param[in] dsc 解码得到的字体描述。
 * @param[in] glyph_count 字形数。
 * @return CRC-32。
 */
static uint32_t test_glyph_table_crc(const lv_font_fmt_txt_dsc_t *dsc, uint32_t glyph_count)
{
    uint32_t crc = 0U;

    for (uint32_t index = 0U; index < glyph_count; index++)
    {
        uint8_t packed[10];

        gft_put_u16(packed, (uint16_t)dsc->glyph_dsc[index].adv_w);
        packed[2] = dsc->glyph_dsc[index].box_w;
        packed[3] = dsc->glyph_dsc[index].box_h;
        packed[4] = (uint8_t)dsc->glyph_dsc[index].ofs_x;
        packed[5] = (uint8_t)dsc->glyph_dsc[index].ofs_y;
        gft_put_u32(packed + 6U, dsc->glyph_dsc[index].bitmap_index);
        crc = gft_crc32_update(crc, packed, sizeof(packed));
    }

    return crc;
}

/**
 * @brief 比较某个码点的字形：编号、字形头与位图前 exact_length 字节。
 * @param[in] font 解码得到的字体。
 * @param[in] letter 码点。
 * @param[in] glyph_id 期望字形编号。
 * @param[in] adv 期望前进宽度（12.4）。
 * @param[in] box_w 期望盒宽。
 * @param[in] box_h 期望盒高。
 * @param[in] ofs_x 期望 x 偏移。
 * @param[in] ofs_y 期望 y 偏移。
 * @param[in] bitmap_index 期望位图索引。
 * @param[in] bitmap 期望位图字节。
 * @param[in] bitmap_length 期望位图比较长度。
 */
static void test_expect_glyph(
    const lv_font_t *font,
    uint32_t letter,
    uint32_t glyph_id,
    uint32_t adv,
    uint8_t box_w,
    uint8_t box_h,
    int8_t ofs_x,
    int8_t ofs_y,
    uint32_t bitmap_index,
    const uint8_t *bitmap,
    size_t bitmap_length)
{
    const lv_font_fmt_txt_dsc_t *dsc = (const lv_font_fmt_txt_dsc_t *)font->dsc;
    const lv_font_fmt_txt_glyph_dsc_t *glyph;

    assert(gft_glyph_id(font, letter) == glyph_id);
    glyph = &dsc->glyph_dsc[glyph_id];
    assert(glyph->adv_w == adv);
    assert(glyph->box_w == box_w);
    assert(glyph->box_h == box_h);
    assert(glyph->ofs_x == ofs_x);
    assert(glyph->ofs_y == ofs_y);
    assert(glyph->bitmap_index == bitmap_index);
    assert(memcmp(dsc->glyph_bitmap + bitmap_index, bitmap, bitmap_length) == 0);
}

/**
 * @brief 解码真实字体：规模、整表校验和、抽样字形与字距与独立参照一致，且恰好够用的输出区不被写穿。
 */
static void test_committed_font_decodes_to_reference_tables(void)
{
    /* 'A'、'中'、'，' 的位图前 exact 字节（4 bpp，盒子面积 * 4 / 8 向上取整）。 */
    static const uint8_t bitmap_a[] = {
        0x00U, 0x2FU, 0x60U, 0x00U, 0x00U, 0x79U, 0xC0U, 0x00U, 0x00U, 0xC1U, 0xD1U, 0x00U,
        0x02U, 0xC0U, 0x86U, 0x00U, 0x07U, 0x70U, 0x3CU, 0x00U, 0x0CU, 0xEEU, 0xEFU, 0x10U,
        0x2DU, 0x00U, 0x09U, 0x60U, 0x79U, 0x00U, 0x05U, 0xC0U, 0xC4U, 0x00U, 0x01U, 0xF1U};
    static const uint8_t bitmap_zhong[] = {
        0x00U, 0x00U, 0xC2U, 0x00U, 0x00U, 0x00U, 0x00U, 0xC2U, 0x00U, 0x00U, 0xDDU, 0xDDU, 0xFEU, 0xDDU,
        0xE4U, 0xE0U, 0x00U, 0xC2U, 0x00U, 0xA4U, 0xE0U, 0x00U, 0xC2U, 0x00U, 0xA4U, 0xE0U, 0x00U, 0xC2U,
        0x00U, 0xA4U, 0xEEU, 0xEEU, 0xFEU, 0xEEU, 0xF4U, 0xA0U, 0x00U, 0xC2U, 0x00U, 0x73U, 0x00U, 0x00U,
        0xC2U, 0x00U, 0x00U, 0x00U, 0x00U, 0xC2U, 0x00U, 0x00U, 0x00U, 0x00U, 0xC2U, 0x00U, 0x00U};
    /* '®'、'é'、'–'、'™' 的位图前 exact 字节。 */
    static const uint8_t bitmap_registered[] = {0x04U, 0x88U, 0x10U, 0x38U, 0x96U, 0x90U, 0x82U, 0x69U, 0x44U, 0x82U, 0xA9U, 0x44U};
    static const uint8_t bitmap_eacute[] = {0x00U, 0x00U, 0x92U, 0x00U, 0x00U, 0x7BU, 0x00U, 0x00U, 0x0AU, 0x00U, 0x00U, 0x00U};
    static const uint8_t bitmap_endash[] = {0x5CU, 0xCCU, 0xCAU};
    static const uint8_t bitmap_trademark[] = {0x00U, 0x00U, 0x00U, 0x00U, 0xADU, 0xB5U, 0xD4U, 0x2FU, 0x09U, 0x20U, 0xA9U, 0x8CU};
    static const uint8_t bitmap_comma[] = {0x09U, 0x70U, 0xAEU, 0x02U, 0xB2U, 0xB2U, 0x00U, 0x00U};
    Service_GUI_FontDecodeInfoTypeDef info;
    lv_font_t font;
    const lv_font_fmt_txt_dsc_t *dsc;
    uint8_t *region = (uint8_t *)test_region_storage;
    uint32_t length = test_load_font_file(TEST_FONT_BIN_PATH);
    uint32_t lookup_crc = 0U;

    assert(service_gui_font_decode_measure(test_bin, length, &info) == SERVICE_GUI_FONT_DECODE_OK);
    assert(info.GlyphCount == 7620U); /* 7619 个字符加索引 0 的 notdef。 */
    assert(info.CmapCount == 56U);
    assert(info.BitmapBytes == 520360U);
    assert(info.KernPairCount == 7252U);
    {
        /* 规模下限由各表的原始字节数相加：描述头、56 个 cmap 条目、列表 17494 B（见 README 的口径；FORMAT0 空位不入列表）、
         * 7620 个字形描述、位图、kern（7252 对 * 4 B 的编号加 7252 B 的值）；每一块按 8 B 取整，余量不超过 9 块 * 7 B。 */
        uint32_t lower = (uint32_t)(sizeof(lv_font_fmt_txt_dsc_t) + (56U * sizeof(lv_font_fmt_txt_cmap_t)) + 17494U +
                                    (7620U * sizeof(lv_font_fmt_txt_glyph_dsc_t)) + 520360U +
                                    sizeof(lv_font_fmt_txt_kern_pair_t) + (7252U * 4U) + 7252U);

        assert(info.RegionSize >= lower);
        assert(info.RegionSize <= (lower + 63U));
    }
    printf("gui_font committed font: region = %u B\n", (unsigned)info.RegionSize);

    memset(region, TEST_GUARD_PATTERN, info.RegionSize + TEST_GUARD_BYTES);
    assert(service_gui_font_decode_build(test_bin, length, region, info.RegionSize, &font, NULL) ==
           SERVICE_GUI_FONT_DECODE_OK);
    for (uint32_t index = 0U; index < TEST_GUARD_BYTES; index++)
    {
        assert(region[info.RegionSize + index] == TEST_GUARD_PATTERN);
    }

    dsc = (const lv_font_fmt_txt_dsc_t *)font.dsc;
    assert(font.line_height == 16);
    assert(font.base_line == 3);
    assert(dsc->bpp == 4U);
    assert(dsc->kern_scale == 16U);
    assert(dsc->kern_classes == 0U);
    assert(dsc->cmap_num == 56U);

    /* 整表：字形表与重排后的位图总量与独立脚本逐字节一致。 */
    assert(test_glyph_table_crc(dsc, info.GlyphCount) == 0x0D69557BU);
    assert(gft_crc32(dsc->glyph_bitmap, info.BitmapBytes) == 0xD315CDB7U);

    /* 整个基本平面的码点表：能查到字形的码点恰为生成脚本的字集（GB2312 区位字符加 ASCII，共 7619 个），FORMAT0 空位落空；
     * 期望 CRC 来自独立脚本（按 bin 逐子表建表并与字集逐一核对）；查找用 LVGL 的写法（含 rcp == range_length）。 */
    for (uint32_t letter = 0U; letter < 0x10000U; letter++)
    {
        uint8_t packed[2];

        gft_put_u16(packed, (uint16_t)gft_glyph_id(&font, letter));
        lookup_crc = gft_crc32_update(lookup_crc, packed, sizeof(packed));
    }
    assert(lookup_crc == 0x95C092FBU);

    /* 抽样：ASCII、希腊字母、假名、汉字、全角符号。 */
    assert(gft_glyph_id(&font, 0x20U) == 1U);
    test_expect_glyph(&font, 0x41U, 34U, 117U, 8U, 9U, 0, 0, 796U, bitmap_a, sizeof(bitmap_a));
    test_expect_glyph(&font, 0x56U, 55U, 110U, 7U, 9U, 0, 0, 1482U, bitmap_a, 0U);
    test_expect_glyph(&font, 0x3A9U, 231U, 146U, 9U, 9U, 0, 0, 7034U, bitmap_a, 0U);
    test_expect_glyph(&font, 0x3042U, 543U, 192U, 10U, 12U, 1, -1, 20522U, bitmap_a, 0U);
    test_expect_glyph(&font, 0x4E2DU, 791U, 192U, 10U, 11U, 1, -1, 34694U, bitmap_zhong, sizeof(bitmap_zhong));
    test_expect_glyph(&font, 0x6674U, 3138U, 192U, 11U, 11U, 1, -1, 199765U, bitmap_a, 0U);
    test_expect_glyph(&font, 0xFF0CU, 7533U, 192U, 3U, 5U, 1, -2, 517356U, bitmap_comma, sizeof(bitmap_comma));
    test_expect_glyph(&font, 0xFFE5U, 7619U, 192U, 8U, 9U, 2, 0, 520320U, bitmap_a, 0U);

    /* 西文扩展字符的字形头与位图（独立脚本对同一份 bin 的解析）。 */
    test_expect_glyph(&font, 0xAEU, 110U, 91U, 6U, 6U, 0, 4, 2809U, bitmap_registered, sizeof(bitmap_registered));
    test_expect_glyph(&font, 0xE9U, 169U, 106U, 7U, 11U, 0, 0, 4952U, bitmap_eacute, sizeof(bitmap_eacute));
    test_expect_glyph(&font, 0x2013U, 322U, 103U, 6U, 1U, 0, 3, 10070U, bitmap_endash, sizeof(bitmap_endash));
    test_expect_glyph(&font, 0x2122U, 336U, 137U, 8U, 6U, 0, 4, 10398U, bitmap_trademark, sizeof(bitmap_trademark));
    /* 西文扩展字符：Latin-1 补充区 U+00A0–U+00FF 全部 96 个码点与 U+2013、U+2122 都能查到字形；
     * latin1_glyph_ids 是独立脚本逐子表解析同一份 bin 得到的字形编号，下标为 码点 - 0xA0。 */
    static const uint16_t latin1_glyph_ids[96] = {
        96U, 97U, 98U, 99U, 100U, 101U, 102U, 103U, 104U, 105U, 106U, 107U,
        108U, 109U, 110U, 111U, 112U, 113U, 114U, 115U, 116U, 117U, 118U, 119U,
        120U, 121U, 122U, 123U, 124U, 125U, 126U, 127U, 128U, 129U, 130U, 131U,
        132U, 133U, 134U, 135U, 136U, 137U, 138U, 139U, 140U, 141U, 142U, 143U,
        144U, 145U, 146U, 147U, 148U, 149U, 150U, 151U, 152U, 153U, 154U, 155U,
        156U, 157U, 158U, 159U, 160U, 161U, 162U, 163U, 164U, 165U, 166U, 167U,
        168U, 169U, 170U, 171U, 172U, 173U, 174U, 175U, 176U, 177U, 178U, 179U,
        180U, 181U, 182U, 183U, 184U, 185U, 186U, 187U, 188U, 189U, 190U, 191U};
    for (uint32_t letter = 0xA0U; letter <= 0xFFU; letter++)
    {
        assert(gft_glyph_id(&font, letter) == latin1_glyph_ids[letter - 0xA0U]);
    }
    assert(gft_glyph_id(&font, 0x2013U) == 322U);
    assert(gft_glyph_id(&font, 0x2122U) == 336U);
    /* 字集外的相邻码点落空：C1 控制字符末位、Latin Extended-A 首位、U+2013 与 U+2122 的前一个码点。 */
    assert(gft_glyph_id(&font, 0x9FU) == 0U);
    assert(gft_glyph_id(&font, 0x100U) == 0U);
    assert(gft_glyph_id(&font, 0x2012U) == 0U);
    assert(gft_glyph_id(&font, 0x2121U) == 0U);

    /* 不在字集中的码点：DEL 紧随 ASCII 范围，U+FFE6 紧随最后一个范围，U+9F9C 是字集外的汉字；全部得到 0 而非邻近字形。 */
    assert(gft_glyph_id(&font, 0x7FU) == 0U);
    assert(gft_glyph_id(&font, 0xFFE6U) == 0U);
    assert(gft_glyph_id(&font, 0x9F9CU) == 0U);
    assert(gft_glyph_id(&font, 0x10000U) == 0U);

    /*
     * FORMAT0 子表内部的空位：U+951D–U+957F 是一张带空位的 FORMAT0_FULL 子表，镕（U+9555）等 21 个
     * 码点不在 GB2312，bin 里它们的偏移与范围首字锝（U+951D）一样是 0。它们必须得到 0（占位框），
     * 而不是锝的字形；锝本身仍可查到。
     */
    assert(gft_glyph_id(&font, 0x9555U) == 0U);
    assert(gft_glyph_id(&font, 0x9520U) == 0U);
    assert(gft_glyph_id(&font, 0x957EU) == 0U);
    assert(gft_glyph_id(&font, 0x951DU) != 0U);
    {
        lv_font_glyph_dsc_t glyph;

        assert(!lv_font_get_glyph_dsc(&font, &glyph, 0x9555U, 0U));
        assert(glyph.is_placeholder && (glyph.box_w > 0U));
    }

    /* kern：独立脚本对 (A,V)、(A,A) 的字距对。 */
    assert(gft_kern_value(&font, 34U, 55U, info.GlyphCount) == -3);
    assert(gft_kern_value(&font, 34U, 34U, info.GlyphCount) == -1);
}

/**
 * @brief 解码完整 20 px 字库，用真实 LVGL 读取位图索引高于 1 MiB 的中文字形。
 * @param[in] bin 字体 bin 首地址。
 * @param[in] length 字体 bin 长度。
 */
static void test_reading_font_decodes_large_glyphs(const uint8_t *bin, uint32_t length)
{
    Service_GUI_FontDecodeInfoTypeDef info;
    lv_font_t font;
    lv_font_glyph_dsc_t glyph;
    const uint8_t *bitmap;
    uint8_t *region = (uint8_t *)test_region_storage;

    assert(length == 1450880U);
    assert(service_gui_font_decode_measure(bin, length, &info) == SERVICE_GUI_FONT_DECODE_OK);
    assert(info.GlyphCount == 7620U);
    assert(info.BitmapBytes == 1340104U);
    assert(info.RegionSize + TEST_GUARD_BYTES <= sizeof(test_region_storage));

    memset(region, TEST_GUARD_PATTERN, info.RegionSize + TEST_GUARD_BYTES);
    assert(service_gui_font_decode_build(bin, length, region, info.RegionSize - 1U, &font, NULL) ==
           SERVICE_GUI_FONT_DECODE_OUTPUT_TOO_SMALL);
    assert(region[0] == TEST_GUARD_PATTERN);
    assert(service_gui_font_decode_build(bin, length, region, info.RegionSize, &font, NULL) ==
           SERVICE_GUI_FONT_DECODE_OK);
    for (uint32_t index = 0U; index < TEST_GUARD_BYTES; index++)
    {
        assert(region[info.RegionSize + index] == TEST_GUARD_PATTERN);
    }

    /* 独立解析原 bin 得到：龙（U+9F99）的位图始于 1330772 B，20×19 px @ 4 bpp，共 190 B。 */
    assert(lv_font_get_glyph_dsc(&font, &glyph, 0x9F99U, 0U));
    assert((glyph.box_w == 20U) && (glyph.box_h == 19U) && (glyph.bpp == 4U));
    bitmap = lv_font_get_glyph_bitmap(&font, 0x9F99U);
    assert(bitmap != NULL);
    assert(gft_crc32(bitmap, 190U) == 0x3E3C4966U);
    printf("gui_font 20 px: bin = %u B, bitmap = %u B, region = %u B\n",
           (unsigned)length, (unsigned)info.BitmapBytes, (unsigned)info.RegionSize);
}

/**
 * @brief 用固件的 RPKC1 入口核对独立样包，再把已校验的载荷交给 GUI 解码。
 * @param[in] path 样包路径。
 */
static void test_reading_font_package(const char *path)
{
    uint32_t length = test_load_font_file(path);
    ResourcePack_HandleTypeDef handle;
    ResourcePack_EntryTypeDef entry;
    ResourcePack_EntryViewTypeDef view;
    ResourcePack_FontMetadataTypeDef metadata;

    assert(ResourcePack_Open(test_bin, length, &handle) == RESOURCE_PACK_OK);
    assert(ResourcePack_FindEntry(&handle, 1U, &entry) == RESOURCE_PACK_OK);
    assert(ResourcePack_GetEntryView(&handle, &entry, &view) == RESOURCE_PACK_OK);
    assert(ResourcePack_DecodeFontMetadata(&entry, &view, &metadata) == RESOURCE_PACK_OK);
    assert((metadata.NominalPixelHeight == 20U) && (metadata.GlyphCount == 7620U));
    assert(ResourcePack_VerifyBuffer(view.Data, view.DataLength, entry.DataCRC32) == RESOURCE_PACK_OK);

    test_bin[entry.DataOffset] ^= 1U;
    assert(ResourcePack_VerifyBuffer(view.Data, view.DataLength, entry.DataCRC32) == RESOURCE_PACK_CRC_ERROR);
    test_bin[entry.DataOffset] ^= 1U;

    test_reading_font_decodes_large_glyphs(view.Data, view.DataLength);
}

/**
 * @brief 运行真实字体解码测试，可指定经打包器生成的 20 px 样包。
 * @param[in] argc 参数数。
 * @param[in] argv 可选样包路径。
 * @return 成功时返回 0。
 */
int main(int argc, char *argv[])
{
    assert(argc <= 2);
    test_committed_font_decodes_to_reference_tables();
    if (argc == 2)
    {
        test_reading_font_package(argv[1]);
    }
    else
    {
        uint32_t length = test_load_font_file(TEST_READING_FONT_BIN_PATH);

        test_reading_font_decodes_large_glyphs(test_bin, length);
    }

    puts("gui_font_decode_committed_tests: all tests passed");
    return 0;
}
