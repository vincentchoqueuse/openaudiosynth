/* sim_mem.h (simulator) — the memory the two cores share (SRAM4 on the board), as an array of the host; included
 * before everything else (-include) so shared.h puts the mailbox there. */
#ifndef SIM_MEM_H
#define SIM_MEM_H

#include <stdint.h>

extern uint8_t sim_sram4[16384];
#define SHARED_ADDR ((uintptr_t)sim_sram4)

#endif /* SIM_MEM_H */
