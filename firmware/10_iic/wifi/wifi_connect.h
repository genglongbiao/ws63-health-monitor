#ifndef WIFI_CONNECT_H
#define WIFI_CONNECT_H

#include "errcode.h"
#include "config/app_config.h"
#include <stdbool.h>
#include <stdint.h>

errcode_t wifi_connect(void);
errcode_t wifi_try_connect(uint32_t max_rounds);
bool wifi_has_ip(void);

#endif
