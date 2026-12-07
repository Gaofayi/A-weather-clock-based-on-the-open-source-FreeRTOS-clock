#include <stdint.h>
#include <stdio.h>
#include "stm32f4xx.h"
#include "bl_config.h"
#include "bl_time.h"
#include "bl_uart.h"
#include "bl_update.h"


static uint8_t bl_upgrade_flag_is_set(void)
{
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR, ENABLE);
    PWR_BackupAccessCmd(ENABLE);

    if (BL_FLAG_REG == BL_FLAG_VALUE)
    {
        BL_FLAG_REG = 0;   // 读完要清掉，不然每次上电都会进升级
        return 1;
    }

    return 0;
}


static uint8_t bl_app_is_valid(void)
{
    uint32_t app_sp = *(volatile uint32_t *)BL_APP_ADDR;         //主栈指针
    uint32_t app_pc = *(volatile uint32_t *)(BL_APP_ADDR + 4);
    uint32_t flag = *(volatile uint32_t *)BL_APP_FLAG_ADDR;

    //固件没传完的时候这个标志不是magic，这里就不跳，免得跳进半截固件
    if (flag != BL_APP_FLAG_MAGIC)
    {
        printf("[BL] app flag is not set\r\n");
        return 0;
    }

    if (app_sp < 0x20000000u || app_sp > 0x20020000u) return 0;

    if (app_pc < BL_APP_ADDR || app_pc >= BL_APP_ADDR + BL_APP_MAX_SIZE) return 0;

    return 1;
}

//按住按键(PB0)上电，强制进升级模式
static uint8_t bl_key_hold_check(void)
{
    GPIO_InitTypeDef gpio;
    int low_count = 0;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin = GPIO_Pin_0;
    gpio.GPIO_Mode = GPIO_Mode_IN;
    gpio.GPIO_PuPd = GPIO_PuPd_UP;
    GPIO_Init(GPIOB, &gpio);

    
    for (int i = 0; i < 5; i++)
    {
        bl_delay_ms(20);
        if (GPIO_ReadInputDataBit(GPIOB, GPIO_Pin_0) == Bit_RESET)
        {
            low_count++;
        }
    }

    return (low_count == 5) ? 1 : 0;
}


static void (*bl_app_entry)(void);   //放全局，改完MSP后从固定地址取入口，不依赖栈

static void bl_jump_to_app(void)
{
    uint32_t app_sp = *(volatile uint32_t *)BL_APP_ADDR;
    uint32_t app_pc = *(volatile uint32_t *)(BL_APP_ADDR + 4);

    bl_app_entry = (void (*)(void))app_pc;   //先存好，再动MSP

    __disable_irq();   //关中断、关systick、清NVIC

    
    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL = 0;

    for (int i = 0; i < 8; i++)
    {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }

    SCB->VTOR = BL_APP_ADDR;    //设置中断向量表为APP的
    __set_MSP(app_sp);          //设置主栈指针
    __enable_irq();

    bl_app_entry();
}

int main(void)
{
    bl_time_init();
    bl_uart_init();

    printf("\r\n===== bootloader =====\r\n");

    if (bl_upgrade_flag_is_set())
    {
        printf("[BL] upgrade flag found\r\n");
    }
    else if (bl_key_hold_check())     //按键升级
    {
        printf("[BL] key is held, enter upgrade\r\n");
    }
    else if (bl_app_is_valid())
    {
        printf("[BL] app is ok, jump to app\r\n");
        bl_jump_to_app();
    }
    else
    {
        printf("[BL] app is empty or broken\r\n");
    }

    //走到这里说明要升级，失败了就等上位机重新发
    bl_uart_clear_rx();

    while (1)
    {
        if (bl_update_run() == 0)
        {
            printf("[BL] jump to new app\r\n");
            bl_delay_ms(200);

            if (bl_app_is_valid())
            {
                bl_jump_to_app();
            }
        }

        printf("[BL] upgrade failed, please send again\r\n");
        bl_delay_ms(500);
    }
}
