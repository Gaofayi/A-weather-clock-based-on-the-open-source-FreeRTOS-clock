#include "bl_time.h"
#include "stm32f4xx.h"

//开机到现在过了多少毫秒，SysTick每1ms加一次
static volatile uint32_t g_tick_ms = 0;

void SysTick_Handler(void)
{
    g_tick_ms++;
}

void bl_time_init(void)
{
    //168MHz的时钟，1ms就是168000个计数
    SysTick_Config(SystemCoreClock / 1000);
}

uint32_t bl_millis(void)
{
    return g_tick_ms;
}

//干等ms毫秒，bootloader里没有别的任务，这样写最简单
void bl_delay_ms(uint32_t ms)
{
    uint32_t start = g_tick_ms;

    while ((g_tick_ms - start) < ms)
    {
        ;
    }
}
