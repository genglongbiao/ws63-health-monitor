/**
 * SLE master (server + UART1 log) / key (client) board integration for 10_iic.
 */
#include "cmsis_os2.h"
#include "common_def.h"
#include "soc_osal.h"
#include "sle_board.h"
#include "securec.h"
#include <string.h>

#if defined(CONFIG_BOARD_ROLE_MASTER)

#include "sle_uart_server/sle_uart_server.h"
#include "sle_uart_server/sle_uart_server_adv.h"
#include "sle_device_discovery.h"
#include "sle_errcode.h"
#include "jq8900_bsp.h"

#define SLE_MASTER_LOG              "[sle master]"
#define SLE_KEY_CMD                 "get"
#define SLE_KEY_CMD_LEN             3
#define SLE_UART_SERVER_DELAY_MS    2000
#define SLE_ADV_HANDLE_DEFAULT      1
#define SLE_UART_SERVER_MSG_QUEUE_LEN       5
#define SLE_UART_SERVER_MSG_QUEUE_MAX_SIZE  32
#define SLE_UART_SERVER_QUEUE_DELAY         0xFFFFFFFF
#define SLE_UART_TASK_STACK_SIZE    0x1200

static unsigned long g_sle_uart_server_msgqueue_id;

static void ssaps_server_read_request_cbk(uint8_t server_id, uint16_t conn_id, ssaps_req_read_cb_t *read_cb_para,
    errcode_t status)
{
    unused(server_id);
    unused(conn_id);
    unused(read_cb_para);
    unused(status);
}

static void ssaps_server_write_request_cbk(uint8_t server_id, uint16_t conn_id, ssaps_req_write_cb_t *write_cb_para,
    errcode_t status)
{
    unused(server_id);
    unused(conn_id);
    unused(status);
    if ((write_cb_para->length == SLE_KEY_CMD_LEN) && write_cb_para->value &&
        (memcmp(write_cb_para->value, SLE_KEY_CMD, SLE_KEY_CMD_LEN) == 0)) {
        if (JQ8900_CanPostSleKey()) {
            JQ8900_PostEvent(JQ8900_EVENT_SLE_KEY);
            osal_printk("%s key cmd received, audio queued\r\n", SLE_MASTER_LOG);
        } else {
            osal_printk("%s key cmd ignored (busy/pending)\r\n", SLE_MASTER_LOG);
        }
        return;
    }
    if ((write_cb_para->length > 0) && write_cb_para->value) {
        osal_printk("%s received %u bytes\r\n", SLE_MASTER_LOG, write_cb_para->length);
        osal_printk("%.*s\r\n\r\n", (int)write_cb_para->length, (char *)write_cb_para->value);
    }
}

static void sle_uart_server_create_msgqueue(void)
{
    if (osal_msg_queue_create("sle_uart_server_msgqueue", SLE_UART_SERVER_MSG_QUEUE_LEN,
        (unsigned long *)&g_sle_uart_server_msgqueue_id, 0, SLE_UART_SERVER_MSG_QUEUE_MAX_SIZE) != OSAL_SUCCESS) {
        osal_printk("%s msg queue create failed\r\n", SLE_MASTER_LOG);
    }
}

static void sle_uart_server_write_msgqueue(uint8_t *buffer_addr, uint16_t buffer_size)
{
    osal_msg_queue_write_copy(g_sle_uart_server_msgqueue_id, (void *)buffer_addr, (uint32_t)buffer_size, 0);
}

static int32_t sle_uart_server_receive_msgqueue(uint8_t *buffer_addr, uint32_t *buffer_size)
{
    return osal_msg_queue_read_copy(g_sle_uart_server_msgqueue_id, (void *)buffer_addr,
                                    buffer_size, SLE_UART_SERVER_QUEUE_DELAY);
}

static void sle_uart_server_rx_buf_init(uint8_t *buffer_addr, uint32_t *buffer_size)
{
    *buffer_size = SLE_UART_SERVER_MSG_QUEUE_MAX_SIZE;
    (void)memset_s(buffer_addr, *buffer_size, 0, *buffer_size);
}

static void *sle_master_task(const char *arg)
{
    unused(arg);
    uint8_t rx_buf[SLE_UART_SERVER_MSG_QUEUE_MAX_SIZE] = {0};
    uint32_t rx_length = SLE_UART_SERVER_MSG_QUEUE_MAX_SIZE;
    uint8_t sle_connect_state[] = "sle_dis_connect";

    sle_uart_server_create_msgqueue();
    sle_uart_server_register_msg(sle_uart_server_write_msgqueue);
    sle_uart_server_init(ssaps_server_read_request_cbk, ssaps_server_write_request_cbk);

    osal_printk("%s server task running, output via log UART (Type-C)\r\n", SLE_MASTER_LOG);

    while (1) {
        sle_uart_server_rx_buf_init(rx_buf, &rx_length);
        sle_uart_server_receive_msgqueue(rx_buf, &rx_length);
        if (strncmp((const char *)rx_buf, (const char *)sle_connect_state, sizeof(sle_connect_state)) == 0) {
            errcode_t ret = sle_start_announce(SLE_ADV_HANDLE_DEFAULT);
            if (ret != ERRCODE_SLE_SUCCESS) {
                osal_printk("%s sle_start_announce fail: %02x\r\n", SLE_MASTER_LOG, ret);
            }
        }
        osal_msleep(SLE_UART_SERVER_DELAY_MS);
    }
    return NULL;
}

void sle_master_task_start(void)
{
    osThreadAttr_t attr = {0};
    attr.name = "sle_master_task";
    attr.stack_size = SLE_UART_TASK_STACK_SIZE;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)sle_master_task, NULL, &attr) != NULL) {
        osal_printk("%s sle_master_task create ok\r\n", SLE_MASTER_LOG);
    }
}

#elif defined(CONFIG_BOARD_ROLE_KEY)

#include "sle_key.h"
#include "sle_uart_client/sle_uart_client.h"

#define SLE_KEY_CLIENT_LOG          "[sle key client]"
#define SLE_KEY_CLIENT_STACK_SIZE   0x1000

static void *sle_key_client_task(const char *arg)
{
    unused(arg);
    sle_uart_client_init(sle_uart_notification_cb, sle_uart_indication_cb);
    return NULL;
}

void sle_key_task_start(void)
{
    osThreadAttr_t attr = {0};
    attr.name = "sle_key_client";
    attr.stack_size = SLE_KEY_CLIENT_STACK_SIZE;
    attr.priority = osPriorityNormal;

    if (osThreadNew((osThreadFunc_t)sle_key_client_task, NULL, &attr) != NULL) {
        osal_printk("%s sle_key_client create ok\r\n", SLE_KEY_CLIENT_LOG);
    }

    sle_key_button_task_start();
}

#endif
