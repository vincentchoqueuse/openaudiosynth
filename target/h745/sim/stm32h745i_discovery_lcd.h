/* stm32h745i_discovery_lcd.h (simulator) — the display of the board support package, on the host: the two frames
 * live in the simulator's memory. */
#ifndef SIM_LCD_H
#define SIM_LCD_H

#include <stdint.h>

#define BSP_ERROR_NONE 0
#define LCD_ORIENTATION_LANDSCAPE 0
#define LCD_PIXEL_FORMAT_RGB565 0

extern uint16_t sim_frames[2][480 * 272];
#define LCD_LAYER_0_ADDRESS ((uintptr_t)sim_frames)

int32_t BSP_LCD_InitEx(uint32_t instance, uint32_t orientation, uint32_t format, uint32_t width, uint32_t height);
void sim_show(const uint16_t *frame); /* the frame the application presents (gfx_present) */

#endif /* SIM_LCD_H */
