#include "usart2.h"
#include <stdarg.h>

extern UART_HandleTypeDef huart2;

volatile uint8_t UART2_RX_activeBuffer = 0;
char UART2_RX_DMA_buffer[2][MSG_LEN]   = {0};
char UART2_TX_buffer[MSG_LEN]          = {0};
bool UART2_TX_send                     = false;

void UART2_Log(const char *level, const char *module, const char *format, ...) {
    uint32_t ms = HAL_GetTick();
    char line[MSG_LEN];
    int prefix = snprintf(line, sizeof(line), "[%s] [%02lu:%02lu:%02lu.%03lu] [%s] ", level,
                          (unsigned long)(ms / 3600000U), (unsigned long)(ms / 60000U % 60U),
                          (unsigned long)(ms / 1000U % 60U), (unsigned long)(ms % 1000U), module);
    if (prefix < 0 || (size_t)prefix >= sizeof(line) - 2U) {
        return;
    }

    /* 保留行尾空间。命令中断可同时写入 UART2_TX_buffer。 */
    va_list args;
    va_start(args, format);
    int written = vsnprintf(line + prefix, sizeof(line) - (size_t)prefix - 2U, format, args);
    va_end(args);
    if (written < 0) {
        return;
    }
    size_t length = strlen(line);
    line[length++] = '\r';
    line[length++] = '\n';
    HAL_UART_Transmit(&huart2, (uint8_t *)line, (uint16_t)length, HAL_MAX_DELAY);
}
