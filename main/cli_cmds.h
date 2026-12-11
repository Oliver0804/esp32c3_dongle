#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 解析並執行來自 USB / UART0 的單行指令
 */
void cli_process_line(const char *line);

#ifdef __cplusplus
}
#endif
