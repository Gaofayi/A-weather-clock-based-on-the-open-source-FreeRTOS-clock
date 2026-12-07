#ifndef __BL_UART_H__
#define __BL_UART_H__

#include <stdint.h>

void bl_uart_init(void);
void bl_uart_send_byte(uint8_t data);
void bl_uart_send(const uint8_t *data, uint32_t len);
int bl_uart_read_byte(uint8_t *data, uint32_t timeout_ms);
void bl_uart_clear_rx(void);

#endif
