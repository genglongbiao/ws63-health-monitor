/**
 * External button on key board: debounce and send "get" via SLE write.
 */
#include "cmsis_os2.h"
#include "common_def.h"
#include "soc_osal.h"
#include "pinctrl.h"
#include "gpio.h"
#include "sle_key.h"
#include "sle_uart_client/sle_uart_client.h"
#include "sle_ssap_client.h"
#include <stdio.h>

#define SLE_KEY_LOG                 "[sle key]"
#define SLE_KEY_STACK_SIZE          0x1000
#define SLE_KEY_DEBOUNCE_MS         40
#define SLE_KEY_COOLDOWN_MS         200
#define SLE_KEY_CMD                 "get"
#define SLE_KEY_CMD_LEN             3

/* Required by sle_uart_client.c enable callback; key board sends via GPIO only. */
void sle_uart_notification_cb(uint8_t client_id, uint16_t conn_id, ssapc_handle_value_t *data, errcode_t status)
{
    unused(client_id);
    unused(conn_id);
    unused(data);
    unused(status);
}

void sle_uart_indication_cb(uint8_t client_id, uint16_t conn_id, ssapc_handle_value_t *data, errcode_t status)
{
    unused(client_id);
    unused(conn_id);
    unused(data);
    unused(status);
}

static volatile bool g_key_pending = false;

static void gpio_key_callback(pin_t pin, uintptr_t param)
{
    unused(pin);
    unused(param);
    g_key_pending = true;
}

static bool sle_key_is_ready(void)
{
    ssapc_write_param_t *param = get_g_sle_uart_send_param();
    return (param != NULL) && (param->handle != 0);
}

static errcode_t sle_key_send_get(void)
{
    ssapc_write_param_t *param = get_g_sle_uart_send_param();
    uint16_t conn_id = get_g_sle_uart_conn_id();

    if (!sle_key_is_ready()) {
        return ERRCODE_FAIL;
    }

    param->data_len = SLE_KEY_CMD_LEN;
    param->data = (uint8_t *)SLE_KEY_CMD;
    param->type = SSAP_PROPERTY_TYPE_VALUE;

    return ssapc_write_req(0, conn_id, param);
}

static void sle_key_button_task(void *arg)
{
    unused(arg);

    uapi_gpio_init();
    uapi_pin_set_mode(CONFIG_SLE_KEY_BUTTON_GPIO, HAL_PIO_FUNC_GPIO);
    uapi_pin_set_pull(CONFIG_SLE_KEY_BUTTON_GPIO, PIN_PULL_TYPE_UP);
    gpio_select_core(CONFIG_SLE_KEY_BUTTON_GPIO, CORES_APPS_CORE);
    uapi_gpio_set_dir(CONFIG_SLE_KEY_BUTTON_GPIO, GPIO_DIRECTION_INPUT);

    errcode_t ret = uapi_gpio_register_isr_func(CONFIG_SLE_KEY_BUTTON_GPIO, GPIO_INTERRUPT_FALLING_EDGE,
        gpio_key_callback);
    if (ret != ERRCODE_SUCC) {
        printf("%s register button ISR failed: %d\r\n", SLE_KEY_LOG, ret);
        return;
    }

    printf("%s button task ready, GPIO %d\r\n", SLE_KEY_LOG, CONFIG_SLE_KEY_BUTTON_GPIO);

    while (1) {
        if (!g_key_pending) {
            osDelay(10);
            continue;
        }

        g_key_pending = false;
        osDelay(SLE_KEY_DEBOUNCE_MS);

        if (uapi_gpio_get_val(CONFIG_SLE_KEY_BUTTON_GPIO) != GPIO_LEVEL_LOW) {
            continue;
        }

        if (!sle_key_is_ready()) {
            ssapc_write_param_t *param = get_g_sle_uart_send_param();
            printf("%s SLE not ready (conn_id=%u handle=%u), ignore press\r\n",
                SLE_KEY_LOG, get_g_sle_uart_conn_id(), param != NULL ? param->handle : 0);
            while (uapi_gpio_get_val(CONFIG_SLE_KEY_BUTTON_GPIO) == GPIO_LEVEL_LOW) {
                osDelay(10);
            }
            continue;
        }

        ret = sle_key_send_get();
        if (ret == ERRCODE_SUCC) {
            printf("%s sent \"%s\" to master\r\n", SLE_KEY_LOG, SLE_KEY_CMD);
        } else {
            printf("%s send failed: %d\r\n", SLE_KEY_LOG, ret);
        }

        while (uapi_gpio_get_val(CONFIG_SLE_KEY_BUTTON_GPIO) == GPIO_LEVEL_LOW) {
            osDelay(10);
        }
        osDelay(SLE_KEY_COOLDOWN_MS);
    }
}

void sle_key_button_task_start(void)
{
    osThreadAttr_t attr = {0};
    attr.name = "sle_key_button";
    attr.stack_size = SLE_KEY_STACK_SIZE;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)sle_key_button_task, NULL, &attr) != NULL) {
        printf("%s sle_key_button create ok\r\n", SLE_KEY_LOG);
    }
}
