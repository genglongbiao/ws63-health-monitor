#include "dht11_bsp.h"

#include "cmsis_os2.h"
#include "common_def.h"
#include "soc_osal.h"
#include "pinctrl.h"
#include "gpio.h"
#include "gpio_porting.h"
#include "tcxo.h"
#include "../../../../drivers/drivers/hal/gpio/v150/hal_gpio_v150.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define DHT11_BITS                   40
#define DHT11_BYTES                  5
#define DHT11_RESET_LOW_MS           20
#define DHT11_RETRY_COUNT            3
#define DHT11_RETRY_DELAY_TICKS      220
#define DHT11_BIT_THRESHOLD_US       40

static dht11_result_t dht11_disable_input_debounce(pin_t pin)
{
    uint32_t channel;
    uint32_t group;
    uint32_t group_pin;

    if (hal_gpio_v150_pin_info_get(pin, &channel, &group, &group_pin) != ERRCODE_SUCC) {
        return DHT11_ERR_GPIO;
    }

    hal_gpio_gpio_int_debounce_set_bit(channel, group, group_pin, HAL_GPIO_DEBOUNCE_DISABLED);
    return DHT11_OK;
}

static dht11_result_t dht11_release_bus(pin_t pin)
{
    uint32_t channel;
    uint32_t group;
    uint32_t group_pin;

    if (hal_gpio_v150_pin_info_get(pin, &channel, &group, &group_pin) != ERRCODE_SUCC) {
        return DHT11_ERR_GPIO;
    }

    hal_gpio_gpio_int_debounce_set_bit(channel, group, group_pin, HAL_GPIO_DEBOUNCE_DISABLED);
    hal_gpio_gpio_sw_oen_set_bit(channel, group, group_pin, HAL_GPIO_DIRECTION_INPUT);
    return DHT11_OK;
}

static dht11_result_t dht11_wait_level(gpio_level_t level, uint32_t timeout_us)
{
    uint64_t start = uapi_tcxo_get_us();

    while ((uint32_t)(uapi_tcxo_get_us() - start) <= timeout_us) {
        if (uapi_gpio_get_val(CONFIG_DHT11_DATA_GPIO) == level) {
            return DHT11_OK;
        }
    }

    return DHT11_ERR_TIMEOUT;
}

static dht11_result_t dht11_measure_high_us(uint32_t *width_us)
{
    dht11_result_t ret = dht11_wait_level(GPIO_LEVEL_HIGH, 120);
    if (ret != DHT11_OK) {
        return DHT11_ERR_EDGE_COUNT;
    }

    uint64_t start = uapi_tcxo_get_us();
    ret = dht11_wait_level(GPIO_LEVEL_LOW, 180);
    if (ret != DHT11_OK) {
        return DHT11_ERR_EDGE_COUNT;
    }

    *width_us = (uint32_t)(uapi_tcxo_get_us() - start);
    return DHT11_OK;
}

static dht11_result_t dht11_send_start_signal(void)
{
    (void)uapi_gpio_disable_interrupt(CONFIG_DHT11_DATA_GPIO);
    uapi_pin_set_pull(CONFIG_DHT11_DATA_GPIO, PIN_PULL_TYPE_UP);

    if (uapi_gpio_set_dir(CONFIG_DHT11_DATA_GPIO, GPIO_DIRECTION_OUTPUT) != ERRCODE_SUCC) {
        return DHT11_ERR_GPIO;
    }
    if (uapi_gpio_set_val(CONFIG_DHT11_DATA_GPIO, GPIO_LEVEL_LOW) != ERRCODE_SUCC) {
        return DHT11_ERR_GPIO;
    }

    osal_msleep(DHT11_RESET_LOW_MS);

    return dht11_release_bus(CONFIG_DHT11_DATA_GPIO);
}

static bool dht11_checksum_ok(const uint8_t raw[DHT11_BYTES])
{
    uint8_t sum = (uint8_t)(raw[0] + raw[1] + raw[2] + raw[3]);
    return sum == raw[4];
}

static dht11_result_t dht11_read_once(dht11_data_t *data)
{
    dht11_result_t ret = dht11_send_start_signal();
    if (ret != DHT11_OK) {
        data->edge_count = 0;
        return ret;
    }

    ret = dht11_wait_level(GPIO_LEVEL_LOW, 1000);
    if (ret != DHT11_OK) {
        return DHT11_ERR_RESP_LOW;
    }

    ret = dht11_wait_level(GPIO_LEVEL_HIGH, 220);
    if (ret != DHT11_OK) {
        return DHT11_ERR_RESP_HIGH;
    }

    ret = dht11_wait_level(GPIO_LEVEL_LOW, 220);
    if (ret != DHT11_OK) {
        return DHT11_ERR_DATA_START;
    }

    uint8_t raw[DHT11_BYTES] = {0};
    for (uint32_t bit = 0; bit < DHT11_BITS; bit++) {
        uint32_t width;
        ret = dht11_measure_high_us(&width);
        if (ret != DHT11_OK) {
            data->edge_count = bit * 2U;
            return ret;
        }

        raw[bit / 8U] <<= 1U;
        if (width >= DHT11_BIT_THRESHOLD_US) {
            raw[bit / 8U] |= 1U;
        }
    }

    data->edge_count = 80;
    memcpy(data->raw, raw, sizeof(data->raw));
    data->humidity_int = raw[0];
    data->humidity_dec = raw[1];
    data->temperature_int = raw[2];
    data->temperature_dec = raw[3];
    data->checksum = raw[4];

    return dht11_checksum_ok(raw) ? DHT11_OK : DHT11_ERR_CHECKSUM;
}

dht11_result_t DHT11_Init(void)
{
    uapi_gpio_init();
    gpio_select_core(CONFIG_DHT11_DATA_GPIO, CORES_APPS_CORE);
    uapi_pin_set_mode(CONFIG_DHT11_DATA_GPIO, HAL_PIO_FUNC_GPIO);
    uapi_pin_set_pull(CONFIG_DHT11_DATA_GPIO, PIN_PULL_TYPE_UP);

    if (uapi_gpio_set_dir(CONFIG_DHT11_DATA_GPIO, GPIO_DIRECTION_INPUT) != ERRCODE_SUCC) {
        return DHT11_ERR_GPIO;
    }
    if (dht11_disable_input_debounce(CONFIG_DHT11_DATA_GPIO) != DHT11_OK) {
        return DHT11_ERR_GPIO;
    }

    (void)uapi_gpio_disable_interrupt(CONFIG_DHT11_DATA_GPIO);
    return DHT11_OK;
}

dht11_result_t DHT11_Read(dht11_data_t *data)
{
    dht11_result_t last_ret = DHT11_ERR_TIMEOUT;

    if (data == NULL) {
        return DHT11_ERR_GPIO;
    }

    memset(data, 0, sizeof(*data));

    for (uint32_t retry = 0; retry < DHT11_RETRY_COUNT; retry++) {
        last_ret = dht11_read_once(data);
        if (last_ret == DHT11_OK) {
            return DHT11_OK;
        }
        osDelay(DHT11_RETRY_DELAY_TICKS);
    }

    return last_ret;
}

const char *DHT11_ErrorString(dht11_result_t ret)
{
    switch (ret) {
        case DHT11_OK:
            return "OK";
        case DHT11_ERR_GPIO:
            return "GPIO";
        case DHT11_ERR_ISR:
            return "ISR";
        case DHT11_ERR_TIMEOUT:
            return "TIMEOUT";
        case DHT11_ERR_EDGE_COUNT:
            return "EDGE_COUNT";
        case DHT11_ERR_CHECKSUM:
            return "CHECKSUM";
        case DHT11_ERR_RESP_LOW:
            return "RESP_LOW";
        case DHT11_ERR_RESP_HIGH:
            return "RESP_HIGH";
        case DHT11_ERR_DATA_START:
            return "DATA_START";
        default:
            return "UNKNOWN";
    }
}
