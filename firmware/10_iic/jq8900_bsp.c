#include "soc_osal.h"

#include "cmsis_os2.h"

#include "common_def.h"

#include "pinctrl.h"

#include "gpio.h"

#include "gpio_porting.h"

#include <stdint.h>

#include <stdbool.h>

#include <stdio.h>

#include "jq8900_bsp.h"



#define JQ8900_LOG          "[JQ8900]"

#define JQ8900_TASK_STACK   0x1000



static osEventFlagsId_t g_jq8900_events;

static osMutexId_t g_jq8900_play_mutex;



static void jq8900_delay_us(uint32_t us)

{

    osal_udelay(us);

}



static void jq8900_vpp_set(gpio_level_t level)

{

    (void)uapi_gpio_set_val(CONFIG_JQ8900_VPP_GPIO, level);

}



static void jq8900_init_pin(void)

{

    gpio_select_core(CONFIG_JQ8900_VPP_GPIO, CORES_APPS_CORE);

    gpio_select_core(CONFIG_JQ8900_BUSY_GPIO, CORES_APPS_CORE);



    uapi_pin_set_mode(CONFIG_JQ8900_VPP_GPIO, HAL_PIO_FUNC_GPIO);

    uapi_pin_set_pull(CONFIG_JQ8900_VPP_GPIO, PIN_PULL_TYPE_STRONG_UP);

    uapi_gpio_set_dir(CONFIG_JQ8900_VPP_GPIO, GPIO_DIRECTION_OUTPUT);

    uapi_gpio_set_val(CONFIG_JQ8900_VPP_GPIO, GPIO_LEVEL_HIGH);



    uapi_pin_set_mode(CONFIG_JQ8900_BUSY_GPIO, HAL_PIO_FUNC_GPIO);

    uapi_pin_set_pull(CONFIG_JQ8900_BUSY_GPIO, PIN_PULL_TYPE_DISABLE);

    uapi_gpio_set_dir(CONFIG_JQ8900_BUSY_GPIO, GPIO_DIRECTION_INPUT);

}



void JQ8900_EarlyPinInit(void)

{

    jq8900_init_pin();

    printf("%s early pin init, VPP=%d idle high\r\n", JQ8900_LOG, CONFIG_JQ8900_VPP_GPIO);

}



static void jq8900_send_byte(uint8_t addr)

{

    uint32_t irq = osal_irq_lock();



    jq8900_vpp_set(GPIO_LEVEL_HIGH);

    jq8900_delay_us(JQ8900_START_HIGH_US);

    jq8900_vpp_set(GPIO_LEVEL_LOW);

    jq8900_delay_us(JQ8900_START_LOW_US);



    for (uint8_t i = 0; i < 8; i++) {

        jq8900_vpp_set(GPIO_LEVEL_HIGH);

        if (addr & 0x01) {

            jq8900_delay_us(JQ8900_BIT1_HIGH_US);

            jq8900_vpp_set(GPIO_LEVEL_LOW);

            jq8900_delay_us(JQ8900_BIT1_LOW_US);

        } else {

            jq8900_delay_us(JQ8900_BIT0_HIGH_US);

            jq8900_vpp_set(GPIO_LEVEL_LOW);

            jq8900_delay_us(JQ8900_BIT0_LOW_US);

        }

        addr >>= 1;

    }



    jq8900_vpp_set(GPIO_LEVEL_HIGH);

    osal_irq_restore(irq);

}



static void jq8900_gap(void)

{

    osDelay(JQ8900_BYTE_GAP_TICKS);

}



static void jq8900_stop(void)

{

    jq8900_send_byte(JQ8900_CMD_STOP);

    jq8900_gap();

}



static void jq8900_set_volume(uint8_t vol)

{

    if (vol > 30) {

        vol = 30;

    }



    jq8900_send_byte(JQ8900_CMD_CLEAR);

    jq8900_gap();

    jq8900_send_byte((uint8_t)(vol / 10));

    jq8900_gap();

    jq8900_send_byte((uint8_t)(vol % 10));

    jq8900_gap();

    jq8900_send_byte(JQ8900_CMD_SET_VOLUME);

    jq8900_gap();

    jq8900_send_byte(JQ8900_CMD_CLEAR);

    jq8900_gap();

}



bool JQ8900_IsBusy(void)

{

    return uapi_gpio_get_val(CONFIG_JQ8900_BUSY_GPIO) == GPIO_LEVEL_HIGH;

}



static void jq8900_stop_wait_idle(void)

{

    uint32_t wait_ms = 0;



    if (!JQ8900_IsBusy()) {

        return;

    }



    jq8900_stop();

    while (JQ8900_IsBusy() && (wait_ms < JQ8900_BUSY_WAIT_MS)) {

        osDelay(1);

        wait_ms++;

    }



    if (JQ8900_IsBusy()) {

        printf("%s stop wait timeout, busy=%d\r\n", JQ8900_LOG, 1);

    }

}



static void jq8900_module_reset(void)

{

    osDelay(JQ8900_MODULE_READY_MS);

    jq8900_set_volume(JQ8900_DEFAULT_VOLUME);

    printf("%s module reset done, busy=%d\r\n", JQ8900_LOG, JQ8900_IsBusy() ? 1 : 0);

}



static void jq8900_prepare_for_play(void)

{

    jq8900_init_pin();



    if (JQ8900_IsBusy()) {

        jq8900_stop_wait_idle();

    }



    jq8900_send_byte(JQ8900_CMD_CLEAR);

    jq8900_gap();

}



static void jq8900_play_track(uint16_t track)

{

    uint8_t digits[5];

    uint16_t num = track;



    jq8900_prepare_for_play();



    for (int i = 4; i >= 0; i--) {

        digits[i] = (uint8_t)(num % 10);

        num /= 10;

    }



    for (int i = 0; i < 5; i++) {

        jq8900_send_byte(digits[i]);

        jq8900_gap();

    }



    jq8900_send_byte(JQ8900_CMD_SELECT);

    jq8900_gap();

    jq8900_send_byte(JQ8900_CMD_PLAY);

}



static void jq8900_wait_playback_done(void)
{
    uint32_t wait_ms = 0;
    uint32_t low_stable_ms = 0;

    while (!JQ8900_IsBusy() && (wait_ms < JQ8900_BUSY_START_WAIT_MS)) {
        osDelay(10);
        wait_ms += 10;
    }

    if (!JQ8900_IsBusy()) {
        printf("%s playback busy never high, min hold %ums\r\n",
            JQ8900_LOG, (unsigned)JQ8900_PLAY_MIN_HOLD_MS);
        while (wait_ms < JQ8900_PLAY_MIN_HOLD_MS) {
            osDelay(10);
            wait_ms += 10;
        }
        return;
    }

    wait_ms = 0;
    while (wait_ms < JQ8900_PLAYBACK_WAIT_MS) {
        if (JQ8900_IsBusy()) {
            low_stable_ms = 0;
        } else {
            low_stable_ms += 10;
            if (low_stable_ms >= JQ8900_BUSY_LOW_STABLE_MS) {
                return;
            }
        }

        osDelay(10);
        wait_ms += 10;
    }

    printf("%s playback wait timeout, busy=%d\r\n", JQ8900_LOG, JQ8900_IsBusy() ? 1 : 0);
}



static bool jq8900_can_post(uint32_t event_bit)
{
    if (g_jq8900_events == NULL || g_jq8900_play_mutex == NULL) {
        return false;
    }

    if ((osEventFlagsGet(g_jq8900_events) & event_bit) != 0) {
        return false;
    }

    if (osMutexAcquire(g_jq8900_play_mutex, 0) != osOK) {
        return false;
    }

    (void)osMutexRelease(g_jq8900_play_mutex);
    return true;
}

bool JQ8900_CanPostFall(void)
{
    return jq8900_can_post(JQ8900_EVENT_FALL_ALARM);
}

bool JQ8900_CanPostSleKey(void)
{
    return jq8900_can_post(JQ8900_EVENT_SLE_KEY);
}



void JQ8900_PostEvent(uint32_t events)

{

    if (g_jq8900_events != NULL && events != 0) {

        (void)osEventFlagsSet(g_jq8900_events, events);

    }

}



static void jq8900_task(void *arg)

{

    unused(arg);



    jq8900_init_pin();

    jq8900_module_reset();

    printf("%s task ready, VPP=%d BUSY=%d, busy_gpio=%d, ready_delay=%ums\r\n",

        JQ8900_LOG, CONFIG_JQ8900_VPP_GPIO, CONFIG_JQ8900_BUSY_GPIO,

        JQ8900_IsBusy() ? 1 : 0, (unsigned)JQ8900_MODULE_READY_MS);



    while (1) {

        uint32_t flags = osEventFlagsWait(g_jq8900_events,

            JQ8900_EVENT_ALL,

            osFlagsWaitAny | osFlagsNoClear,

            osWaitForever);



        if ((flags & JQ8900_EVENT_ALL) == 0) {

            continue;

        }



        (void)osMutexAcquire(g_jq8900_play_mutex, osWaitForever);



        if ((flags & JQ8900_EVENT_FALL_ALARM) != 0) {

            (void)osEventFlagsClear(g_jq8900_events, JQ8900_EVENT_FALL_ALARM);

            printf("%s fall play start, busy=%d\r\n", JQ8900_LOG, JQ8900_IsBusy() ? 1 : 0);

            jq8900_play_track(JQ8900_TRACK_FALL);

            osDelay(5);

            printf("%s fall play sent, busy=%d\r\n", JQ8900_LOG, JQ8900_IsBusy() ? 1 : 0);

            jq8900_wait_playback_done();

            printf("%s fall play done, busy=%d\r\n", JQ8900_LOG, JQ8900_IsBusy() ? 1 : 0);

        } else if ((flags & JQ8900_EVENT_SLE_KEY) != 0) {

            (void)osEventFlagsClear(g_jq8900_events, JQ8900_EVENT_SLE_KEY);

            printf("%s sle key play start, busy=%d\r\n", JQ8900_LOG, JQ8900_IsBusy() ? 1 : 0);

            jq8900_play_track(JQ8900_TRACK_SLE_KEY);

            osDelay(5);

            printf("%s sle key play sent, busy=%d\r\n", JQ8900_LOG, JQ8900_IsBusy() ? 1 : 0);

        }



        (void)osMutexRelease(g_jq8900_play_mutex);

    }

}



void JQ8900_TaskStart(void)

{

    if (g_jq8900_events == NULL) {

        g_jq8900_events = osEventFlagsNew(NULL);

        if (g_jq8900_events == NULL) {

            printf("%s event flags create failed\r\n", JQ8900_LOG);

            return;

        }

    }



    if (g_jq8900_play_mutex == NULL) {

        g_jq8900_play_mutex = osMutexNew(NULL);

        if (g_jq8900_play_mutex == NULL) {

            printf("%s play mutex create failed\r\n", JQ8900_LOG);

            return;

        }

    }



    osThreadAttr_t attr = {0};

    attr.name = "jq8900_task";

    attr.stack_size = JQ8900_TASK_STACK;

    attr.priority = osPriorityBelowNormal;



    if (osThreadNew((osThreadFunc_t)jq8900_task, NULL, &attr) != NULL) {

        printf("%s jq8900_task create ok\r\n", JQ8900_LOG);

    }

}


