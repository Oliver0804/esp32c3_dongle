#include "dongle_transport.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define DONGLE_LINE_MAX      512
#define DONGLE_PRINTF_BUF    1024
#define DONGLE_RX_CHUNK      64
#define DONGLE_RX_TASK_STACK 6144

typedef struct {
    char buf[DONGLE_LINE_MAX];
    size_t len;
    bool prev_cr;
} line_buf_t;

static dongle_line_cb_t s_line_cb = NULL;
static SemaphoreHandle_t s_tx_mutex = NULL;
static bool s_echo_enabled = false;
static bool s_usj_ready = false;
static bool s_uart_ready = false;

static void feed_rx_bytes(line_buf_t *lb, const uint8_t *data, int n, bool is_usj)
{
    for (int i = 0; i < n; i++) {
        uint8_t ch = data[i];

        /* 忽略緊接在 \r 後面的 \n，避免產生重複空行 */
        if (lb->prev_cr && ch == '\n') {
            lb->prev_cr = false;
            continue;
        }
        lb->prev_cr = false;

        if (ch == '\r' || ch == '\n') {
            if (ch == '\r') {
                lb->prev_cr = true;
            }
            if (s_echo_enabled) {
                if (is_usj && s_usj_ready && usb_serial_jtag_is_connected()) {
                    usb_serial_jtag_write_bytes("\r\n", 2, pdMS_TO_TICKS(20));
                } else if (!is_usj && s_uart_ready) {
                    uart_write_bytes(UART_NUM_0, "\r\n", 2);
                }
            }
            lb->buf[lb->len] = '\0';
            if (lb->len > 0 && s_line_cb != NULL) {
                s_line_cb(lb->buf);
            }
            lb->len = 0;
            continue;
        }

        if (ch == '\b' || ch == 0x7F) {
            if (lb->len > 0) {
                lb->len--;
                if (s_echo_enabled) {
                    if (is_usj && s_usj_ready && usb_serial_jtag_is_connected()) {
                        usb_serial_jtag_write_bytes("\b \b", 3, pdMS_TO_TICKS(20));
                    } else if (!is_usj && s_uart_ready) {
                        uart_write_bytes(UART_NUM_0, "\b \b", 3);
                    }
                }
            }
            continue;
        }

        if (ch >= 0x20 && ch < 0x7F) {
            if (lb->len < DONGLE_LINE_MAX - 1) {
                lb->buf[lb->len++] = (char)ch;
                if (s_echo_enabled) {
                    if (is_usj && s_usj_ready && usb_serial_jtag_is_connected()) {
                        usb_serial_jtag_write_bytes((const char *)&ch, 1, pdMS_TO_TICKS(20));
                    } else if (!is_usj && s_uart_ready) {
                        uart_write_bytes(UART_NUM_0, (const char *)&ch, 1);
                    }
                }
            }
        }
    }
}

static void dongle_rx_task(void *arg)
{
    (void)arg;
    line_buf_t usj_lb = {0};
    line_buf_t uart_lb = {0};
    uint8_t chunk[DONGLE_RX_CHUNK];

    const TickType_t wait_ticks = (pdMS_TO_TICKS(10) > 0) ? pdMS_TO_TICKS(10) : 1;

    while (1) {
        bool slept = false;

        if (s_usj_ready) {
            int n = usb_serial_jtag_read_bytes(chunk, sizeof(chunk), wait_ticks);
            if (n > 0) {
                feed_rx_bytes(&usj_lb, chunk, n, true);
            } else {
                slept = true;
            }
        }

        if (s_uart_ready) {
            int n = uart_read_bytes(UART_NUM_0, chunk, sizeof(chunk), 0);
            if (n > 0) {
                feed_rx_bytes(&uart_lb, chunk, n, false);
                slept = false;
            }
        }

        if (!slept) {
            vTaskDelay(s_usj_ready ? 1 : wait_ticks);
        }
    }
}

esp_err_t dongle_transport_init(dongle_line_cb_t on_line)
{
    s_line_cb = on_line;
    if (s_tx_mutex == NULL) {
        s_tx_mutex = xSemaphoreCreateMutex();
        if (s_tx_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t usj_cfg = {
            .tx_buffer_size = 2048,
            .rx_buffer_size = 2048,
        };
        if (usb_serial_jtag_driver_install(&usj_cfg) == ESP_OK) {
            s_usj_ready = true;
        }
    } else {
        s_usj_ready = true;
    }

    if (!uart_is_driver_installed(UART_NUM_0)) {
        uart_config_t uart_cfg = {
            .baud_rate = 115200,
            .data_bits = UART_DATA_8_BITS,
            .parity = UART_PARITY_DISABLE,
            .stop_bits = UART_STOP_BITS_1,
            .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
            .source_clk = UART_SCLK_DEFAULT,
        };
        if (uart_driver_install(UART_NUM_0, 2048, 2048, 0, NULL, 0) == ESP_OK) {
            uart_param_config(UART_NUM_0, &uart_cfg);
            uart_set_pin(UART_NUM_0, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE,
                         UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
            s_uart_ready = true;
        }
    } else {
        s_uart_ready = true;
    }

    BaseType_t ok = xTaskCreate(dongle_rx_task, "dongle_rx", DONGLE_RX_TASK_STACK, NULL, 4, NULL);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

void dongle_write(const char *data, size_t len)
{
    if (data == NULL || len == 0) {
        return;
    }

    if (s_tx_mutex != NULL) {
        xSemaphoreTake(s_tx_mutex, portMAX_DELAY);
    }

    if (s_usj_ready && usb_serial_jtag_is_connected()) {
        size_t offset = 0;
        while (offset < len) {
            int written = usb_serial_jtag_write_bytes(data + offset, len - offset, pdMS_TO_TICKS(50));
            if (written <= 0) {
                break;
            }
            offset += (size_t)written;
        }
    }

    if (s_uart_ready) {
        uart_write_bytes(UART_NUM_0, data, len);
    }

    if (s_tx_mutex != NULL) {
        xSemaphoreGive(s_tx_mutex);
    }
}

void dongle_printf(const char *fmt, ...)
{
    char buf[DONGLE_PRINTF_BUF];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (n <= 0) {
        return;
    }
    size_t len = (size_t)n;
    if (len >= sizeof(buf)) {
        len = sizeof(buf) - 1;
    }
    dongle_write(buf, len);
}

void dongle_json_escape(const char *src, size_t src_len, char *dst, size_t dst_size)
{
    if (dst == NULL || dst_size == 0) {
        return;
    }
    if (src == NULL || src_len == 0) {
        dst[0] = '\0';
        return;
    }

    size_t j = 0;
    for (size_t i = 0; i < src_len && j + 1 < dst_size; i++) {
        unsigned char c = (unsigned char)src[i];
        const char *esc = NULL;
        char hex_esc[7];

        switch (c) {
        case '"':
            esc = "\\\"";
            break;
        case '\\':
            esc = "\\\\";
            break;
        case '\b':
            esc = "\\b";
            break;
        case '\f':
            esc = "\\f";
            break;
        case '\n':
            esc = "\\n";
            break;
        case '\r':
            esc = "\\r";
            break;
        case '\t':
            esc = "\\t";
            break;
        default:
            if (c < 0x20 || c == 0x7F) {
                snprintf(hex_esc, sizeof(hex_esc), "\\u%04x", c);
                esc = hex_esc;
            }
            break;
        }

        if (esc != NULL) {
            size_t elen = strlen(esc);
            if (j + elen >= dst_size) {
                break;
            }
            memcpy(dst + j, esc, elen);
            j += elen;
        } else {
            dst[j++] = (char)c;
        }
    }
    dst[j] = '\0';
}

void dongle_bytes_to_hex(const uint8_t *data, size_t len, char *out, size_t out_size)
{
    static const char hex_tbl[] = "0123456789abcdef";
    if (out == NULL || out_size == 0) {
        return;
    }
    if (data == NULL || len == 0) {
        out[0] = '\0';
        return;
    }

    size_t j = 0;
    for (size_t i = 0; i < len && j + 2 < out_size; i++) {
        out[j++] = hex_tbl[(data[i] >> 4) & 0x0F];
        out[j++] = hex_tbl[data[i] & 0x0F];
    }
    out[j] = '\0';
}

void dongle_bytes_to_ascii(const uint8_t *data, size_t len, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0) {
        return;
    }
    if (data == NULL || len == 0) {
        out[0] = '\0';
        return;
    }

    size_t j = 0;
    for (size_t i = 0; i < len && j + 1 < out_size; i++) {
        uint8_t c = data[i];
        out[j++] = (c >= 0x20 && c < 0x7F) ? (char)c : '.';
    }
    out[j] = '\0';
}

void dongle_set_echo(bool enabled)
{
    s_echo_enabled = enabled;
}

bool dongle_get_echo(void)
{
    return s_echo_enabled;
}
