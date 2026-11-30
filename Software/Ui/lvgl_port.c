#include "lvgl_port.h"
#include "lvgl.h"
#include "st7789.h"

enum { DRAW_BUFFER_ROWS = 20 };

static lv_color_t pixels[ST7789_WIDTH * DRAW_BUFFER_ROWS];
static lv_disp_draw_buf_t draw_buffer;
static lv_disp_drv_t display;

static void flush_display(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *data)
{
    st7789_write_rect((uint16_t)area->x1, (uint16_t)area->y1,
                      (uint16_t)area->x2, (uint16_t)area->y2, data);
    lv_disp_flush_ready(driver);
}

void lvgl_port_init(void)
{
    lv_init();
    lv_disp_draw_buf_init(&draw_buffer, pixels, NULL, sizeof(pixels) / sizeof(pixels[0]));

    lv_disp_drv_init(&display);
    display.hor_res = ST7789_WIDTH;
    display.ver_res = ST7789_HEIGHT;
    display.draw_buf = &draw_buffer;
    display.flush_cb = flush_display;
    lv_disp_drv_register(&display);
}
