#ifndef __BL_TIME_H__
#define __BL_TIME_H__

#include <stdint.h>

void bl_time_init(void);
uint32_t bl_millis(void);
void bl_delay_ms(uint32_t ms);

#endif
