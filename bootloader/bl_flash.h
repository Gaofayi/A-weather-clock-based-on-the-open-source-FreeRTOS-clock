#ifndef __BL_FLASH_H__
#define __BL_FLASH_H__

#include <stdint.h>

int bl_flash_erase_app(uint32_t start, uint32_t size);
int bl_flash_write(uint32_t addr, const uint8_t *data, uint32_t len);
int bl_flash_set_app_valid(void);
uint32_t bl_crc32(const uint8_t *data, uint32_t len, uint32_t crc);

#endif
