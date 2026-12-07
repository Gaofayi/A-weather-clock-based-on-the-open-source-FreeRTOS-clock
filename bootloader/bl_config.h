#ifndef __BL_CONFIG_H__
#define __BL_CONFIG_H__

#include "stm32f4xx.h"

//flash一共512KB，bootloader占前面64KB
//app从0x08010000开始，一共448KB
#define BL_APP_ADDR         0x08010000u

//app区最后4个字节放"固件完整"的标志，所以固件最多只能用前面0x6FFFC个字节
#define BL_APP_MAX_SIZE     0x0006FFFCu
#define BL_APP_FLAG_ADDR    0x0807FFFcu
#define BL_APP_FLAG_MAGIC   0x5AA5C33Cu

//升级请求标志放在RTC备份寄存器里，软件复位以后还在，断电才会丢
#define BL_FLAG_REG         RTC->BKP0R
#define BL_FLAG_VALUE       0x424F4F54u     //'B' 'O' 'O' 'T'

//一包数据最多512B，上位机也是一包512B地发
#define BL_PACKET_DATA_SIZE 512u

#endif
