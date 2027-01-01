/**
 * @file gui_service_book_cover.c
 * @brief 书名决定封面插画。只绘制 LVGL 要求重画的封面，整架不缓存位图。
 */
#include "Service/gui/main/books/gui_service_books.h"
#include "Service/gui/theme/gui_service_theme_style.h"
#include "Service/gui/gui_service_config.h"

_Static_assert(SERVICE_GUI_BOOKS_WIDTH == 64 && SERVICE_GUI_BOOKS_HEIGHT == 88,
               "Illustration coordinates assume 64 x 88 covers");

static uint32_t cover_seeds[SERVICE_GUI_BOOKS_MAX + 1U];

/**
 * @brief 重新绑定架内封面，按 UTF-8 主名与小写扩展名计算 FNV-1a，与排序和目录无关。
 * @param[in,out] cover 手写视图中的封面。
 * @param[in] index 书架下标。
 * @param[in] title 已去除扩展名的完整书名。
 */
void service_gui_book_cover_apply(lv_obj_t *cover, uint16_t index, const char *title)
{
    uint32_t seed = 2166136261U;
    const char *parts[] = {title, ".txt"};
    for (uint32_t i = 0U; i < (sizeof(parts) / sizeof(parts[0])); ++i)
    {
        for (const char *p = parts[i]; *p != 0; ++p)
        {
            seed = (seed ^ (uint8_t)*p) * 16777619U;
        }
    }
    lv_obj_remove_style(cover, &service_gui_theme_cover(cover_seeds[index])->style, LV_PART_MAIN);
    cover_seeds[index] = seed;
    lv_obj_add_style(cover, &service_gui_theme_cover(seed)->style, LV_PART_MAIN);
    lv_obj_invalidate(cover);
}

/** @brief 插画图元均用封面局部像素坐标。圆用前三项表示圆心和半径，其余按顶点对排列。 */
typedef struct
{
    uint8_t shape;
    uint8_t color;
    uint8_t coords[10];
} Service_GUI_CoverMarkTypeDef;

enum
{
    COVER_END, COVER_DISK, COVER_LINE, COVER_STROKE, COVER_TRIANGLE, COVER_QUAD, COVER_PENTAGON
};

enum
{
    COVER_PAPER, COVER_INK, COVER_SUN, COVER_MID, COVER_DEEP
};

static const Service_GUI_CoverMarkTypeDef arch[] = {
    {COVER_DISK, COVER_SUN, {35, 63, 15}},
    {COVER_PENTAGON, COVER_MID, {0, 78, 35, 58, 64, 78, 64, 88, 0, 88}},
    {COVER_STROKE, COVER_DEEP, {13, 88, 13, 58}},
    {COVER_STROKE, COVER_DEEP, {13, 58, 34, 40}},
    {COVER_STROKE, COVER_DEEP, {34, 40, 55, 58}},
    {COVER_STROKE, COVER_DEEP, {55, 58, 55, 88}},
    {COVER_STROKE, COVER_DEEP, {18, 88, 18, 60}},
    {COVER_STROKE, COVER_DEEP, {18, 60, 34, 46}},
    {COVER_STROKE, COVER_DEEP, {34, 46, 50, 60}},
    {COVER_STROKE, COVER_DEEP, {50, 60, 50, 88}},
    {COVER_STROKE, COVER_DEEP, {23, 88, 23, 63}},
    {COVER_STROKE, COVER_DEEP, {23, 63, 34, 53}},
    {COVER_STROKE, COVER_DEEP, {34, 53, 45, 63}},
    {COVER_STROKE, COVER_DEEP, {45, 63, 45, 88}},
    {COVER_DISK, COVER_DEEP, {34, 72, 5}},
    {COVER_QUAD, COVER_DEEP, {29, 72, 39, 72, 39, 88, 29, 88}},
    {COVER_END}
};

static const Service_GUI_CoverMarkTypeDef sail[] = {
    {COVER_DISK, COVER_SUN, {43, 55, 10}},
    {COVER_PENTAGON, COVER_MID, {0, 66, 26, 58, 46, 64, 46, 80, 0, 80}},
    {COVER_QUAD, COVER_MID, {43, 64, 64, 55, 64, 80, 43, 80}},
    {COVER_QUAD, COVER_DEEP, {0, 70, 64, 65, 64, 88, 0, 88}},
    {COVER_LINE, COVER_PAPER, {8, 77, 46, 77}},
    {COVER_LINE, COVER_PAPER, {23, 80, 59, 80}},
    {COVER_LINE, COVER_PAPER, {42, 73, 60, 73}},
    {COVER_TRIANGLE, COVER_PAPER, {17, 67, 26, 48, 26, 67}},
    {COVER_TRIANGLE, COVER_PAPER, {28, 53, 34, 67, 28, 67}},
    {COVER_QUAD, COVER_PAPER, {15, 69, 37, 69, 32, 73, 20, 73}},
    {COVER_END}
};

static const Service_GUI_CoverMarkTypeDef beacon[] = {
    {COVER_DISK, COVER_SUN, {25, 56, 12}},
    {COVER_PENTAGON, COVER_MID, {0, 65, 16, 61, 40, 66, 40, 84, 0, 84}},
    {COVER_QUAD, COVER_MID, {37, 66, 64, 61, 64, 84, 37, 84}},
    {COVER_QUAD, COVER_DEEP, {0, 76, 64, 72, 64, 88, 0, 88}},
    {COVER_QUAD, COVER_DEEP, {18, 76, 64, 64, 64, 83, 18, 83}},
    {COVER_QUAD, COVER_PAPER, {42, 71, 44, 50, 49, 50, 51, 69}},
    {COVER_PENTAGON, COVER_DEEP, {41, 51, 41, 49, 46, 45, 52, 49, 52, 51}},
    {COVER_STROKE, COVER_DEEP, {42, 57, 50, 57}},
    {COVER_STROKE, COVER_DEEP, {43, 62, 50, 62}},
    {COVER_LINE, COVER_SUN, {13, 69, 31, 69}},
    {COVER_LINE, COVER_SUN, {18, 72, 26, 72}},
    {COVER_LINE, COVER_SUN, {29, 79, 47, 79}},
    {COVER_LINE, COVER_SUN, {19, 82, 41, 82}},
    {COVER_END}
};

static const Service_GUI_CoverMarkTypeDef train[] = {
    {COVER_DISK, COVER_SUN, {44, 55, 12}},
    {COVER_PENTAGON, COVER_MID, {0, 69, 17, 49, 39, 64, 39, 78, 0, 78}},
    {COVER_PENTAGON, COVER_MID, {32, 63, 51, 59, 64, 67, 64, 78, 32, 78}},
    {COVER_QUAD, COVER_DEEP, {0, 74, 64, 66, 64, 88, 0, 88}},
    {COVER_STROKE, COVER_DEEP, {0, 62, 64, 62}},
    {COVER_STROKE, COVER_DEEP, {13, 63, 13, 76}},
    {COVER_STROKE, COVER_DEEP, {29, 63, 29, 75}},
    {COVER_STROKE, COVER_DEEP, {46, 63, 46, 74}},
    {COVER_STROKE, COVER_DEEP, {60, 63, 60, 73}},
    {COVER_QUAD, COVER_DEEP, {13, 61, 13, 54, 43, 54, 50, 61}},
    {COVER_STROKE, COVER_PAPER, {16, 57, 21, 57}},
    {COVER_STROKE, COVER_PAPER, {24, 57, 29, 57}},
    {COVER_STROKE, COVER_PAPER, {32, 57, 37, 57}},
    {COVER_STROKE, COVER_PAPER, {40, 57, 44, 57}},
    {COVER_END}
};

static const Service_GUI_CoverMarkTypeDef leaves[] = {
    {COVER_DISK, COVER_SUN, {34, 61, 15}},
    {COVER_STROKE, COVER_DEEP, {8, 88, 54, 43}},
    {COVER_STROKE, COVER_DEEP, {27, 88, 61, 55}},
    {COVER_STROKE, COVER_DEEP, {46, 88, 64, 72}},
    {COVER_PENTAGON, COVER_MID, {12, 81, 13, 68, 20, 62, 31, 61, 28, 74}},
    {COVER_PENTAGON, COVER_MID, {39, 75, 45, 61, 52, 55, 61, 52, 57, 68}},
    {COVER_PENTAGON, COVER_MID, {21, 86, 35, 77, 43, 78, 51, 82, 37, 88}},
    {COVER_END}
};

static const Service_GUI_CoverMarkTypeDef planet[] = {
    {COVER_DISK, COVER_MID, {34, 64, 17}},
    {COVER_DISK, COVER_SUN, {30, 59, 14}},
    {COVER_STROKE, COVER_DEEP, {6, 76, 11, 69}},
    {COVER_STROKE, COVER_DEEP, {11, 69, 26, 60}},
    {COVER_STROKE, COVER_DEEP, {26, 60, 44, 53}},
    {COVER_STROKE, COVER_DEEP, {44, 53, 58, 50}},
    {COVER_STROKE, COVER_DEEP, {58, 50, 62, 52}},
    {COVER_STROKE, COVER_DEEP, {62, 52, 57, 59}},
    {COVER_STROKE, COVER_DEEP, {57, 59, 42, 68}},
    {COVER_STROKE, COVER_DEEP, {42, 68, 24, 75}},
    {COVER_STROKE, COVER_DEEP, {24, 75, 10, 78}},
    {COVER_STROKE, COVER_DEEP, {10, 78, 6, 76}},
    {COVER_DISK, COVER_INK, {53, 43, 2}},
    {COVER_DISK, COVER_INK, {15, 49, 1}},
    {COVER_DISK, COVER_INK, {48, 78, 2}},
    {COVER_LINE, COVER_INK, {10, 57, 16, 57}},
    {COVER_LINE, COVER_INK, {13, 54, 13, 60}},
    {COVER_LINE, COVER_INK, {53, 68, 59, 68}},
    {COVER_LINE, COVER_INK, {56, 65, 56, 71}},
    {COVER_END}
};

static const Service_GUI_CoverMarkTypeDef bay[] = {
    {COVER_DISK, COVER_SUN, {41, 55, 13}},
    {COVER_PENTAGON, COVER_MID, {0, 74, 17, 59, 35, 63, 35, 82, 0, 82}},
    {COVER_QUAD, COVER_MID, {32, 63, 64, 54, 64, 82, 32, 82}},
    {COVER_PENTAGON, COVER_DEEP, {0, 77, 22, 68, 42, 72, 42, 88, 0, 88}},
    {COVER_QUAD, COVER_DEEP, {39, 72, 64, 63, 64, 88, 39, 88}},
    {COVER_LINE, COVER_PAPER, {8, 79, 30, 79}},
    {COVER_LINE, COVER_PAPER, {37, 82, 58, 82}},
    {COVER_LINE, COVER_PAPER, {24, 85, 48, 85}},
    {COVER_LINE, COVER_INK, {12, 50, 17, 53}},
    {COVER_LINE, COVER_INK, {17, 53, 21, 50}},
    {COVER_LINE, COVER_INK, {20, 45, 23, 47}},
    {COVER_LINE, COVER_INK, {23, 47, 27, 45}},
    {COVER_END}
};

static const Service_GUI_CoverMarkTypeDef mountains[] = {
    {COVER_DISK, COVER_SUN, {46, 55, 11}},
    {COVER_PENTAGON, COVER_MID, {0, 75, 23, 48, 43, 71, 43, 88, 0, 88}},
    {COVER_PENTAGON, COVER_MID, {28, 69, 46, 53, 64, 75, 64, 88, 28, 88}},
    {COVER_QUAD, COVER_DEEP, {0, 88, 27, 62, 50, 79, 50, 88}},
    {COVER_PENTAGON, COVER_DEEP, {24, 84, 55, 57, 64, 70, 64, 88, 24, 88}},
    {COVER_TRIANGLE, COVER_PAPER, {15, 58, 23, 48, 29, 55}},
    {COVER_TRIANGLE, COVER_PAPER, {20, 54, 25, 53, 22, 58}},
    {COVER_LINE, COVER_SUN, {31, 88, 45, 78}},
    {COVER_LINE, COVER_SUN, {45, 78, 39, 75}},
    {COVER_LINE, COVER_SUN, {39, 75, 48, 70}},
    {COVER_END}
};

/**
 * @brief 常规封面和卡片缩略图共用同一组插画坐标，按目标边长取最近像素。
 * @param[in] value 原始像素坐标。
 * @param[in] span 目标宽或高。
 * @param[in] base 原封面对应边长。
 * @return 缩放后的局部坐标。
 */
static lv_coord_t cover_scale(int value, int span, int base)
{
    return (lv_coord_t)((value * span + base / 2) / base);
}

/**
 * @brief 在 LVGL 当前裁剪区域绘制下半页插画与装订线，使用封面的圆角遮罩。
 * @param[in] event 已绘制纸面、尚未绘制标题的 DRAW_MAIN 事件。
 * @param[in] index 当前架内下标。
 */
void service_gui_book_cover_draw(lv_event_t *event, uint16_t index)
{
    static const Service_GUI_CoverMarkTypeDef *const patterns[] = {
        arch, sail, beacon, train, leaves, planet, bay, mountains
    };
    uint32_t seed = cover_seeds[index];
    const Service_GUI_ThemeCoverTypeDef *palette = service_gui_theme_cover(seed);
    const lv_color_t colors[] = {palette->paper, palette->ink, palette->sun, palette->mid, palette->deep};
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(event);
    lv_area_t box;
    lv_obj_get_coords(lv_event_get_target(event), &box);
    const int width = lv_area_get_width(&box);
    const int height = lv_area_get_height(&box);
    lv_draw_rect_dsc_t fill;
    lv_draw_rect_dsc_init(&fill);
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    const Service_GUI_CoverMarkTypeDef *mark = patterns[(seed >> 7) % (sizeof(patterns) / sizeof(patterns[0]))];
    for (; mark->shape != COVER_END; ++mark)
    {
        const uint8_t *p = mark->coords;
        uint8_t scaled[10];
        if (width != SERVICE_GUI_BOOKS_WIDTH)
        {
            for (unsigned i = 0; i < sizeof(scaled); i += 2U)
            {
                scaled[i] = cover_scale(p[i], width, SERVICE_GUI_BOOKS_WIDTH);
                scaled[i + 1U] = cover_scale(p[i + 1U], height, SERVICE_GUI_BOOKS_HEIGHT);
            }
            p = scaled;
        }
        lv_coord_t x = box.x1 + p[0];
        lv_coord_t y = box.y1 + p[1];
        fill.bg_color = colors[mark->color];
        if (mark->shape == COVER_DISK)
        {
            lv_area_t disk = {x - p[2], y - p[2], x + p[2] - 1, y + p[2] - 1};
            fill.radius = LV_RADIUS_CIRCLE;
            lv_draw_rect(ctx, &fill, &disk);
        }
        else if ((mark->shape == COVER_LINE) || (mark->shape == COVER_STROKE))
        {
            lv_point_t from = {x, y};
            lv_point_t to = {box.x1 + p[2], box.y1 + p[3]};
            line.color = fill.bg_color;
            line.width = (mark->shape == COVER_LINE) ? 1 : 2;
            lv_draw_line(ctx, &line, &from, &to);
        }
        else
        {
            lv_point_t points[5];
            uint16_t count = mark->shape - COVER_TRIANGLE + 3;
            for (uint16_t j = 0U; j < count; ++j)
            {
                points[j].x = box.x1 + p[j * 2U];
                points[j].y = box.y1 + p[j * 2U + 1U];
            }
            fill.radius = 0;
            lv_draw_polygon(ctx, &fill, points, count);
        }
    }

    line.width = 1;
    line.color = palette->ink;
    lv_coord_t rule_y = box.y1 + cover_scale(38, height, SERVICE_GUI_BOOKS_HEIGHT);
    lv_point_t from = {box.x1 + cover_scale(27, width, SERVICE_GUI_BOOKS_WIDTH), rule_y};
    lv_point_t to = {box.x1 + cover_scale(41, width, SERVICE_GUI_BOOKS_WIDTH), rule_y};
    lv_draw_line(ctx, &line, &from, &to);
    from = (lv_point_t){box.x1 + 3, box.y1};
    to = (lv_point_t){box.x1 + 3, box.y2 + 1};
    line.color = lv_color_black();
    line.opa = 48;
    line.width = 2;
    lv_draw_line(ctx, &line, &from, &to);
    from.x += 2;
    to.x += 2;
    line.color = lv_color_white();
    line.opa = 65;
    line.width = 1;
    lv_draw_line(ctx, &line, &from, &to);
}
