#include "cmsis_os2.h"
#include "app_init.h"
#include "common_def.h"
#include "pinctrl.h"
#include <stdint.h>
#include "gpio.h"
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "i2c.h"
#include "mpu6050_bsp.h"
#include "mpu6050_reg.h"

#define MPU6050_ADDRESS 0x68

static osMutexId_t g_i2c_mutex;

void i2c_bus_mutex_init(void)
{
    if (g_i2c_mutex == NULL) {
        g_i2c_mutex = osMutexNew(NULL);
    }
}

void i2c_bus_lock(void)
{
    if (g_i2c_mutex != NULL) {
        (void)osMutexAcquire(g_i2c_mutex, osWaitForever);
    }
}

void i2c_bus_unlock(void)
{
    if (g_i2c_mutex != NULL) {
        (void)osMutexRelease(g_i2c_mutex);
    }
}

// 全局原始数据
static float AX, AY, AZ, GX, GY, GZ, Temp;

static void app_i2c_init_pin(void)
{
    /* I2C pinmux. */
    uapi_pin_set_mode(CONFIG_I2C_SCL_MASTER_PIN, CONFIG_I2C_MASTER_PIN_MODE);
    uapi_pin_set_mode(CONFIG_I2C_SDA_MASTER_PIN, CONFIG_I2C_MASTER_PIN_MODE);
    // 设置数据线上拉
    uapi_pin_set_pull(CONFIG_I2C_SDA_MASTER_PIN, PIN_PULL_TYPE_STRONG_UP);
    uapi_pin_set_pull(CONFIG_I2C_SCL_MASTER_PIN, PIN_PULL_TYPE_STRONG_UP);
    // 设置默认为低电平
    uapi_gpio_set_val(CONFIG_I2C_SCL_MASTER_PIN, GPIO_LEVEL_HIGH);
    uapi_gpio_set_val(CONFIG_I2C_SDA_MASTER_PIN, GPIO_LEVEL_HIGH);
    printf("i2c_init_pin succ");
}

void MPU6050_WriteReg(uint8_t RegAddress, uint8_t Data)
{
    i2c_data_t mpudata = {0};
    uint8_t databuff[2] = {RegAddress, Data};
    mpudata.send_buf = databuff;
    mpudata.send_len = sizeof(databuff);
    i2c_bus_lock();
    uapi_i2c_master_write(CONFIG_I2C_MASTER_BUS_ID, MPU6050_ADDRESS, &mpudata);
    i2c_bus_unlock();
}

uint8_t MPU6050_ReadReg(uint8_t RegAddress)
{
    uint8_t read_data = 0;
    i2c_data_t mpudata = {0};

    mpudata.send_buf = &RegAddress;
    mpudata.send_len = 1;
    mpudata.receive_buf = &read_data;
    mpudata.receive_len = 1;

    // 使用 write_read 接口（先写寄存器地址，再读数据）
    i2c_bus_lock();
    uint32_t ret = uapi_i2c_master_writeread(CONFIG_I2C_MASTER_BUS_ID, MPU6050_ADDRESS, &mpudata);
    i2c_bus_unlock();
    if (ret != ERRCODE_SUCC) {
        printf("[MPU6050] Read Error: 0x%x\r\n", ret);
    }
    return read_data;
}

void MPU6050_Init(void)
{
    app_i2c_init_pin();
    uapi_i2c_master_init(CONFIG_I2C_MASTER_BUS_ID, I2C_SET_BAUDRATE, I2C_MASTER_ADDR);

    // 复位设备，解除休眠
    MPU6050_WriteReg(MPU6050_PWR_MGMT_1, 0x00);
    MPU6050_WriteReg(MPU6050_PWR_MGMT_2, 0x00);

    // 采样分频: SampleRate = GyroOutputRate / (1 + SMPLRT_DIV)
    // 假设 GyroOutputRate=1kHz, DIV=9 -> 100Hz
    MPU6050_WriteReg(MPU6050_SMPLRT_DIV, 0x09);

    // 低通滤波配置
    MPU6050_WriteReg(MPU6050_CONFIG, 0x06);

    // 陀螺仪量程: ±2000 dps (0x18)
    MPU6050_WriteReg(MPU6050_GYRO_CONFIG, 0x18);

    // 加速度计量程: ±16g (0x18)
    MPU6050_WriteReg(MPU6050_ACCEL_CONFIG, 0x18);

    printf("MPU6050 Init OK\r\n");
}

uint8_t MPU6050_GetID(void)
{
    return MPU6050_ReadReg(MPU6050_WHO_AM_I);
}

void MPU6050_GetData(float *AccX,
                     float *AccY,
                     float *AccZ,
                     float *GyroX,
                     float *GyroY,
                     float *GyroZ,
                     float *Temperature)
{
    uint8_t DataH, DataL;

    // 读取加速度
    DataH = MPU6050_ReadReg(MPU6050_ACCEL_XOUT_H);
    DataL = MPU6050_ReadReg(MPU6050_ACCEL_XOUT_L);
    *AccX = (int16_t)((DataH << 8) | DataL) / 2048.0f; // ±16g -> 2048 LSB/g

    DataH = MPU6050_ReadReg(MPU6050_ACCEL_YOUT_H);
    DataL = MPU6050_ReadReg(MPU6050_ACCEL_YOUT_L);
    *AccY = (int16_t)((DataH << 8) | DataL) / 2048.0f;

    DataH = MPU6050_ReadReg(MPU6050_ACCEL_ZOUT_H);
    DataL = MPU6050_ReadReg(MPU6050_ACCEL_ZOUT_L);
    *AccZ = (int16_t)((DataH << 8) | DataL) / 2048.0f;

    // 读取角速度
    // ±2000 dps -> 16.4 LSB/(°/s) (手册数据)
    DataH = MPU6050_ReadReg(MPU6050_GYRO_XOUT_H);
    DataL = MPU6050_ReadReg(MPU6050_GYRO_XOUT_L);
    *GyroX = (int16_t)((DataH << 8) | DataL) / 16.4f;

    DataH = MPU6050_ReadReg(MPU6050_GYRO_YOUT_H);
    DataL = MPU6050_ReadReg(MPU6050_GYRO_YOUT_L);
    *GyroY = (int16_t)((DataH << 8) | DataL) / 16.4f;

    DataH = MPU6050_ReadReg(MPU6050_GYRO_ZOUT_H);
    DataL = MPU6050_ReadReg(MPU6050_GYRO_ZOUT_L);
    *GyroZ = (int16_t)((DataH << 8) | DataL) / 16.4f;

    // 读取温度
    DataH = MPU6050_ReadReg(MPU6050_TEMP_OUT_H);
    DataL = MPU6050_ReadReg(MPU6050_TEMP_OUT_L);
    *Temperature = (int16_t)((DataH << 8) | DataL) / 340.0f + 36.53f;
}

// ================= 互补滤波 =================
/*
 * 优点：计算简单，资源占用少
 * 缺点：精度一般，动态响应不如卡尔曼
 */
void MPU6050_Get_Angle_Complementary(float *pitch, float *roll, float *yaw)
{
    // 获取最新数据
    MPU6050_GetData(&AX, &AY, &AZ, &GX, &GY, &GZ, &Temp);

    // 计算加速度角度 (静态角度)
    float roll_acc = atan2(AY, AZ) * RAD_TO_DEG;
    float pitch_acc = -atan2(AX, AZ) * RAD_TO_DEG;

    // 陀螺仪积分 (动态角度)
    // 必须使用宏定义的 dt，确保和 task 延时一致
    float roll_gyro = *roll + GX * MPU_SAMPLE_DT;
    float pitch_gyro = *pitch + GY * MPU_SAMPLE_DT;
    float yaw_gyro = *yaw + GZ * MPU_SAMPLE_DT; // Yaw 轴无法用加速度计修正，会有漂移

    // 互补融合
    // alpha 系数：越大越相信陀螺仪(抗震动)，越小越相信加速度计(纠正漂移)
    // 通常取 0.95 ~ 0.98
    const float alpha = 0.95f;

    *roll = alpha * roll_gyro + (1.0f - alpha) * roll_acc;
    *pitch = alpha * pitch_gyro + (1.0f - alpha) * pitch_acc;
    *yaw = yaw_gyro; // Yaw 只能靠陀螺仪，会有累积误差 (Drift)
}

// ================= 卡尔曼滤波=================
/*
 * 简化的卡尔曼滤波器结构体
 */
typedef struct {
    float angle;   // 输出角度
    float bias;    // 陀螺仪零漂
    float P[2][2]; // 误差协方差矩阵
} Kalman_t;

static Kalman_t kalman_roll = {0, 0, {{1, 0}, {0, 1}}};
static Kalman_t kalman_pitch = {0, 0, {{1, 0}, {0, 1}}};

// 卡尔曼运算核心
static float Kalman_GetAngle(Kalman_t *k, float newAngle, float newRate, float dt)
{
    // Q: 过程噪声协方差 (Process Noise Covariance)
    // R: 测量噪声协方差 (Measurement Noise Covariance)
    // 这些参数可以调节滤波器的"滞后性"和"平滑度"
    float Q_angle = 0.001f;
    float Q_bias = 0.003f;
    float R_measure = 0.03f;

    // 预测 (Predict)
    float rate = newRate - k->bias;
    k->angle += dt * rate;

    // 更新协方差矩阵 P
    k->P[0][0] += dt * (dt * k->P[1][1] - k->P[0][1] - k->P[1][0] + Q_angle);
    k->P[0][1] -= dt * k->P[1][1];
    k->P[1][0] -= dt * k->P[1][1];
    k->P[1][1] += Q_bias * dt;

    // 更新 (Update) / 修正
    float S = k->P[0][0] + R_measure; // 预测误差
    float K[2];                       // 卡尔曼增益
    K[0] = k->P[0][0] / S;
    K[1] = k->P[1][0] / S;

    float y = newAngle - k->angle; // 角度残差

    k->angle += K[0] * y;
    k->bias += K[1] * y;

    // 更新后验估计协方差
    float P00_temp = k->P[0][0];
    float P01_temp = k->P[0][1];

    k->P[0][0] -= K[0] * P00_temp;
    k->P[0][1] -= K[0] * P01_temp;
    k->P[1][0] -= K[1] * P00_temp;
    k->P[1][1] -= K[1] * P01_temp;

    return k->angle;
}

void MPU6050_Get_Angle_Kalman(float *pitch, float *roll, float *yaw)
{
    // 获取数据
    MPU6050_GetData(&AX, &AY, &AZ, &GX, &GY, &GZ, &Temp);

    // 计算观测角度 (加速度计)
    float roll_acc = atan2(AY, AZ) * RAD_TO_DEG;
    float pitch_acc = -atan2(AX, AZ) * RAD_TO_DEG;

    // 卡尔曼融合
    *roll = Kalman_GetAngle(&kalman_roll, roll_acc, GX, MPU_SAMPLE_DT);
    *pitch = Kalman_GetAngle(&kalman_pitch, pitch_acc, GY, MPU_SAMPLE_DT);

    // Yaw 轴依然只能积分，因为没有磁力计
    *yaw = *yaw + GZ * MPU_SAMPLE_DT;
}