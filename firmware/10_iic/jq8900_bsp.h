#ifndef _JQ8900_BSP_H_

#define _JQ8900_BSP_H_



#include <stdint.h>

#include <stdbool.h>



#ifndef CONFIG_JQ8900_VPP_GPIO

#define CONFIG_JQ8900_VPP_GPIO  12

#endif

#ifndef CONFIG_JQ8900_BUSY_GPIO

#define CONFIG_JQ8900_BUSY_GPIO 13

#endif



/* Extend with more triggers later (cloud, MQTT, ...). */

#define JQ8900_EVENT_FALL_ALARM     (1U << 0)

#define JQ8900_EVENT_SLE_KEY        (1U << 1)

#define JQ8900_EVENT_ALL            (JQ8900_EVENT_FALL_ALARM | JQ8900_EVENT_SLE_KEY)



#define JQ8900_TRACK_FALL           1

#define JQ8900_TRACK_SLE_KEY        2



#define JQ8900_CMD_CLEAR            0x0A

#define JQ8900_CMD_SELECT           0x0B

#define JQ8900_CMD_PLAY             0x11

#define JQ8900_CMD_STOP             0x13

#define JQ8900_CMD_SET_VOLUME       0x0C



/* 原理.txt: guide low >=2ms, recommend 4ms; byte gap >=10ms. */

#define JQ8900_START_HIGH_US        1000

#define JQ8900_START_LOW_US         4000

#define JQ8900_BIT1_HIGH_US         600

#define JQ8900_BIT1_LOW_US          250

#define JQ8900_BIT0_HIGH_US         250

#define JQ8900_BIT0_LOW_US          600

#define JQ8900_BYTE_GAP_TICKS       3

#define JQ8900_MODULE_READY_MS      300

#define JQ8900_BUSY_WAIT_MS         3000

#define JQ8900_BUSY_START_WAIT_MS   500

#define JQ8900_BUSY_LOW_STABLE_MS   250

#define JQ8900_PLAY_MIN_HOLD_MS     2500

#define JQ8900_PLAYBACK_WAIT_MS     120000

#define JQ8900_DEFAULT_VOLUME       30

#define JQ8900_FALL_DEBOUNCE_SAMPLES  15



void JQ8900_EarlyPinInit(void);

void JQ8900_TaskStart(void);

void JQ8900_PostEvent(uint32_t events);

bool JQ8900_CanPostFall(void);

bool JQ8900_CanPostSleKey(void);

bool JQ8900_IsBusy(void);



#endif

