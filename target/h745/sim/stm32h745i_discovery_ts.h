/* stm32h745i_discovery_ts.h (simulator) — the touch panel of the board support package, on the host: the simulator
 * says where the finger is. */
#ifndef SIM_TS_H
#define SIM_TS_H

#include <stdint.h>

#define TS_SWAP_NONE 0

typedef struct {
    uint32_t Width, Height, Orientation, Accuracy;
} TS_Init_t;

typedef struct {
    uint32_t TouchDetected, TouchX, TouchY;
} TS_State_t;

int32_t BSP_TS_Init(uint32_t instance, TS_Init_t *init);
int32_t BSP_TS_DeInit(uint32_t instance);
int32_t BSP_TS_GetState(uint32_t instance, TS_State_t *state);

#endif /* SIM_TS_H */
