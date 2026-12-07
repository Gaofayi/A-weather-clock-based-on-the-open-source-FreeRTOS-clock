#include <stdint.h>
#include <stdio.h>
#include "bl_config.h"
#include "bl_flash.h"
#include "bl_time.h"
#include "bl_update.h"
#include "bl_uart.h"

//和上位机说好的帧格式：
//5A A5 | 类型(1) | 包号(2) | 长度(2) | 数据(最多512) | CRC32(4)
//类型：01=开始 02=数据 03=结束
#define FRAME_HEAD1     0x5Au
#define FRAME_HEAD2     0xA5u

#define CMD_START       0x01u
#define CMD_DATA        0x02u
#define CMD_END         0x03u

//回复也带帧头，免得上位机把bootloader打印的日志当成回复
#define REPLY_OK        0x4Bu   //'K' 收到，继续发下一包
#define REPLY_RETRY     0x52u   //'R' 这一包不对，重发
#define REPLY_ERROR     0x45u   //'E' 写flash出错，上位机停下

//太久没收到东西就认为上位机断开了
#define WAIT_FRAME_MS   10000u

static uint8_t data_buf[BL_PACKET_DATA_SIZE + 4];   //多留4个字节，补0xFF用

static void bl_reply(uint8_t status, uint16_t seq)
{
    uint8_t buf[5];

    buf[0] = FRAME_HEAD1;
    buf[1] = FRAME_HEAD2;
    buf[2] = status;
    buf[3] = (uint8_t)(seq & 0xFF);
    buf[4] = (uint8_t)(seq >> 8);
    bl_uart_send(buf, 5);
}

//收一帧。返回1收到好帧，0超时，-1收到但校验不对
static int bl_read_frame(uint8_t *type, uint16_t *seq, uint16_t *len, uint8_t *data)
{
    uint8_t head[5];    //类型1字节 + 包号2字节 + 长度2字节
    uint8_t byte;
    uint8_t crc_buf[4];   //上位机给的校验
    uint32_t crc_recv;    //收到的校验
    uint32_t crc_calc;    

    //先找帧头5A A5，找不到的字节直接扔掉
    while (1)
    {
        if (!bl_uart_read_byte(&byte, WAIT_FRAME_MS)) return 0;
        if (byte != FRAME_HEAD1) continue;

        if (!bl_uart_read_byte(&byte, 200)) continue;
        if (byte == FRAME_HEAD2) break;
    }

    for (int i = 0; i < 5; i++)
    {
        if (!bl_uart_read_byte(&head[i], 1000)) return 0;
    }

    *type = head[0];
    *seq  = (uint16_t)(head[1] | ((uint16_t)head[2] << 8));
    *len  = (uint16_t)(head[3] | ((uint16_t)head[4] << 8));

    if (*len > BL_PACKET_DATA_SIZE) return -1;

    for (int i = 0; i < *len; i++)
    {
        if (!bl_uart_read_byte(&data[i], 1000)) return 0;
    }

    for (int i = 0; i < 4; i++)
    {
        if (!bl_uart_read_byte(&crc_buf[i], 1000)) return 0;
    }

    crc_recv = (uint32_t)crc_buf[0] |
               ((uint32_t)crc_buf[1] << 8) |
               ((uint32_t)crc_buf[2] << 16) |
               ((uint32_t)crc_buf[3] << 24);

    crc_calc = bl_crc32(head, 5, 0);
    crc_calc = bl_crc32(data, *len, crc_calc);

    if (crc_recv != crc_calc) return -1;

    return 1;
}

static uint32_t bl_read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

int bl_update_run(void)
{
    uint8_t type;                    //类型
    uint16_t seq;                    //包号
    uint16_t len;                    //长度
    uint32_t total_size = 0;         //文件总大小
    uint32_t file_crc = 0;           //文件CRC32
    uint32_t got_size = 0;           //已接收大小
    uint32_t run_crc = 0;            //运行时CRC32
    uint16_t expect_seq = 0;        //期望包号
    int ret;

    //第一步：等开始包，里面有文件大小和整个文件的CRC32
    printf("[BL] waiting for start frame\r\n");
    while (1)
    {
        ret = bl_read_frame(&type, &seq, &len, data_buf);
        if (ret == 0)
        {
            printf("[BL] no data from pc, timeout\r\n");
            return -1;
        }
        if (ret < 0 || type != CMD_START || len != 8)
        {
            bl_reply(REPLY_RETRY, 0);
            continue;
        }

        total_size = bl_read_u32(&data_buf[0]);
        file_crc   = bl_read_u32(&data_buf[4]);
        break;
    }

    if (total_size == 0 || total_size > BL_APP_MAX_SIZE)
    {
        printf("[BL] file size %u is not valid\r\n", (unsigned)total_size);
        bl_reply(REPLY_ERROR, 0);
        return -1;
    }

    printf("[BL] file size = %u bytes, crc = 0x%08X\r\n",
           (unsigned)total_size, (unsigned)file_crc);

    //第二步：先擦app区，擦完再回OK，上位机才会开始发数据
    if (bl_flash_erase_app(BL_APP_ADDR, total_size) != 0)
    {
        bl_reply(REPLY_ERROR, 0);
        return -1;
    }
    bl_reply(REPLY_OK, 0);

    //第三步：一包一包收数据，收一包写一包，同时算整个文件的CRC
    printf("[BL] receiving data...\r\n");
    while (got_size < total_size)
    {
        ret = bl_read_frame(&type, &seq, &len, data_buf);
        if (ret == 0)
        {
            printf("[BL] receive timeout at %u/%u\r\n", (unsigned)got_size, (unsigned)total_size);
            return -1;
        }
        if (ret < 0)
        {
            bl_reply(REPLY_RETRY, expect_seq);
            continue;
        }
        if (type != CMD_DATA || len == 0 || len > BL_PACKET_DATA_SIZE ||
            got_size + len > total_size)
        {
            bl_reply(REPLY_RETRY, expect_seq);
            continue;
        }

        //包号比期望的小，说明是重发的旧包，已经写过了，直接回OK
        if (seq < expect_seq)
        {
            bl_reply(REPLY_OK, expect_seq);
            continue;
        }
        //包号跳了，让上位机从expect_seq重新发
        if (seq > expect_seq)
        {
            bl_reply(REPLY_RETRY, expect_seq);
            continue;
        }

        if (bl_flash_write(BL_APP_ADDR + got_size, data_buf, len) != 0)
        {
            printf("[BL] write flash failed at 0x%08X\r\n", (unsigned)(BL_APP_ADDR + got_size));
            bl_reply(REPLY_ERROR, expect_seq);
            return -1;
        }

        run_crc = bl_crc32(data_buf, len, run_crc);
        got_size += len;
        expect_seq++;
        bl_reply(REPLY_OK, expect_seq);

        if ((expect_seq % 64) == 0)
        {
            printf("[BL] %u/%u\r\n", (unsigned)got_size, (unsigned)total_size);
        }
    }

    //第四步：等结束包，再核对整个文件的CRC32
    ret = bl_read_frame(&type, &seq, &len, data_buf);
    if (ret <= 0 || type != CMD_END)
    {
        printf("[BL] end frame missing\r\n");
        bl_reply(REPLY_RETRY, expect_seq);
        return -1;
    }

    if (run_crc != file_crc)
    {
        printf("[BL] crc mismatch: got 0x%08X, need 0x%08X\r\n",
               (unsigned)run_crc, (unsigned)file_crc);
        bl_reply(REPLY_ERROR, expect_seq);
        return -1;
    }

    //最后一步：把"固件完整"的标志写进app区最后4个字节
    //写不进去就当这次升级失败，让上位机重来
    if (bl_flash_set_app_valid() != 0)
    {
        printf("[BL] write valid flag failed\r\n");
        bl_reply(REPLY_ERROR, expect_seq);
        return -1;
    }

    bl_reply(REPLY_OK, expect_seq);
    printf("[BL] upgrade finish, crc check ok\r\n");
    return 0;
}
