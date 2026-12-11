#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 收到一行完整指令時的回呼函式型別
 */
typedef void (*dongle_line_cb_t)(const char *line);

/**
 * @brief 初始化雙通道傳輸層（USB Serial/JTAG + UART0）並啟動接收任務
 *
 * @param on_line 指令行回呼函式
 * @return esp_err_t ESP_OK 表示成功
 */
esp_err_t dongle_transport_init(dongle_line_cb_t on_line);

/**
 * @brief 透過已連接的傳輸通道輸出原始位元組資料
 */
void dongle_write(const char *data, size_t len);

/**
 * @brief 格式化輸出文字到 USB / UART0
 */
void dongle_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/**
 * @brief 將字串跳脫成符合 JSON 字串內容的格式（不含外層雙引號）
 */
void dongle_json_escape(const char *src, size_t src_len, char *dst, size_t dst_size);

/**
 * @brief 將二進位資料轉成連續小寫十六進位字串
 */
void dongle_bytes_to_hex(const uint8_t *data, size_t len, char *out, size_t out_size);

/**
 * @brief 將二進位資料轉成可列印 ASCII 字串（非可列印字元以 '.' 代替）
 */
void dongle_bytes_to_ascii(const uint8_t *data, size_t len, char *out, size_t out_size);

/**
 * @brief 設定是否啟用輸入字元回顯
 */
void dongle_set_echo(bool enabled);

/**
 * @brief 取得目前是否啟用輸入字元回顯
 */
bool dongle_get_echo(void);

#ifdef __cplusplus
}
#endif
