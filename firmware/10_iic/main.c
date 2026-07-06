#include "app_init.h"
#include "config/app_config.h"

#include "cmsis_os2.h"

#include "common_def.h"

#include "soc_osal.h"

#include <stdio.h>



#if defined(CONFIG_BOARD_ROLE_MASTER) || defined(CONFIG_BOARD_ROLE_KEY)

#include "sle/sle_board.h"

#endif



#if !defined(CONFIG_BOARD_ROLE_KEY)



#include "errcode.h"

#include "i2c.h"

#include "mpu6050_bsp.h"

/* 暂不使用 DHT11，GPIO14 已让给光敏 DO */
#define ENABLE_DHT11                    0

#if ENABLE_DHT11
#include "dht11_bsp.h"
#endif

#include "jq8900_bsp.h"

#include "light_led_bsp.h"

#include "max30102_bsp.h"

#include "gpio.h"

#include "cloud/uart_dtu_transport.h"

#include <math.h>

#include <stdbool.h>

#include <stdint.h>

#include <string.h>



/* Phase 2: WiFi/MQTT primary, 4G DTU fallback. */

#define CLOUD_ENABLE_WIFI_MQTT          1



#if CLOUD_ENABLE_WIFI_MQTT

#include "MQTTClient.h"

#include "MQTTClientPersistence.h"

#include "tcxo.h"

#include "wifi/wifi_connect.h"

#endif



#define APP_LOG                         "[MPU6050_EMQX]"

#define LOS_TICKS_PER_SEC               100

#define MS_TO_TICKS(ms)                 ((uint32_t)(((ms) * LOS_TICKS_PER_SEC) / 1000U))

#define MPU_REPORT_INTERVAL_TICKS       MS_TO_TICKS(1000)

#define MPU_PRINT_INTERVAL_TICKS        50

#define MPU_SAMPLE_DELAY_TICKS          MPU_SAMPLE_DT_MS

#define DTU_STARTUP_WAIT_MS             10000

#define CLOUD_SEND_LOG_INTERVAL         10

#define SMS_FALL_ENABLE                 1

#define SMS_FALL_TEXT                   "我跌倒了"

#define SMS_FALL_COOLDOWN_MS            60000U

#if ENABLE_DHT11
#define DHT11_EVENT_READ                (1U << 0)
#define DHT11_TASK_STACK                0x2000
#define DHT11_READ_COOLDOWN_TICKS       MS_TO_TICKS(2200)
#endif

#if CLOUD_ENABLE_WIFI_MQTT

#define MQTT_QOS                        1

#define MQTT_KEEP_ALIVE_SECONDS         60

#define MQTT_CONNECT_TIMEOUT_SECONDS    10

#define MQTT_WAIT_TIMEOUT_MS            5000L

#define WIFI_TRY_ROUNDS_STARTUP         3

#define WIFI_TRY_ROUNDS_RETRY           2

#define WIFI_RETRY_INTERVAL_MS          30000



typedef enum {

    CLOUD_LINK_WIFI,

    CLOUD_LINK_4G_DTU,

} cloud_link_t;

#endif



typedef struct {

    float pitch;

    float roll;

    float yaw;

    bool fall;

    uint32_t seq;

} mpu_report_t;



static osMutexId_t g_mpu_mutex;

#if ENABLE_DHT11
static osEventFlagsId_t g_dht11_events;
#endif

static mpu_report_t g_latest_report = {0};

static bool g_fall_sms_latched = false;

static uint32_t g_last_sms_ms = 0;

static bool g_sms_init_done = false;



#if CLOUD_ENABLE_WIFI_MQTT

static volatile bool g_mqtt_ready = false;

static MQTTClient g_mqtt_client = NULL;

static osMutexId_t g_mqtt_mutex;



extern int MQTTClient_init(void);

extern void MQTTClient_cleanup(void);

static int mqtt_publish_text(const char *topic, const char *payload);

#endif

#if ENABLE_DHT11
static void dht11_post_read_request(void);
#endif

static void mpu_report_set(float pitch, float roll, float yaw, bool fall)

{

    if (g_mpu_mutex == NULL) {

        return;

    }



    osMutexAcquire(g_mpu_mutex, osWaitForever);

    g_latest_report.pitch = pitch;

    g_latest_report.roll = roll;

    g_latest_report.yaw = yaw;

    g_latest_report.fall = fall;

    g_latest_report.seq++;

    osMutexRelease(g_mpu_mutex);

}



static mpu_report_t mpu_report_get(void)

{

    mpu_report_t report = {0};



    if (g_mpu_mutex == NULL) {

        return report;

    }



    osMutexAcquire(g_mpu_mutex, osWaitForever);

    report = g_latest_report;

    osMutexRelease(g_mpu_mutex);

    return report;

}



static uint32_t app_uptime_ms(void)

{

    uint64_t ticks = osKernelGetTickCount();

    return (uint32_t)((ticks * 1000U) / LOS_TICKS_PER_SEC);

}



static errcode_t fall_sms_init_once(void)

{

#if SMS_FALL_ENABLE

    errcode_t ret;

    if (g_sms_init_done) {

        return ERRCODE_SUCC;

    }

    ret = uart_dtu_sms_init();

    if (ret == ERRCODE_SUCC) {

        g_sms_init_done = true;

        printf("%s SMS init command sent\r\n", APP_LOG);

    } else {

        printf("%s SMS init failed\r\n", APP_LOG);

    }

    return ret;

#else

    return ERRCODE_SUCC;

#endif

}



static void fall_sms_handle(bool fall)

{

#if SMS_FALL_ENABLE

    uint32_t now;

    if (!fall) {

        g_fall_sms_latched = false;

        return;

    }

    if (g_fall_sms_latched) {

        return;

    }

    now = app_uptime_ms();

    if (g_last_sms_ms != 0 && (uint32_t)(now - g_last_sms_ms) < SMS_FALL_COOLDOWN_MS) {

        return;

    }

    if (fall_sms_init_once() != ERRCODE_SUCC) {

        return;

    }

    if (uart_dtu_send_sms(SMS_PHONE_NUMBER, SMS_FALL_TEXT) == ERRCODE_SUCC) {

        g_last_sms_ms = now;

        g_fall_sms_latched = true;

        printf("%s fall SMS command sent to %s\r\n", APP_LOG, SMS_PHONE_NUMBER);

    } else {

        printf("%s fall SMS command failed\r\n", APP_LOG);

    }

#else

    unused(fall);

#endif

}



static void cloud_build_report(char *buffer, size_t buffer_len, const mpu_report_t *report, const char *device_id)

{

    char pitch[20];

    char roll[20];

    char yaw[20];



    snprintf(pitch, sizeof(pitch), "%.2f", report->pitch);

    snprintf(roll, sizeof(roll), "%.2f", report->roll);

    snprintf(yaw, sizeof(yaw), "%.2f", report->yaw);



    {
        int light_do = uapi_gpio_get_val(CONFIG_LIGHT_SENSOR_GPIO);
        bool dark = LightLed_IsOn();
        const char *period = dark ? "傍晚" : "白天";
        max30102_live_t ppg;

        max30102_get_live(&ppg);

        snprintf(buffer, buffer_len,
            "{\"device\":\"%s\",\"seq\":%lu,\"pitch\":%s,\"roll\":%s,\"yaw\":%s,\"fall\":%s,"
            "\"hr\":%d,\"hr_valid\":%s,\"spo2\":%d,\"spo2_valid\":%s,"
            "\"light_do\":%d,\"led_on\":%s,\"period\":\"%s\"}",
            device_id, (unsigned long)report->seq, pitch, roll, yaw, report->fall ? "true" : "false",
            ppg.hr, ppg.hr_valid ? "true" : "false",
            ppg.spo2, ppg.spo2_valid ? "true" : "false",
            light_do, dark ? "true" : "false", period);
    }

}



#if CLOUD_ENABLE_WIFI_MQTT



static void mqtt_connection_lost(void *context, char *cause)

{

    unused(context);

    g_mqtt_ready = false;

    printf("%s connection lost: %s\r\n", APP_LOG, cause == NULL ? "unknown" : cause);

}


#if ENABLE_DHT11
static bool mqtt_payload_contains(const MQTTClient_message *message, const char *needle)
{
    const char *payload;
    size_t needle_len;

    if (message == NULL || message->payload == NULL || needle == NULL) {
        return false;
    }

    payload = (const char *)message->payload;
    needle_len = strlen(needle);
    if (needle_len == 0 || message->payloadlen < (int)needle_len) {
        return false;
    }

    for (int i = 0; i <= message->payloadlen - (int)needle_len; i++) {
        if (memcmp(payload + i, needle, needle_len) == 0) {
            return true;
        }
    }

    return false;
}
#endif /* ENABLE_DHT11 */

static int mqtt_message_arrived(void *context, char *topic_name, int topic_len, MQTTClient_message *message)

{

    unused(context);

    unused(topic_len);



    printf("%s down topic: %s\r\n", APP_LOG, topic_name);

    printf("%s down payload: %.*s\r\n", APP_LOG, message->payloadlen, (char *)message->payload);

#if ENABLE_DHT11
    if (mqtt_payload_contains(message, "get_th")) {
        dht11_post_read_request();
    }
#endif



    MQTTClient_freeMessage(&message);

    MQTTClient_free(topic_name);

    return 1;

}



static void mqtt_delivery_complete(void *context, MQTTClient_deliveryToken token)

{

    unused(context);

    printf("%s delivered token: %d\r\n", APP_LOG, token);

}



static int mqtt_publish_text(const char *topic, const char *payload)

{

    MQTTClient_message pubmsg = MQTTClient_message_initializer;

    MQTTClient_deliveryToken token;

    int ret;



    if (g_mqtt_mutex != NULL) {
        (void)osMutexAcquire(g_mqtt_mutex, osWaitForever);
    }

    if (!g_mqtt_ready || g_mqtt_client == NULL) {

        if (g_mqtt_mutex != NULL) {
            (void)osMutexRelease(g_mqtt_mutex);
        }

        return MQTTCLIENT_DISCONNECTED;

    }



    pubmsg.payload = (void *)payload;

    pubmsg.payloadlen = (int)strlen(payload);

    pubmsg.qos = MQTT_QOS;

    pubmsg.retained = 0;



    ret = MQTTClient_publishMessage(g_mqtt_client, topic, &pubmsg, &token);

    if (ret != MQTTCLIENT_SUCCESS) {

        printf("%s publish failed, topic=%s, ret=%d\r\n", APP_LOG, topic, ret);

        if (g_mqtt_mutex != NULL) {
            (void)osMutexRelease(g_mqtt_mutex);
        }

        return ret;

    }



    ret = MQTTClient_waitForCompletion(g_mqtt_client, token, MQTT_WAIT_TIMEOUT_MS);

    if (ret != MQTTCLIENT_SUCCESS) {

        printf("%s publish wait failed, token=%d, ret=%d\r\n", APP_LOG, token, ret);

    }

    if (g_mqtt_mutex != NULL) {
        (void)osMutexRelease(g_mqtt_mutex);
    }

    return ret;

}



static int mqtt_connect_once(void)

{

    MQTTClient_connectOptions conn_opts = MQTTClient_connectOptions_initializer;

    MQTTClient_SSLOptions ssl_opts = MQTTClient_SSLOptions_initializer;

    int ret;



    ret = MQTTClient_init();

    if (ret != MQTTCLIENT_SUCCESS) {

        printf("%s MQTTClient_init failed, ret=%d\r\n", APP_LOG, ret);

        return ret;

    }



    ret = MQTTClient_create(&g_mqtt_client, MQTT_BROKER_URI, MQTT_CLIENT_ID, MQTTCLIENT_PERSISTENCE_NONE, NULL);

    if (ret != MQTTCLIENT_SUCCESS) {

        printf("%s MQTTClient_create failed, ret=%d\r\n", APP_LOG, ret);

        MQTTClient_cleanup();

        return ret;

    }



    ssl_opts.enableServerCertAuth = 0;

    ssl_opts.verify = 0;

    ssl_opts.sslVersion = MQTT_SSL_VERSION_TLS_1_2;



    conn_opts.keepAliveInterval = MQTT_KEEP_ALIVE_SECONDS;

    conn_opts.connectTimeout = MQTT_CONNECT_TIMEOUT_SECONDS;

    conn_opts.cleansession = 1;

    conn_opts.username = MQTT_USERNAME;

    conn_opts.password = MQTT_PASSWORD;

    conn_opts.ssl = &ssl_opts;



    MQTTClient_setCallbacks(g_mqtt_client, NULL, mqtt_connection_lost, mqtt_message_arrived, mqtt_delivery_complete);



    ret = MQTTClient_connect(g_mqtt_client, &conn_opts);

    if (ret != MQTTCLIENT_SUCCESS) {

        printf("%s connect EMQX failed, ret=%d\r\n", APP_LOG, ret);

        MQTTClient_destroy(&g_mqtt_client);

        g_mqtt_client = NULL;

        MQTTClient_cleanup();

        return ret;

    }



    g_mqtt_ready = true;

    printf("%s connected to EMQX\r\n", APP_LOG);



    ret = MQTTClient_subscribe(g_mqtt_client, MQTT_TOPIC_DOWN, MQTT_QOS);

    if (ret != MQTTCLIENT_SUCCESS) {

        printf("%s subscribe failed, ret=%d\r\n", APP_LOG, ret);

    } else {

        printf("%s subscribed: %s\r\n", APP_LOG, MQTT_TOPIC_DOWN);

    }



    mqtt_publish_text(MQTT_TOPIC_STATUS, "{\"device\":\"ws63_001\",\"state\":\"online\"}");

    return MQTTCLIENT_SUCCESS;

}



static void mqtt_disconnect(void)

{

    if (g_mqtt_client == NULL) {

        return;

    }



    g_mqtt_ready = false;

    MQTTClient_disconnect(g_mqtt_client, MQTT_WAIT_TIMEOUT_MS);

    MQTTClient_destroy(&g_mqtt_client);

    g_mqtt_client = NULL;

    MQTTClient_cleanup();

}



static void cloud_wait_dtu_ready(void)

{

    printf("%s wait DTU ready %d ms\r\n", APP_LOG, DTU_STARTUP_WAIT_MS);

    for (uint32_t sec = 1; sec <= (DTU_STARTUP_WAIT_MS / 1000U); sec++) {

        osDelay(MS_TO_TICKS(1000));

        printf("%s waiting DTU %lu/%lu s\r\n", APP_LOG, (unsigned long)sec,

            (unsigned long)(DTU_STARTUP_WAIT_MS / 1000U));

    }

}



static void cloud_switch_to_4g(cloud_link_t *current_link)

{

    if (*current_link == CLOUD_LINK_4G_DTU) {

        return;

    }



    mqtt_disconnect();

    cloud_wait_dtu_ready();

    *current_link = CLOUD_LINK_4G_DTU;

    printf("%s switched to 4G DTU path\r\n", APP_LOG);

}



static cloud_link_t cloud_pick_startup_link(void)

{

    if (uart_dtu_init() != ERRCODE_SUCC) {

        printf("%s uart dtu init failed\r\n", APP_LOG);

    }



    if (wifi_try_connect(WIFI_TRY_ROUNDS_STARTUP) == ERRCODE_SUCC &&

        mqtt_connect_once() == MQTTCLIENT_SUCCESS) {

        printf("%s startup on WiFi path\r\n", APP_LOG);

        return CLOUD_LINK_WIFI;

    }



    mqtt_disconnect();

    cloud_wait_dtu_ready();

    printf("%s startup on 4G DTU path\r\n", APP_LOG);

    return CLOUD_LINK_4G_DTU;

}



static void cloud_try_recover_wifi(cloud_link_t *current_link, uint64_t *last_retry_ms)

{

    uint64_t now;



    if (*current_link != CLOUD_LINK_4G_DTU) {

        return;

    }



    now = uapi_tcxo_get_ms();

    if (*last_retry_ms != 0 && (now - *last_retry_ms) < WIFI_RETRY_INTERVAL_MS) {

        return;

    }

    *last_retry_ms = now;



    printf("%s try recover WiFi path\r\n", APP_LOG);

    if (wifi_has_ip() || wifi_try_connect(WIFI_TRY_ROUNDS_RETRY) == ERRCODE_SUCC) {

        if (mqtt_connect_once() == MQTTCLIENT_SUCCESS) {

            *current_link = CLOUD_LINK_WIFI;

            printf("%s switched to WiFi path\r\n", APP_LOG);

        } else {

            mqtt_disconnect();

        }

    }

}



#endif /* CLOUD_ENABLE_WIFI_MQTT */



static void mpu6050_task(void *arg)

{

    unused(arg);



    MPU6050_Init();



    uint8_t id = MPU6050_GetID();

    printf("\r\n%s MPU6050 ID = 0x%x\r\n", APP_LOG, id);



    float pitch = 0;

    float roll = 0;

    float yaw = 0;

    uint32_t print_tick = 0;

    uint8_t fall_stable_cnt = 0;



    while (1) {

        MPU6050_Get_Angle_Complementary(&pitch, &roll, &yaw);



        bool fall_raw = (pitch < 30.0f) || (pitch > 140.0f);

        if (fall_raw) {

            if (fall_stable_cnt < JQ8900_FALL_DEBOUNCE_SAMPLES) {

                fall_stable_cnt++;

            }

        } else {

            fall_stable_cnt = 0;

        }



        bool fall = (fall_stable_cnt >= JQ8900_FALL_DEBOUNCE_SAMPLES);

        if (fall && JQ8900_CanPostFall()) {

            JQ8900_PostEvent(JQ8900_EVENT_FALL_ALARM);

        }

        fall_sms_handle(fall);

        mpu_report_set(pitch, roll, yaw, fall);



        print_tick += MPU_SAMPLE_DELAY_TICKS;

        if (print_tick >= MPU_PRINT_INTERVAL_TICKS) {

            char str_pitch[20];

            char str_roll[20];

            char str_yaw[20];



            snprintf(str_pitch, sizeof(str_pitch), "%.2f", pitch);

            snprintf(str_roll, sizeof(str_roll), "%.2f", roll);

            snprintf(str_yaw, sizeof(str_yaw), "%.2f", yaw);

            printf("%s Pitch:%s Roll:%s Yaw:%s Fall:%d\r\n", APP_LOG, str_pitch, str_roll, str_yaw, fall);

            print_tick = 0;

        }



        osDelay(MPU_SAMPLE_DELAY_TICKS);

    }

}



static void cloud_task(void *arg)

{

    unused(arg);

    char payload[320];

    uint32_t send_count = 0;



#if CLOUD_ENABLE_WIFI_MQTT

    cloud_link_t current_link = cloud_pick_startup_link();

    uint64_t last_wifi_retry_ms = 0;

    if (current_link == CLOUD_LINK_WIFI) {

        cloud_wait_dtu_ready();

    }

    (void)fall_sms_init_once();

#else

    if (uart_dtu_init() != ERRCODE_SUCC) {

        printf("%s uart dtu init failed\r\n", APP_LOG);

    }

    printf("%s pure 4G mode, wait DTU ready %d ms\r\n", APP_LOG, DTU_STARTUP_WAIT_MS);

    for (uint32_t sec = 1; sec <= (DTU_STARTUP_WAIT_MS / 1000U); sec++) {

        osDelay(MS_TO_TICKS(1000));

        printf("%s waiting DTU %lu/%lu s\r\n", APP_LOG, (unsigned long)sec,

            (unsigned long)(DTU_STARTUP_WAIT_MS / 1000U));

    }

    printf("%s 4G upload loop start\r\n", APP_LOG);

    (void)fall_sms_init_once();

#endif



    while (1) {

        mpu_report_t report = mpu_report_get();

#if CLOUD_ENABLE_WIFI_MQTT

        const char *device_id = (current_link == CLOUD_LINK_WIFI) ? "ws63_001" : "ws63_001_4g";

#else

        const char *device_id = "ws63_001_4g";

#endif

        cloud_build_report(payload, sizeof(payload), &report, device_id);



#if CLOUD_ENABLE_WIFI_MQTT

        if (current_link == CLOUD_LINK_WIFI) {

            if (!g_mqtt_ready || g_mqtt_client == NULL) {

                printf("%s MQTT disconnected, switch to 4G DTU\r\n", APP_LOG);

                cloud_switch_to_4g(&current_link);

            } else if (mqtt_publish_text(MQTT_TOPIC_UP, payload) != MQTTCLIENT_SUCCESS) {

                printf("%s MQTT publish failed, switch to 4G DTU\r\n", APP_LOG);

                cloud_switch_to_4g(&current_link);

            }

        }



        if (current_link == CLOUD_LINK_4G_DTU) {

            if (uart_dtu_send(payload) != ERRCODE_SUCC) {

                printf("%s 4G DTU send failed\r\n", APP_LOG);

            } else {

                send_count++;

                if (send_count == 1 || (send_count % CLOUD_SEND_LOG_INTERVAL) == 0) {

                    printf("%s 4G sent #%lu seq=%lu %s\r\n", APP_LOG, (unsigned long)send_count,

                        (unsigned long)report.seq, payload);

                }

            }

            cloud_try_recover_wifi(&current_link, &last_wifi_retry_ms);

        }

#else

        if (uart_dtu_send(payload) != ERRCODE_SUCC) {

            printf("%s 4G send failed\r\n", APP_LOG);

        } else {

            send_count++;

            if (send_count == 1 || (send_count % CLOUD_SEND_LOG_INTERVAL) == 0) {

                printf("%s 4G sent #%lu seq=%lu %s\r\n", APP_LOG, (unsigned long)send_count,

                    (unsigned long)report.seq, payload);

            }

        }

#endif



        osDelay(MPU_REPORT_INTERVAL_TICKS);

    }

}



#if ENABLE_DHT11
static void dht11_post_read_request(void)
{
    if (g_dht11_events == NULL) {
        printf("%s DHT11 event not ready\r\n", APP_LOG);
        return;
    }

    (void)osEventFlagsSet(g_dht11_events, DHT11_EVENT_READ);
}


static void dht11_publish_result(dht11_result_t ret, const dht11_data_t *data)
{
#if CLOUD_ENABLE_WIFI_MQTT
    char payload[160];

    if (ret == DHT11_OK && data != NULL) {
        snprintf(payload, sizeof(payload),
            "{\"device\":\"%s\",\"type\":\"dht11\",\"ok\":true,\"temp\":%u.%u,\"humidity\":%u.%u}",
            MQTT_CLIENT_ID, data->temperature_int, data->temperature_dec,
            data->humidity_int, data->humidity_dec);
        printf("%s DHT11 T=%u.%u C H=%u.%u %% edges=%lu raw=%02x %02x %02x %02x %02x\r\n",
            APP_LOG, data->temperature_int, data->temperature_dec,
            data->humidity_int, data->humidity_dec, (unsigned long)data->edge_count,
            data->raw[0], data->raw[1], data->raw[2], data->raw[3], data->raw[4]);
    } else {
        snprintf(payload, sizeof(payload),
            "{\"device\":\"%s\",\"type\":\"dht11\",\"ok\":false,\"err\":\"%s\"}",
            MQTT_CLIENT_ID, DHT11_ErrorString(ret));
        printf("%s DHT11 read failed: %s edges=%lu level=%d\r\n",
            APP_LOG, DHT11_ErrorString(ret), data != NULL ? (unsigned long)data->edge_count : 0UL,
            uapi_gpio_get_val(CONFIG_DHT11_DATA_GPIO));
    }

    if (mqtt_publish_text(MQTT_TOPIC_UP, payload) != MQTTCLIENT_SUCCESS) {
        printf("%s DHT11 MQTT publish failed\r\n", APP_LOG);
    }
#else
    unused(data);
    printf("%s DHT11 result: %s (MQTT disabled)\r\n", APP_LOG, DHT11_ErrorString(ret));
#endif
}


static void dht11_task(void *arg)
{
    unused(arg);
    uint32_t last_read_tick = 0;

    dht11_result_t init_ret = DHT11_Init();
    if (init_ret == DHT11_OK) {
        printf("%s DHT11 init ok, GPIO=%d\r\n", APP_LOG, CONFIG_DHT11_DATA_GPIO);
    } else {
        printf("%s DHT11 init failed: %s\r\n", APP_LOG, DHT11_ErrorString(init_ret));
    }

    while (1) {
        uint32_t flags = osEventFlagsWait(g_dht11_events, DHT11_EVENT_READ,
            osFlagsWaitAny | osFlagsNoClear, osWaitForever);
        if ((flags & DHT11_EVENT_READ) == 0) {
            continue;
        }
        (void)osEventFlagsClear(g_dht11_events, DHT11_EVENT_READ);

        dht11_data_t data;
        uint32_t now_tick = osKernelGetTickCount();
        uint32_t elapsed_ticks = now_tick - last_read_tick;
        if (last_read_tick != 0 && elapsed_ticks < DHT11_READ_COOLDOWN_TICKS) {
            osDelay(DHT11_READ_COOLDOWN_TICKS - elapsed_ticks);
        }

        if (init_ret != DHT11_OK) {
            init_ret = DHT11_Init();
        }

        dht11_result_t read_ret = init_ret;
        osThreadId_t self = osThreadGetId();
        osPriority_t old_priority = osThreadGetPriority(self);
        (void)osThreadSetPriority(self, osPriorityAboveNormal);

        if (init_ret == DHT11_OK) {
            read_ret = DHT11_Read(&data);
            last_read_tick = osKernelGetTickCount();
        } else {
            memset(&data, 0, sizeof(data));
        }

        if (old_priority > osPriorityNone && old_priority < osPriorityISR) {
            (void)osThreadSetPriority(self, old_priority);
        } else {
            (void)osThreadSetPriority(self, osPriorityBelowNormal);
        }

        dht11_publish_result(read_ret, &data);
    }
}


static void DHT11_TaskStart(void)
{
    if (g_dht11_events == NULL) {
        g_dht11_events = osEventFlagsNew(NULL);
        if (g_dht11_events == NULL) {
            printf("%s DHT11 event create failed\r\n", APP_LOG);
            return;
        }
    }

    osThreadAttr_t attr = {0};
    attr.name = "dht11_task";
    attr.stack_size = DHT11_TASK_STACK;
    attr.priority = osPriorityBelowNormal;

    if (osThreadNew((osThreadFunc_t)dht11_task, NULL, &attr) != NULL) {
        printf("%s dht11_task create ok\r\n", APP_LOG);
    }
}
#endif /* ENABLE_DHT11 */

static void start_mpu_mqtt_tasks(void)

{

    JQ8900_EarlyPinInit();

    LightLed_EarlyPinInit();

    LightLed_TaskStart();

    i2c_bus_mutex_init();

    g_mpu_mutex = osMutexNew(NULL);

    if (g_mpu_mutex == NULL) {

        printf("%s create mutex failed\r\n", APP_LOG);

        return;

    }

    if (g_mqtt_mutex == NULL) {

        g_mqtt_mutex = osMutexNew(NULL);

        if (g_mqtt_mutex == NULL) {

            printf("%s create MQTT mutex failed\r\n", APP_LOG);

            return;

        }

    }



    osThreadAttr_t mpu_attr = {0};

    mpu_attr.name = "mpu6050_task";

    mpu_attr.stack_size = 0x1000;

    mpu_attr.priority = osPriorityNormal;



    if (osThreadNew((osThreadFunc_t)mpu6050_task, NULL, &mpu_attr) != NULL) {

        printf("%s mpu6050_task create ok\r\n", APP_LOG);

    }



    osThreadAttr_t cloud_attr = {0};

    cloud_attr.name = "cloud_task";

    cloud_attr.stack_size = 0x3000;

    cloud_attr.priority = osPriorityNormal;



    if (osThreadNew((osThreadFunc_t)cloud_task, NULL, &cloud_attr) != NULL) {

        printf("%s cloud_task create ok\r\n", APP_LOG);

    }



    JQ8900_TaskStart();

#if ENABLE_DHT11
    DHT11_TaskStart();
#endif

    MAX30102_TaskStart();

}



#endif /* !CONFIG_BOARD_ROLE_KEY */



static void main(void)

{

#if defined(CONFIG_BOARD_ROLE_MASTER)

    start_mpu_mqtt_tasks();

    sle_master_task_start();

#elif defined(CONFIG_BOARD_ROLE_KEY)

    sle_key_task_start();

#else

    start_mpu_mqtt_tasks();

#endif

}



app_run(main);

