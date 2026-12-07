#include <stdio.h>
#include "bl_uart.h"
#include "bl_time.h"
#include "stm32f4xx.h"

//串口1：PA9是TX，PA10是RX，和看日志是同一个口
void bl_uart_init(void)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef uart;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1, ENABLE);

    GPIO_PinAFConfig(GPIOA, GPIO_PinSource9, GPIO_AF_USART1);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource10, GPIO_AF_USART1);

    GPIO_StructInit(&gpio);
    gpio.GPIO_Pin = GPIO_Pin_9 | GPIO_Pin_10;
    gpio.GPIO_Mode = GPIO_Mode_AF;
    gpio.GPIO_Speed = GPIO_High_Speed;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd = GPIO_PuPd_UP;
    GPIO_Init(GPIOA, &gpio);

    USART_StructInit(&uart);
    uart.USART_BaudRate = 115200;
    uart.USART_WordLength = USART_WordLength_8b;
    uart.USART_StopBits = USART_StopBits_1;
    uart.USART_Parity = USART_Parity_No;
    uart.USART_Mode = USART_Mode_Rx | USART_Mode_Tx;
    uart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;

    USART_Init(USART1, &uart);
    USART_Cmd(USART1, ENABLE);
}

void bl_uart_send_byte(uint8_t data)
{
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET);
    USART_SendData(USART1, data);
}

void bl_uart_send(const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
    {
        bl_uart_send_byte(data[i]);
    }

    //等最后一个字节真的发完，不然马上跳转app可能会被截断
    while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET);
}

//timeout_ms之内收到一个字节就返回1，没收到返回0
int bl_uart_read_byte(uint8_t *data, uint32_t timeout_ms)
{
    uint32_t start = bl_millis();

    while ((bl_millis() - start) < timeout_ms)
    {
        if (USART_GetFlagStatus(USART1, USART_FLAG_RXNE) != RESET)
        {
            *data = (uint8_t)USART_ReceiveData(USART1);
            return 1;
        }
    }

    return 0;
}


void bl_uart_clear_rx(void)
{
    volatile uint32_t tmp;

    tmp = USART1->SR;
    tmp = USART1->DR;
    (void)tmp;
}

//printf最后会走到这里
int fputc(int ch, FILE *f)
{
    (void)f;
    bl_uart_send_byte((uint8_t)ch);
    return ch;
}
