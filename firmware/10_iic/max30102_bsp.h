#ifndef MAX30102_BSP_H
#define MAX30102_BSP_H

#include <stdbool.h>
#include <stdint.h>

#ifndef CONFIG_MAX30102_INT_GPIO
#define CONFIG_MAX30102_INT_GPIO    2
#endif

typedef struct {
    int hr;
    int spo2;
    bool hr_valid;
    bool spo2_valid;
} max30102_live_t;

void MAX30102_TaskStart(void);
void max30102_get_live(max30102_live_t *out);

#endif
