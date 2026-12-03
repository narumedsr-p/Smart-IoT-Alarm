#pragma once

#include <stdint.h>

constexpr uint32_t BRIDGE_UART_BAUD          = 115200;
constexpr int8_t   BRIDGE_UART_RX_PIN        = 18;         // Connected to STM32 PA9 (USART1 TX)
constexpr int8_t   BRIDGE_UART_TX_PIN        = 17;         // Connected to STM32 PA10 (USART1 RX)
constexpr uint32_t BRIDGE_TIM_SYNC_INTERVAL_MS = 3600000UL; // 1 hour periodic NTP -> RTC sync

void bridge_init(void);
void bridge_tick(void);
