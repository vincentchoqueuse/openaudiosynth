/* main.h (simulator) — what the screen application takes from CubeMX's main.h and the HAL, on the host: a clock
 * that the simulator advances, and the memory barriers, which do nothing here. */
#ifndef SIM_MAIN_H
#define SIM_MAIN_H

#include <stdint.h>

uint32_t HAL_GetTick(void);     /* milliseconds */
void HAL_Delay(uint32_t ms);    /* advances the clock */
#define __DMB() ((void)0)
#define __DSB() ((void)0)

#endif /* SIM_MAIN_H */
