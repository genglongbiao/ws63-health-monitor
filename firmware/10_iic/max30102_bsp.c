#include "max30102_bsp.h"
#include "max30102_reg.h"
#include "max30102_algorithm.h"
#include "mpu6050_bsp.h"

#include "cmsis_os2.h"
#include "common_def.h"
#include "gpio.h"
#include "gpio_porting.h"
#include "pinctrl.h"
#include "i2c.h"

#include <stdio.h>
#include <string.h>

#define MAX30102_LOG            "[MAX30102]"
#define MAX30102_TASK_STACK     0x1800
#define MAX30102_BUF_LEN        MAX30102_BUFFER_SIZE
#define MAX30102_SAMPLE_MASK    0x3FFFFU
#define MAX30102_I2C_RETRY      2
#define MAX30102_STEADY_PRINT_N 5
#define MAX30102_PPG_RANGE_MIN  800U
#define MAX30102_PPG_RANGE_MAX  30000U

static uint32_t g_red_buf[MAX30102_BUF_LEN];
static uint32_t g_ir_buf[MAX30102_BUF_LEN];
static osMutexId_t g_max30102_log_mutex;
static osMutexId_t g_max30102_live_mutex;
static max30102_live_t g_max30102_live;

static errcode_t max30102_i2c_writeread(uint8_t reg, uint8_t *data, uint16_t len)
{
    i2c_data_t pkt = {0};

    pkt.send_buf = &reg;
    pkt.send_len = 1;
    pkt.receive_buf = data;
    pkt.receive_len = len;
    return uapi_i2c_master_writeread(CONFIG_I2C_MASTER_BUS_ID, MAX30102_I2C_ADDR, &pkt);
}

static void max30102_log_lock(void)
{
    if (g_max30102_log_mutex != NULL) {
        (void)osMutexAcquire(g_max30102_log_mutex, osWaitForever);
    }
}

static void max30102_log_unlock(void)
{
    if (g_max30102_log_mutex != NULL) {
        (void)osMutexRelease(g_max30102_log_mutex);
    }
}

static void max30102_write_reg(uint8_t reg, uint8_t data)
{
    i2c_data_t pkt = {0};
    uint8_t buf[2] = {reg, data};

    pkt.send_buf = buf;
    pkt.send_len = sizeof(buf);
    i2c_bus_lock();
    (void)uapi_i2c_master_write(CONFIG_I2C_MASTER_BUS_ID, MAX30102_I2C_ADDR, &pkt);
    i2c_bus_unlock();
}

static uint8_t max30102_read_reg(uint8_t reg)
{
    uint8_t val = 0;

    i2c_bus_lock();
    (void)max30102_i2c_writeread(reg, &val, 1);
    i2c_bus_unlock();
    return val;
}

static bool max30102_fifo_read_bytes(uint8_t *data)
{
    uint8_t reg;
    uint8_t st1;
    uint8_t st2;
    errcode_t ret;

    i2c_bus_lock();
    reg = REG_INTR_STATUS_1;
    (void)max30102_i2c_writeread(reg, &st1, 1);
    reg = REG_INTR_STATUS_2;
    (void)max30102_i2c_writeread(reg, &st2, 1);

    if ((st2 & 0x20U) != 0U) {
        /* FIFO almost full / overflow: reset pointers like datasheet recovery */
        reg = REG_FIFO_WR_PTR;
        (void)max30102_i2c_writeread(reg, &st1, 1);
        reg = REG_OVF_COUNTER;
        (void)max30102_i2c_writeread(reg, &st2, 1);
        reg = REG_FIFO_RD_PTR;
        (void)max30102_i2c_writeread(reg, &st1, 1);
    }

    reg = REG_FIFO_DATA;
    ret = max30102_i2c_writeread(reg, data, 6);
    i2c_bus_unlock();
    unused(st1);
    unused(st2);
    return ret == ERRCODE_SUCC;
}

static void max30102_init_int_pin(void)
{
    pin_t pin = CONFIG_MAX30102_INT_GPIO;

    (void)uapi_gpio_init();
    gpio_select_core(pin, CORES_APPS_CORE);
    uapi_pin_set_mode(pin, HAL_PIO_FUNC_GPIO);
    /* STM32 例程 IPU；模块 INT 为开漏，必须上拉 */
    uapi_pin_set_pull(pin, PIN_PULL_TYPE_UP);
    uapi_gpio_set_dir(pin, GPIO_DIRECTION_INPUT);
}

static void max30102_wait_int_low(void)
{
    /*
     * 100Hz 采样周期约 10ms，与 osDelay(1) 同量级。
     * 阻塞等待而非忙等，避免 ~98% CPU 拖垮 WiFi/printf。
     */
    while (uapi_gpio_get_val(CONFIG_MAX30102_INT_GPIO) == GPIO_LEVEL_HIGH) {
        osDelay(1);
    }
}

static void max30102_reset(void)
{
    max30102_write_reg(REG_MODE_CONFIG, 0x40);
    max30102_write_reg(REG_MODE_CONFIG, 0x40);
}

static bool max30102_chip_init(void)
{
    uint8_t part_id;

    max30102_init_int_pin();
    max30102_reset();

    max30102_write_reg(REG_INTR_ENABLE_1, 0xc0);
    max30102_write_reg(REG_INTR_ENABLE_2, 0x00);
    max30102_write_reg(REG_FIFO_WR_PTR, 0x00);
    max30102_write_reg(REG_OVF_COUNTER, 0x00);
    max30102_write_reg(REG_FIFO_RD_PTR, 0x00);
    max30102_write_reg(REG_FIFO_CONFIG, 0x0f);
    max30102_write_reg(REG_MODE_CONFIG, 0x03);
    max30102_write_reg(REG_SPO2_CONFIG, 0x27);
    max30102_write_reg(REG_LED1_PA, 0x24);
    max30102_write_reg(REG_LED2_PA, 0x24);
    max30102_write_reg(REG_PILOT_PA, 0x7f);

    part_id = max30102_read_reg(REG_PART_ID);
    max30102_log_lock();
    printf("%s init INT=GPIO%d PART_ID=0x%02x (expect 0x%02x)\r\n",
        MAX30102_LOG, CONFIG_MAX30102_INT_GPIO, part_id, MAX30102_PART_ID);
    max30102_log_unlock();
    return part_id == MAX30102_PART_ID;
}

static void max30102_parse_fifo(const uint8_t *raw, uint32_t *red, uint32_t *ir)
{
    *red = (((uint32_t)(raw[0] & 0x03) << 16) | ((uint32_t)raw[1] << 8) | raw[2]) & MAX30102_SAMPLE_MASK;
    *ir = (((uint32_t)(raw[3] & 0x03) << 16) | ((uint32_t)raw[4] << 8) | raw[5]) & MAX30102_SAMPLE_MASK;
}

static bool max30102_read_one_sample(uint32_t *red, uint32_t *ir)
{
    uint8_t raw[6];
    int attempt;

    for (attempt = 0; attempt <= MAX30102_I2C_RETRY; attempt++) {
        max30102_wait_int_low();
        if (!max30102_fifo_read_bytes(raw)) {
            continue;
        }
        max30102_parse_fifo(raw, red, ir);
        if (*red > 0 || *ir > 0) {
            return true;
        }
    }
    return false;
}

static uint32_t max30102_calc_ppg_range(const uint32_t *buf, int32_t len)
{
    uint32_t min_v = 0x3FFFFU;
    uint32_t max_v = 0;
    int i;

    for (i = 0; i < len; i++) {
        if (buf[i] < min_v) {
            min_v = buf[i];
        }
        if (buf[i] > max_v) {
            max_v = buf[i];
        }
    }
    return (max_v > min_v) ? (max_v - min_v) : 0;
}

/* 算法常把基频误检为 2x/4x 谐波，导致 raw HR 200+；逐次折半落到生理范围 */
static int max30102_filter_hr(int32_t hr, int8_t hr_valid)
{
    int32_t h = hr;

    if (hr_valid != 1 || h <= 0) {
        return 0;
    }

    while (h >= 120) {
        h /= 2;
    }

    if (h < 40) {
        return 0;
    }

    return (int)h;
}

static int max30102_filter_spo2(int32_t spo2, int8_t spo2_valid)
{
    if (spo2_valid != 1 || spo2 <= 0 || spo2 > 100) {
        return 0;
    }

    return (int)spo2;
}

/* 有效脉搏：range 过小=未贴紧/悬空，过大=环境光饱和或手指重压直流漂移 */
static bool max30102_signal_ok(uint32_t ppg_range)
{
    return (ppg_range >= MAX30102_PPG_RANGE_MIN && ppg_range <= MAX30102_PPG_RANGE_MAX);
}

static void max30102_store_live(int32_t hr, int8_t hr_valid, int32_t spo2, int8_t spo2_valid,
    uint32_t ppg_range)
{
    max30102_live_t live = {0};

    if (!max30102_signal_ok(ppg_range)) {
        if (g_max30102_live_mutex != NULL) {
            (void)osMutexAcquire(g_max30102_live_mutex, osWaitForever);
        }
        g_max30102_live = live;
        if (g_max30102_live_mutex != NULL) {
            (void)osMutexRelease(g_max30102_live_mutex);
        }
        return;
    }

    live.hr = max30102_filter_hr(hr, hr_valid);
    live.hr_valid = (live.hr > 0);

    live.spo2 = max30102_filter_spo2(spo2, spo2_valid);
    live.spo2_valid = (live.spo2 > 0);

    if (g_max30102_live_mutex != NULL) {
        (void)osMutexAcquire(g_max30102_live_mutex, osWaitForever);
    }
    g_max30102_live = live;
    if (g_max30102_live_mutex != NULL) {
        (void)osMutexRelease(g_max30102_live_mutex);
    }
}

void max30102_get_live(max30102_live_t *out)
{
    if (out == NULL) {
        return;
    }

    if (g_max30102_live_mutex != NULL) {
        (void)osMutexAcquire(g_max30102_live_mutex, osWaitForever);
    }
    *out = g_max30102_live;
    if (g_max30102_live_mutex != NULL) {
        (void)osMutexRelease(g_max30102_live_mutex);
    }
}

static void max30102_print_result(int32_t hr, int8_t hr_valid, int32_t spo2, int8_t spo2_valid,
    uint32_t red, uint32_t ir, uint32_t ppg_range, const char *phase)
{
    int dis_hr = max30102_filter_hr(hr, hr_valid);
    int dis_spo2 = max30102_filter_spo2(spo2, spo2_valid);

    max30102_log_lock();
    printf("%s %s HR=%d(raw=%ld,v=%d) SpO2=%d(raw=%ld,v=%d) red=%lu ir=%lu range=%lu\r\n",
        MAX30102_LOG, phase, dis_hr, (long)hr, hr_valid, dis_spo2, (long)spo2, spo2_valid,
        (unsigned long)red, (unsigned long)ir, (unsigned long)ppg_range);
    if (ppg_range < MAX30102_PPG_RANGE_MIN) {
        printf("%s hint: range<%u, press finger evenly and keep still\r\n",
            MAX30102_LOG, (unsigned)MAX30102_PPG_RANGE_MIN);
    } else if (ppg_range > MAX30102_PPG_RANGE_MAX) {
        printf("%s hint: range>%u, finger off or ambient saturation\r\n",
            MAX30102_LOG, (unsigned)MAX30102_PPG_RANGE_MAX);
    }
    max30102_log_unlock();
}

static void max30102_task(void *arg)
{
    unused(arg);

    int32_t n_buf_len = MAX30102_BUF_LEN;
    int32_t spo2 = 0;
    int8_t spo2_valid = 0;
    int32_t hr = 0;
    int8_t hr_valid = 0;
    uint32_t ppg_range;
    int steady_cnt = 0;
    int i;

    osDelay(500);

    if (!max30102_chip_init()) {
        max30102_log_lock();
        printf("%s init failed, check I2C wiring and address 0x%02x\r\n",
            MAX30102_LOG, MAX30102_I2C_ADDR);
        max30102_log_unlock();
        return;
    }

    max30102_log_lock();
    printf("%s warmup: need %d samples (~5s), finger flat on sensor, keep still\r\n",
        MAX30102_LOG, MAX30102_BUF_LEN);
    max30102_log_unlock();

    for (i = 0; i < n_buf_len; i++) {
        if (!max30102_read_one_sample(&g_red_buf[i], &g_ir_buf[i])) {
            g_red_buf[i] = (i > 0) ? g_red_buf[i - 1] : 0;
            g_ir_buf[i] = (i > 0) ? g_ir_buf[i - 1] : 0;
        }
        if ((i + 1) % 100 == 0) {
            ppg_range = max30102_calc_ppg_range(g_red_buf, i + 1);
            max30102_log_lock();
            printf("%s warmup %d/%d red=%lu ir=%lu range=%lu\r\n",
                MAX30102_LOG, i + 1, n_buf_len,
                (unsigned long)g_red_buf[i], (unsigned long)g_ir_buf[i], (unsigned long)ppg_range);
            max30102_log_unlock();
        }
    }

    ppg_range = max30102_calc_ppg_range(g_red_buf, n_buf_len);
    maxim_heart_rate_and_oxygen_saturation(g_ir_buf, n_buf_len, g_red_buf,
        &spo2, &spo2_valid, &hr, &hr_valid);
    max30102_store_live(hr, hr_valid, spo2, spo2_valid, ppg_range);
    max30102_print_result(hr, hr_valid, spo2, spo2_valid, g_red_buf[n_buf_len - 1],
        g_ir_buf[n_buf_len - 1], ppg_range, "first");

    while (1) {
        for (i = 100; i < n_buf_len; i++) {
            g_red_buf[i - 100] = g_red_buf[i];
            g_ir_buf[i - 100] = g_ir_buf[i];
        }

        for (i = 400; i < n_buf_len; i++) {
            if (!max30102_read_one_sample(&g_red_buf[i], &g_ir_buf[i])) {
                g_red_buf[i] = g_red_buf[i - 1];
                g_ir_buf[i] = g_ir_buf[i - 1];
            }
        }

        ppg_range = max30102_calc_ppg_range(g_red_buf, n_buf_len);
        maxim_heart_rate_and_oxygen_saturation(g_ir_buf, n_buf_len, g_red_buf,
            &spo2, &spo2_valid, &hr, &hr_valid);
        max30102_store_live(hr, hr_valid, spo2, spo2_valid, ppg_range);

        steady_cnt++;
        if ((steady_cnt % MAX30102_STEADY_PRINT_N) == 0) {
            max30102_print_result(hr, hr_valid, spo2, spo2_valid, g_red_buf[n_buf_len - 1],
                g_ir_buf[n_buf_len - 1], ppg_range, "steady");
        }
    }
}

void MAX30102_TaskStart(void)
{
    osThreadAttr_t attr = {0};

    if (g_max30102_log_mutex == NULL) {
        g_max30102_log_mutex = osMutexNew(NULL);
    }
    if (g_max30102_live_mutex == NULL) {
        g_max30102_live_mutex = osMutexNew(NULL);
    }

    attr.name = "max30102_task";
    attr.stack_size = MAX30102_TASK_STACK;
    attr.priority = osPriorityBelowNormal;

    if (osThreadNew((osThreadFunc_t)max30102_task, NULL, &attr) != NULL) {
        printf("%s task create ok\r\n", MAX30102_LOG);
    } else {
        printf("%s task create failed\r\n", MAX30102_LOG);
    }
}
