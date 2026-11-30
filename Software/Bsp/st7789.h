#ifndef ST7789_H
#define ST7789_H

#include <stdint.h>

enum { ST7789_WIDTH = 320, ST7789_HEIGHT = 240 };

void st7789_init(void);
void st7789_set_backlight(uint8_t percent);

/** Send a rectangle of RGB565 pixels in high-byte-first order from DMA-accessible SRAM. */
void st7789_write_rect(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2,
                       const void *pixels);

#endif
