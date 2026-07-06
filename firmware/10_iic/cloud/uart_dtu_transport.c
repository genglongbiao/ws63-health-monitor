#include "uart_dtu_transport.h"
#include "cmsis_os2.h"
#include "common_def.h"
#include "pinctrl.h"
#include "uart.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define DTU_UART_BUS     UART_BUS_2
#define DTU_TX_PIN       GPIO_08
#define DTU_RX_PIN       GPIO_07
#define DTU_PIN_MODE     PIN_MODE_2
#define DTU_BAUDRATE     115200
#define DTU_HW_BUF_SIZE  64
#define DTU_SMS_CMD_SIZE 256
#define DTU_SMS_HEX_SIZE 160

static uint8_t g_hw_buf[DTU_HW_BUF_SIZE];
static bool g_uart_inited = false;
static osMutexId_t g_uart_mutex = NULL;

static errcode_t uart_dtu_write_line_locked(const char *line)
{
    uint32_t len;
    int32_t written;

    if (!g_uart_inited || line == NULL) {
        return ERRCODE_FAIL;
    }

    len = (uint32_t)strlen(line);
    written = uapi_uart_write(DTU_UART_BUS, (const uint8_t *)line, len, 0);
    if (written < 0 || (uint32_t)written != len) {
        printf("[DTU] uart write fail, ret=%d, len=%lu\r\n", written, (unsigned long)len);
        return ERRCODE_FAIL;
    }

    written = uapi_uart_write(DTU_UART_BUS, (const uint8_t *)"\r\n", 2, 0);
    if (written < 0 || written != 2) {
        printf("[DTU] uart newline fail, ret=%d\r\n", written);
        return ERRCODE_FAIL;
    }

    return ERRCODE_SUCC;
}

static errcode_t uart_dtu_write_line(const char *line)
{
    errcode_t ret;

    if (g_uart_mutex == NULL) {
        return uart_dtu_write_line_locked(line);
    }

    if (osMutexAcquire(g_uart_mutex, osWaitForever) != osOK) {
        return ERRCODE_FAIL;
    }

    ret = uart_dtu_write_line_locked(line);
    osMutexRelease(g_uart_mutex);
    return ret;
}

errcode_t uart_dtu_init(void)
{
    errcode_t ret;

    if (g_uart_inited) {
        return ERRCODE_SUCC;
    }

    uapi_pin_set_mode(DTU_TX_PIN, DTU_PIN_MODE);
    uapi_pin_set_mode(DTU_RX_PIN, DTU_PIN_MODE);

    uart_attr_t attr = {
        .baud_rate = DTU_BAUDRATE,
        .data_bits = UART_DATA_BIT_8,
        .stop_bits = UART_STOP_BIT_1,
        .parity = UART_PARITY_NONE,
    };
    uart_pin_config_t pin_cfg = {
        .tx_pin = DTU_TX_PIN,
        .rx_pin = DTU_RX_PIN,
        .cts_pin = PIN_NONE,
        .rts_pin = PIN_NONE,
    };
    uart_buffer_config_t buf_cfg = {
        .rx_buffer = g_hw_buf,
        .rx_buffer_size = DTU_HW_BUF_SIZE,
    };

    uapi_uart_deinit(DTU_UART_BUS);
    ret = uapi_uart_init(DTU_UART_BUS, &pin_cfg, &attr, NULL, &buf_cfg);
    if (ret != ERRCODE_SUCC) {
        printf("[DTU] UART init fail: 0x%x\r\n", ret);
        return ret;
    }

    if (g_uart_mutex == NULL) {
        g_uart_mutex = osMutexNew(NULL);
        if (g_uart_mutex == NULL) {
            printf("[DTU] UART mutex create fail\r\n");
            return ERRCODE_FAIL;
        }
    }

    g_uart_inited = true;
    printf("[DTU] UART2 init ok, baud=%d\r\n", DTU_BAUDRATE);
    return ERRCODE_SUCC;
}

errcode_t uart_dtu_send(const char *payload)
{
    return uart_dtu_write_line(payload);
}

errcode_t uart_dtu_send_command(const char *cmd)
{
    return uart_dtu_write_line(cmd);
}

errcode_t uart_dtu_sms_init(void)
{
    return uart_dtu_send_command("config,set,smson,1,0,0,0,0,1,1");
}

errcode_t uart_dtu_send_sms(const char *phone, const char *text)
{
    static const char hex_digits[] = "0123456789ABCDEF";
    char hex[DTU_SMS_HEX_SIZE];
    char cmd[DTU_SMS_CMD_SIZE];
    size_t text_len;
    size_t phone_len;
    size_t i;
    int written;

    if (phone == NULL || text == NULL || phone[0] == '\0' || text[0] == '\0') {
        return ERRCODE_FAIL;
    }

    text_len = strlen(text);
    phone_len = strlen(phone);
    if ((text_len * 2U + 1U) > sizeof(hex) || phone_len > 20U) {
        printf("[DTU] sms args too long, phone=%lu, text=%lu\r\n",
            (unsigned long)phone_len, (unsigned long)text_len);
        return ERRCODE_FAIL;
    }

    for (i = 0; i < text_len; i++) {
        uint8_t ch = (uint8_t)text[i];
        hex[i * 2U] = hex_digits[(ch >> 4U) & 0x0FU];
        hex[i * 2U + 1U] = hex_digits[ch & 0x0FU];
    }
    hex[text_len * 2U] = '\0';

    written = snprintf(cmd, sizeof(cmd), "config,set,sms,%s,%s", phone, hex);
    if (written < 0 || (size_t)written >= sizeof(cmd)) {
        printf("[DTU] sms cmd too long\r\n");
        return ERRCODE_FAIL;
    }

    return uart_dtu_send_command(cmd);
}
