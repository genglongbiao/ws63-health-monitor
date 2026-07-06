#ifndef UART_DTU_TRANSPORT_H
#define UART_DTU_TRANSPORT_H

#include "errcode.h"

errcode_t uart_dtu_init(void);
errcode_t uart_dtu_send(const char *payload);
errcode_t uart_dtu_send_command(const char *cmd);
errcode_t uart_dtu_sms_init(void);
errcode_t uart_dtu_send_sms(const char *phone, const char *text);

#endif
