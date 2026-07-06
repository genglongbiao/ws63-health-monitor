#ifndef _MPU6050_BSP_H_
#define _MPU6050_BSP_H_

#include <stdint.h>

// I2C配置
#define I2C_MASTER_ADDR 0x0
#define I2C_SLAVE_ADDR MPU6050_ADDRESS
#define I2C_SET_BAUDRATE 400000 // 400k Hz
#define CONFIG_I2C_MASTER_BUS_ID 1
#define CONFIG_I2C_SCL_MASTER_PIN 15
#define CONFIG_I2C_SDA_MASTER_PIN 16
#define CONFIG_I2C_MASTER_PIN_MODE 2

// 采样时间配置 (对应 main.c 中的 osDelay)
#define MPU_SAMPLE_DT_MS 1  // 10ms 采样周期
#define MPU_SAMPLE_DT 0.01f // 0.01s 秒

// 常量定义
#define RAD_TO_DEG 57.2957795f // 180 / PI

// 函数声明
void i2c_bus_mutex_init(void);
void i2c_bus_lock(void);
void i2c_bus_unlock(void);

void MPU6050_Init(void);
uint8_t MPU6050_GetID(void);

// 获取原始数据
void MPU6050_GetData(float *AccX,
                     float *AccY,
                     float *AccZ,
                     float *GyroX,
                     float *GyroY,
                     float *GyroZ,
                     float *Temperature);

// 角度解算 (互补滤波)
void MPU6050_Get_Angle_Complementary(float *pitch, float *roll, float *yaw);

// 更好的解算方法：卡尔曼滤波
void MPU6050_Get_Angle_Kalman(float *pitch, float *roll, float *yaw);

#endif