#ifndef LIGHT_LED_BSP_H
#define LIGHT_LED_BSP_H

#include <stdbool.h>
#include <stdint.h>

#include "errcode.h"

/* 光敏 DO: GPIO14（原 DHT11 DATA，board pin 8） */
#ifndef CONFIG_LIGHT_SENSOR_GPIO
#define CONFIG_LIGHT_SENSOR_GPIO      14
#endif

#ifndef CONFIG_LIGHT_SENSOR_PIN_MODE
#define CONFIG_LIGHT_SENSOR_PIN_MODE  0
#endif

/* 3W LED S: GPIO10, board Pin 34 */
#ifndef CONFIG_LED_CTRL_GPIO
#define CONFIG_LED_CTRL_GPIO          10
#endif

#ifndef CONFIG_LED_CTRL_PIN_MODE
#define CONFIG_LED_CTRL_PIN_MODE      0
#endif

#ifndef CONFIG_LED_ACTIVE_HIGH
#define CONFIG_LED_ACTIVE_HIGH        1   /* 1: S 高电平亮 */
#endif

#ifndef CONFIG_LIGHT_SENSOR_DARK_IS_LOW
#define CONFIG_LIGHT_SENSOR_DARK_IS_LOW 0   /* 0: 暗=DO 高 */
#endif

#define LIGHT_LED_POLL_MS             200
#define LIGHT_LED_DEBOUNCE_COUNT      3
#define LIGHT_LED_STATUS_LOG_MS       3000

void LightLed_EarlyPinInit(void);
errcode_t LightLed_Init(void);
void LightLed_Set(bool on);
bool LightLed_IsOn(void);
bool LightLed_IsDark(void);
void LightLed_TaskStart(void);

#endif
