/* lcd.h - drawing for the pictures of the start and the shutdown
 *
 * The picture has one bit for a pixel, 1 is black. lcd_flush() sends it to the display.
 */
#ifndef LCD_H
#define LCD_H

#define LCD_W 178
#define LCD_H_PX 128

int lcd_open(void); /* 0 when there is a display; it is white then */
void lcd_close(void);
void lcd_clear(void);
void lcd_set_px(int x, int y, int on);
void lcd_fill_rect(int x, int y, int w, int h, int on);
void lcd_flush(void);

#endif
