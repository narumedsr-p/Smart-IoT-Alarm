/* uart_link.h -- ESP32 link on USART1: interrupt RX into a ring buffer,
   framed by protocol/link_protocol (M4 wraps M2's codec). */
#ifndef UART_LINK_H
#define UART_LINK_H

#include "main.h"            /* UART_HandleTypeDef */
#include "link_protocol.h"

void uart_link_init(UART_HandleTypeDef *huart);
bool uart_link_poll(link_msg_t *out);   /* true when a full frame is ready */
void uart_link_send(const link_msg_t *msg);

#endif /* UART_LINK_H */
