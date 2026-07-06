#ifndef _DHT11_BSP_H_
#define _DHT11_BSP_H_

#include <stdint.h>

#ifndef CONFIG_DHT11_DATA_GPIO
#define CONFIG_DHT11_DATA_GPIO 14
#endif

typedef struct {
    uint8_t humidity_int;
    uint8_t humidity_dec;
    uint8_t temperature_int;
    uint8_t temperature_dec;
    uint8_t checksum;
    uint32_t edge_count;
    uint8_t raw[5];
} dht11_data_t;

typedef enum {
    DHT11_OK = 0,
    DHT11_ERR_GPIO = -1,
    DHT11_ERR_ISR = -2,
    DHT11_ERR_TIMEOUT = -3,
    DHT11_ERR_EDGE_COUNT = -4,
    DHT11_ERR_CHECKSUM = -5,
    DHT11_ERR_RESP_LOW = -6,
    DHT11_ERR_RESP_HIGH = -7,
    DHT11_ERR_DATA_START = -8,
} dht11_result_t;

dht11_result_t DHT11_Init(void);
dht11_result_t DHT11_Read(dht11_data_t *data);
const char *DHT11_ErrorString(dht11_result_t ret);

#endif
