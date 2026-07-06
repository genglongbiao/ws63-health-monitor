#include "light_led_bsp.h"

#include "cmsis_os2.h"
#include "common_def.h"
#include "gpio.h"
#include "gpio_porting.h"
#include "pinctrl.h"
#include "../../../../drivers/drivers/hal/gpio/v150/hal_gpio_v150.h"

#include <stdio.h>

#define LIGHT_LED_LOG           "[LIGHT_LED]"
#define LIGHT_LED_TASK_STACK    0x800
#define LOS_TICKS_PER_SEC       100
#define MS_TO_TICKS(ms)         ((uint32_t)(((ms) * LOS_TICKS_PER_SEC) / 1000U))
#define LIGHT_LED_POLL_TICKS    MS_TO_TICKS(LIGHT_LED_POLL_MS)
#define LIGHT_LED_STATUS_TICKS  MS_TO_TICKS(LIGHT_LED_STATUS_LOG_MS)

static bool g_led_on = false;
static int g_last_do = -1;

static bool light_sensor_is_dark_level(gpio_level_t level)
{
#if CONFIG_LIGHT_SENSOR_DARK_IS_LOW
    return level == GPIO_LEVEL_LOW;
#else
    return level == GPIO_LEVEL_HIGH;
#endif
}

static gpio_level_t light_led_on_level(void)
{
#if CONFIG_LED_ACTIVE_HIGH
    return GPIO_LEVEL_HIGH;
#else
    return GPIO_LEVEL_LOW;
#endif
}

static gpio_level_t light_led_off_level(void)
{
    return (light_led_on_level() == GPIO_LEVEL_HIGH) ? GPIO_LEVEL_LOW : GPIO_LEVEL_HIGH;
}

static void light_sensor_disable_debounce(pin_t pin)
{
    uint32_t channel;
    uint32_t group;
    uint32_t group_pin;

    if (hal_gpio_v150_pin_info_get(pin, &channel, &group, &group_pin) != ERRCODE_SUCC) {
        return;
    }
    hal_gpio_gpio_int_debounce_set_bit(channel, group, group_pin, HAL_GPIO_DEBOUNCE_DISABLED);
}

static void light_led_init_sensor(void)
{
    pin_t pin = CONFIG_LIGHT_SENSOR_GPIO;

    gpio_select_core(pin, CORES_APPS_CORE);
    uapi_pin_set_mode(pin, (pin_mode_t)CONFIG_LIGHT_SENSOR_PIN_MODE);
    uapi_pin_set_pull(pin, PIN_PULL_TYPE_DISABLE);
    uapi_gpio_set_dir(pin, GPIO_DIRECTION_INPUT);
    light_sensor_disable_debounce(pin);
}

static void light_led_init_output(void)
{
    pin_t pin = CONFIG_LED_CTRL_GPIO;

    gpio_select_core(pin, CORES_APPS_CORE);
    uapi_pin_set_mode(pin, (pin_mode_t)CONFIG_LED_CTRL_PIN_MODE);
    uapi_pin_set_ds(pin, PIN_DS_7);
    uapi_pin_set_pull(pin, PIN_PULL_TYPE_DISABLE);
    uapi_gpio_set_dir(pin, GPIO_DIRECTION_OUTPUT);
    uapi_gpio_set_val(pin, light_led_off_level());
}

static void light_led_boot_self_test(void)
{
    printf("%s self-test: LED ON 2s (board LED should light)\r\n", LIGHT_LED_LOG);
    uapi_gpio_set_val(CONFIG_LED_CTRL_GPIO, light_led_on_level());
    g_led_on = true;
    osDelay(MS_TO_TICKS(2000));

    printf("%s self-test: LED OFF 2s\r\n", LIGHT_LED_LOG);
    uapi_gpio_set_val(CONFIG_LED_CTRL_GPIO, light_led_off_level());
    g_led_on = false;
    osDelay(MS_TO_TICKS(2000));

    int sensor_do = uapi_gpio_get_val(CONFIG_LIGHT_SENSOR_GPIO);
    printf("%s self-test done, DO=%d (cover->expect 1)\r\n", LIGHT_LED_LOG, sensor_do);
}

void LightLed_EarlyPinInit(void)
{
    light_led_init_sensor();
    light_led_init_output();
    g_led_on = false;
    printf("%s init sensor=GPIO%d mode=%d, led=GPIO%d active_%s\r\n",
        LIGHT_LED_LOG, CONFIG_LIGHT_SENSOR_GPIO, CONFIG_LIGHT_SENSOR_PIN_MODE,
        CONFIG_LED_CTRL_GPIO, CONFIG_LED_ACTIVE_HIGH ? "high" : "low");
}

errcode_t LightLed_Init(void)
{
    light_led_boot_self_test();
    return ERRCODE_SUCC;
}

void LightLed_Set(bool on)
{
    gpio_level_t level = on ? light_led_on_level() : light_led_off_level();

    if (on == g_led_on) {
        return;
    }
    uapi_gpio_set_val(CONFIG_LED_CTRL_GPIO, level);
    g_led_on = on;
}

bool LightLed_IsOn(void)
{
    return g_led_on;
}

bool LightLed_IsDark(void)
{
    return light_sensor_is_dark_level(uapi_gpio_get_val(CONFIG_LIGHT_SENSOR_GPIO));
}

static void light_led_warn_do_change(int sensor_do)
{
    if (g_last_do == sensor_do) {
        return;
    }
    g_last_do = sensor_do;
    printf("%s DO changed to %d\r\n", LIGHT_LED_LOG, sensor_do);
}

static void light_led_task(void *arg)
{
    unused(arg);

    (void)LightLed_Init();

    uint8_t dark_cnt = 0;
    uint8_t bright_cnt = 0;
    uint32_t status_tick = 0;

    while (1) {
        int sensor_do = uapi_gpio_get_val(CONFIG_LIGHT_SENSOR_GPIO);
        bool dark = light_sensor_is_dark_level((gpio_level_t)sensor_do);

        if (dark) {
            bright_cnt = 0;
            if (dark_cnt < LIGHT_LED_DEBOUNCE_COUNT) {
                dark_cnt++;
            }
        } else {
            dark_cnt = 0;
            if (bright_cnt < LIGHT_LED_DEBOUNCE_COUNT) {
                bright_cnt++;
            }
        }

        if (dark_cnt >= LIGHT_LED_DEBOUNCE_COUNT && !g_led_on) {
            LightLed_Set(true);
            printf("%s dark DO=%d -> LED ON\r\n", LIGHT_LED_LOG, sensor_do);
        } else if (bright_cnt >= LIGHT_LED_DEBOUNCE_COUNT && g_led_on) {
            LightLed_Set(false);
            printf("%s bright DO=%d -> LED OFF\r\n", LIGHT_LED_LOG, sensor_do);
        }

        status_tick += LIGHT_LED_POLL_TICKS;
        if (status_tick >= LIGHT_LED_STATUS_TICKS) {
            printf("%s status DO=%d dark=%d led=%d\r\n",
                LIGHT_LED_LOG, sensor_do, dark ? 1 : 0, g_led_on ? 1 : 0);
            light_led_warn_do_change(sensor_do);
            status_tick = 0;
        }

        osDelay(LIGHT_LED_POLL_TICKS);
    }
}

void LightLed_TaskStart(void)
{
    osThreadAttr_t attr = {0};
    attr.name = "light_led_task";
    attr.stack_size = LIGHT_LED_TASK_STACK;
    attr.priority = osPriorityAboveNormal;

    if (osThreadNew((osThreadFunc_t)light_led_task, NULL, &attr) != NULL) {
        printf("%s task create ok\r\n", LIGHT_LED_LOG);
    } else {
        printf("%s task create failed\r\n", LIGHT_LED_LOG);
    }
}
