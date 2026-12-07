#include <stdio.h>
#include "bl_config.h"
#include "bl_flash.h"
#include "stm32f4xx.h"

//app区一共4个扇区：sector4是64KB，sector5~7每个128KB
static uint32_t bl_sector_id(int sector)
{
    switch (sector)
    {
        case 4:  return FLASH_Sector_4;
        case 5:  return FLASH_Sector_5;
        case 6:  return FLASH_Sector_6;
        case 7:  return FLASH_Sector_7;
        default: return 0;
    }
}

static uint32_t bl_sector_start(int sector)
{
    switch (sector)
    {
        case 4:  return 0x08010000u;
        case 5:  return 0x08020000u;
        case 6:  return 0x08040000u;
        case 7:  return 0x08060000u;
        default: return 0;
    }
}

static uint32_t bl_sector_size(int sector)
{
    return (sector == 4) ? 0x10000u : 0x20000u;
}

//把[start, start+size)这一段所在的扇区擦掉，返回0表示成功
int bl_flash_erase_app(uint32_t start, uint32_t size)
{
    uint32_t end = start + size;
    FLASH_Status status;
    uint8_t need_erase[8] = { 0 };

    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR |
                    FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR);

    //先看哪几个扇区和固件范围有重叠
    for (int sector = 4; sector <= 7; sector++)
    {
        uint32_t sector_start = bl_sector_start(sector);
        uint32_t sector_end = sector_start + bl_sector_size(sector);

        if (sector_end > start && sector_start < end)
        {
            need_erase[sector] = 1;
        }
    }

    //sector7不管重不重叠都要擦，因为"固件完整"的标志在它的最后4个字节
    //不擦的话那4个字节还是0，而flash只能把1写成0，0是写不回magic的
    need_erase[7] = 1;

    for (int sector = 4; sector <= 7; sector++)
    {
        if (!need_erase[sector])
        {
            continue;
        }

        printf("[BL] erasing sector %d ...\r\n", sector);

        status = FLASH_EraseSector(bl_sector_id(sector), VoltageRange_3);
        if (status != FLASH_COMPLETE)
        {
            printf("[BL] erase sector %d failed, status=%d\r\n", sector, (int)status);
            FLASH_Lock();
            return -1;
        }
    }

    FLASH_Lock();
    return 0;
}

//整包CRC对上了才调用这个：把"固件完整"的标志写进app区最后4个字节
//写完再读回来比一下，对上了才算成功
int bl_flash_set_app_valid(void)
{
    FLASH_Status status;

    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR |
                    FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR);

    status = FLASH_ProgramWord(BL_APP_FLAG_ADDR, BL_APP_FLAG_MAGIC);

    FLASH_Lock();

    if (status != FLASH_COMPLETE)
    {
        return -1;
    }

    if (*(volatile uint32_t *)BL_APP_FLAG_ADDR != BL_APP_FLAG_MAGIC)
    {
        return -1;
    }

    return 0;
}

//按4个字节一个字往flash里写，最后不够4个字节的补0xFF
int bl_flash_write(uint32_t addr, const uint8_t *data, uint32_t len)
{
    uint32_t i = 0;

    FLASH_Unlock();

    while (i < len)
    {
        uint32_t word = 0xFFFFFFFFu;

        if (i + 0 < len) word = (word & 0xFFFFFF00u) | ((uint32_t)data[i + 0]);
        if (i + 1 < len) word = (word & 0xFFFF00FFu) | ((uint32_t)data[i + 1] << 8);
        if (i + 2 < len) word = (word & 0xFF00FFFFu) | ((uint32_t)data[i + 2] << 16);
        if (i + 3 < len) word = (word & 0x00FFFFFFu) | ((uint32_t)data[i + 3] << 24);

        if (FLASH_ProgramWord(addr + i, word) != FLASH_COMPLETE)
        {
            FLASH_Lock();
            return -1;
        }

        i += 4;
    }

    FLASH_Lock();
    return 0;
}

//和上位机(zlib.crc32)用的一样：多项式0xEDB88320，初始值0
uint32_t bl_crc32(const uint8_t *data, uint32_t len, uint32_t crc)
{
    crc = ~crc;

    while (len--)
    {
        crc ^= *data++;

        for (int i = 0; i < 8; i++)
        {
            if (crc & 1)
            {
                crc = (crc >> 1) ^ 0xEDB88320u;
            }
            else
            {
                crc = crc >> 1;
            }
        }
    }

    return ~crc;
}
