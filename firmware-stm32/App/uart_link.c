#include "uart_link.h"

#define RX_SIZE 256                        /* power of two not required */

static UART_HandleTypeDef *uh;
static uint8_t  rx_byte;                   /* single-byte IT target */
static volatile uint8_t  rb[RX_SIZE];
static volatile uint16_t rhead, rtail;     /* ISR writes head, main reads tail */
static link_parser_t parser;

void uart_link_init(UART_HandleTypeDef *huart)
{
    uh = huart;
    rhead = rtail = 0;
    link_parser_reset(&parser);
    HAL_UART_Receive_IT(uh, &rx_byte, 1);
}

/* HAL calls this from USART1_IRQHandler when one byte has arrived. */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (uh && huart->Instance == uh->Instance) {
        uint16_t next = (uint16_t)((rhead + 1) % RX_SIZE);
        if (next != rtail) {               /* drop byte if buffer full */
            rb[rhead] = rx_byte;
            rhead = next;
        }
        HAL_UART_Receive_IT(uh, &rx_byte, 1);
    }
}

bool uart_link_poll(link_msg_t *out)
{
    while (rtail != rhead) {
        uint8_t c = rb[rtail];
        rtail = (uint16_t)((rtail + 1) % RX_SIZE);
        if (link_feed(&parser, (char)c, out)) return true;
    }
    return false;
}

void uart_link_send(const link_msg_t *msg)
{
    char frame[LINK_MAX_FRAME];
    int n = link_build(msg, frame, sizeof frame);
    if (n > 0) HAL_UART_Transmit(uh, (uint8_t *)frame, (uint16_t)n, 100);
}
