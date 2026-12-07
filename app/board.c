#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "stm32f4xx.h"
#include "tim_delay.h"
#include "console.h"
#include "rtc.h"
#include "aht20.h"

void board_lowlevel_init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOC, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOD, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOE, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1, ENABLE);    //串口1调试信息
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART6, ENABLE);    //串口6传输数据到主机
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C2, ENABLE);      //AHT20
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_SPI2, ENABLE);	  //LCD屏幕
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM6, ENABLE);	  //定时器
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA1, ENABLE);	  //串口传输
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA2, ENABLE);	  //SPI传输
    PWR_BackupAccessCmd(ENABLE);
    RCC_LSEConfig(RCC_LSE_ON);    //RTC晶振

    //等LSE起振，最多等约2秒；没晶振或起不来就用LSI兜底，别把整个app卡死
    for (uint32_t wait = 0; wait < 15000000; wait++)
    {
        if (RCC_GetFlagStatus(RCC_FLAG_LSERDY) == SET) break;
    }

    if (RCC_GetFlagStatus(RCC_FLAG_LSERDY) == SET)
    {
        RCC_RTCCLKConfig(RCC_RTCCLKSource_LSE);    //有LSE就用LSE
    }
    else
    {
        RCC_LSICmd(ENABLE);                         //没LSE就用内部LSI，精度差一点但能跑
        while (RCC_GetFlagStatus(RCC_FLAG_LSIRDY) == RESET);
        RCC_RTCCLKConfig(RCC_RTCCLKSource_LSI);
    }
}
#define KEY_GPIO_PORT      GPIOB
#define KEY_GPIO_PIN       GPIO_Pin_0
#define KEY_GPIO_CLK       RCC_AHB1Periph_GPIOB

void key_gpio_init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;
    
    
    RCC_AHB1PeriphClockCmd(KEY_GPIO_CLK, ENABLE);
    
    
    GPIO_StructInit(&GPIO_InitStruct);
    GPIO_InitStruct.GPIO_Pin = KEY_GPIO_PIN;
    GPIO_InitStruct.GPIO_Mode = GPIO_Mode_IN;
    GPIO_InitStruct.GPIO_PuPd = GPIO_PuPd_UP;      
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_2MHz; 
    GPIO_Init(KEY_GPIO_PORT, &GPIO_InitStruct);
}


uint8_t key_is_pressed(void)
{
    return (GPIO_ReadInputDataBit(KEY_GPIO_PORT, KEY_GPIO_PIN) == Bit_RESET);
}

//串口里敲 upgrade 再按回车，就跳去bootloader等新固件
static void app_console_command(uint8_t data)
{
    static char line[16];
    static uint8_t len = 0;

    if (data == '\r' || data == '\n')
    {
        line[len] = 0;

        if (strcmp(line, "upgrade") == 0)
        {
            printf("\r\n[BOOT] restart to bootloader...\r\n");
            RTC->BKP0R = 0x424F4F54;      //给bootloader看的标志，就是'BOOT'
            __DSB();
            NVIC_SystemReset();
        }

        len = 0;
        return;
    }

    if (len < sizeof(line) - 1)
    {
        line[len++] = (char)data;
    }
    else
    {
        len = 0;    //输入太长了，当成没输过
    }
}

void board_init(void)
{
    tim_delay_init();
    console_init();
    printf("[SYS] Build Date: %s %s\n", __DATE__, __TIME__);
    console_received_register(app_console_command);   //串口敲upgrade就进bootloader
	
    key_gpio_init();
	
    rtc_init();
    aht20_init();
	printf("[AHT20] Init result: %d\n", aht20_init());
}

int fputc(int ch, FILE *f)
{
    USART_SendData(USART1, (uint8_t)ch);
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET);
    return ch;
}

void vAssertCalled(const char *file, int line)
{
    portDISABLE_INTERRUPTS();
    printf("Assert Called: %s(%d)\n", file, line);
}

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    printf("Stack Overflowed: %s\n", pcTaskName);   //钩子打印栈溢出的任务
    configASSERT(0);
}

void vApplicationMallocFailedHook(void)
{
    printf("Malloc Failed\n");
    configASSERT(0);
}
