#include "wifi_connect.h"
#include "cmsis_os2.h"
#include "lwip/netifapi.h"
#include "soc_osal.h"
#include "uart.h"
#include "wifi_device.h"
#include "wifi_hotspot.h"
#include "wifi_hotspot_config.h"
#include <string.h>

#define WIFI_SCAN_AP_LIMIT                 64
#define WIFI_CONN_STATUS_MAX_GET_TIMES     5
#define DHCP_BOUND_STATUS_MAX_GET_TIMES    20
#define WIFI_STA_IP_MAX_GET_TIMES          5

static errcode_t example_get_match_network(const char *expected_ssid, const char *key,
    wifi_sta_config_stru *expected_bss)
{
    uint32_t num = WIFI_SCAN_AP_LIMIT;
    uint32_t bss_index = 0;
    uint32_t scan_len = sizeof(wifi_scan_info_stru) * WIFI_SCAN_AP_LIMIT;
    wifi_scan_info_stru *result = osal_kmalloc(scan_len, OSAL_GFP_ATOMIC);
    if (result == NULL) {
        return ERRCODE_MALLOC;
    }

    memset_s(result, scan_len, 0, scan_len);
    if (wifi_sta_get_scan_info(result, &num) != ERRCODE_SUCC) {
        osal_kfree(result);
        return ERRCODE_FAIL;
    }

    for (bss_index = 0; bss_index < num; bss_index++) {
        if (strlen(expected_ssid) == strlen(result[bss_index].ssid) &&
            memcmp(expected_ssid, result[bss_index].ssid, strlen(expected_ssid)) == 0) {
            break;
        }
    }

    if (bss_index >= num) {
        osal_kfree(result);
        return ERRCODE_FAIL;
    }

    if (memcpy_s(expected_bss->ssid, WIFI_MAX_SSID_LEN, result[bss_index].ssid, WIFI_MAX_SSID_LEN) != EOK) {
        osal_kfree(result);
        return ERRCODE_MEMCPY;
    }
    if (memcpy_s(expected_bss->bssid, WIFI_MAC_LEN, result[bss_index].bssid, WIFI_MAC_LEN) != EOK) {
        osal_kfree(result);
        return ERRCODE_MEMCPY;
    }
    expected_bss->security_type = result[bss_index].security_type;
    if (memcpy_s(expected_bss->pre_shared_key, WIFI_MAX_KEY_LEN, key, strlen(key)) != EOK) {
        osal_kfree(result);
        return ERRCODE_MEMCPY;
    }
    expected_bss->ip_type = DHCP;

    osal_kfree(result);
    return ERRCODE_SUCC;
}

static bool wifi_is_linked(void)
{
    wifi_linked_info_stru wifi_status;

    memset_s(&wifi_status, sizeof(wifi_linked_info_stru), 0, sizeof(wifi_linked_info_stru));
    if (wifi_sta_get_ap_info(&wifi_status) != ERRCODE_SUCC) {
        return false;
    }

    return wifi_status.conn_state == WIFI_CONNECTED;
}

static errcode_t wifi_sta_ensure_enabled(void)
{
    if (wifi_is_sta_enabled() == 1) {
        return ERRCODE_SUCC;
    }

    if (wifi_sta_enable() != ERRCODE_SUCC) {
        PRINT("STA enable fail!\r\n");
        return ERRCODE_FAIL;
    }

    return ERRCODE_SUCC;
}

static errcode_t wifi_start_dhcp_and_wait_ip(void)
{
    char ifname[WIFI_IFNAME_MAX_SIZE + 1] = "wlan0";
    struct netif *netif_p = netifapi_netif_find(ifname);

    if (netif_p == NULL) {
        return ERRCODE_FAIL;
    }

    if (netifapi_dhcp_is_bound(netif_p) == ERR_OK && netif_p->ip_addr.u_addr.ip4.addr != 0) {
        PRINT("STA DHCP already bound.\r\n");
        return ERRCODE_SUCC;
    }

    if (netifapi_dhcp_start(netif_p) != ERR_OK) {
        PRINT("STA DHCP Fail.\r\n");
        return ERRCODE_FAIL;
    }

    for (uint8_t i = 0; i < DHCP_BOUND_STATUS_MAX_GET_TIMES; i++) {
        (void)osDelay(50);
        if (netifapi_dhcp_is_bound(netif_p) == ERR_OK) {
            PRINT("STA DHCP bound success.\r\n");
            break;
        }
    }

    for (uint8_t i = 0; i < WIFI_STA_IP_MAX_GET_TIMES; i++) {
        osDelay(1);
        if (netif_p->ip_addr.u_addr.ip4.addr != 0) {
            PRINT("STA IP %u.%u.%u.%u\r\n", (netif_p->ip_addr.u_addr.ip4.addr & 0x000000ff),
                (netif_p->ip_addr.u_addr.ip4.addr & 0x0000ff00) >> 8,
                (netif_p->ip_addr.u_addr.ip4.addr & 0x00ff0000) >> 16,
                (netif_p->ip_addr.u_addr.ip4.addr & 0xff000000) >> 24);
            PRINT("STA connect success.\r\n");
            return ERRCODE_SUCC;
        }
    }

    PRINT("STA connect fail.\r\n");
    return ERRCODE_FAIL;
}

static void wifi_prepare_for_connect(void)
{
    if (!wifi_is_linked()) {
        return;
    }

    if (wifi_has_ip()) {
        return;
    }

    PRINT("STA disconnect stale link.\r\n");
    (void)wifi_sta_disconnect();
    (void)osDelay(200);
}

static errcode_t wifi_connect_internal(uint32_t max_rounds)
{
    wifi_sta_config_stru expected_bss = {0};
    const char expected_ssid[] = CONFIG_WIFI_SSID;
    const char key[] = CONFIG_WIFI_PWD;
    wifi_linked_info_stru wifi_status;
    uint32_t round = 0;

    while (wifi_is_wifi_inited() == 0) {
        (void)osDelay(10);
    }

    if (wifi_sta_ensure_enabled() != ERRCODE_SUCC) {
        return ERRCODE_FAIL;
    }

    if (wifi_is_linked() && wifi_has_ip()) {
        PRINT("STA already connected.\r\n");
        return ERRCODE_SUCC;
    }

    wifi_prepare_for_connect();

    while (1) {
        round++;
        if (max_rounds > 0 && round > max_rounds) {
            PRINT("STA connect timeout after %u rounds.\r\n", max_rounds);
            return ERRCODE_FAIL;
        }

        PRINT("Start Scan! round %u\r\n", round);
        (void)osDelay(100);

        if (wifi_sta_scan() != ERRCODE_SUCC) {
            PRINT("STA scan fail, try again!\r\n");
            continue;
        }

        (void)osDelay(300);

        if (example_get_match_network(expected_ssid, key, &expected_bss) != ERRCODE_SUCC) {
            PRINT("Can not find AP [%s], try again!\r\n", expected_ssid);
            continue;
        }

        PRINT("STA start connect.\r\n");
        if (wifi_sta_connect(&expected_bss) != ERRCODE_SUCC) {
            continue;
        }

        for (uint8_t index = 0; index < WIFI_CONN_STATUS_MAX_GET_TIMES; index++) {
            (void)osDelay(50);
            memset_s(&wifi_status, sizeof(wifi_linked_info_stru), 0, sizeof(wifi_linked_info_stru));
            if (wifi_sta_get_ap_info(&wifi_status) != ERRCODE_SUCC) {
                continue;
            }
            if (wifi_status.conn_state == WIFI_CONNECTED) {
                return wifi_start_dhcp_and_wait_ip();
            }
        }
    }
}

errcode_t wifi_connect(void)
{
    return wifi_connect_internal(0);
}

errcode_t wifi_try_connect(uint32_t max_rounds)
{
    if (max_rounds == 0) {
        return ERRCODE_FAIL;
    }
    return wifi_connect_internal(max_rounds);
}

bool wifi_has_ip(void)
{
    char ifname[WIFI_IFNAME_MAX_SIZE + 1] = "wlan0";
    struct netif *netif_p = netifapi_netif_find(ifname);

    if (netif_p == NULL) {
        return false;
    }

    if (netif_p->ip_addr.u_addr.ip4.addr == 0) {
        return false;
    }

    return wifi_is_linked();
}
