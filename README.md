# WS63 智能健康监测终端

基于海思 WS63 的多传感融合健康监测示例：IMU 跌倒检测、PPG 心率血氧、环境光控灯、本地语音告警，以及 Wi-Fi/MQTT 云端上报与 4G DTU 备份链路。

> 本仓库为 **应用层示例 + Web 监测页面**，需配合 [HiSpark WS63 SDK](https://gitee.com/HiSpark) 编译烧录。

## 功能概览

| 模块 | 说明 |
|------|------|
| MPU6050 | I2C 姿态解算，跌倒判定 |
| MAX30102 | 心率 / 血氧 PPG |
| 光敏 + LED | 昼夜自动补光 |
| JQ8900 | 跌倒本地语音播报 |
| Wi-Fi + MQTT | 主上行通道（EMQX） |
| 4G DTU | Wi-Fi 不可用时的 JSON 透传 / 短信兜底 |
| SLE 双板（可选） | Master + Key 远程触发 |

## 目录结构

```
├── firmware/10_iic/     # WS63 固件示例（放入 SDK 对应目录编译）
├── web/                 # EMQX MQTT 监测页面（浏览器直接打开）
└── docs/                # 工程说明文档
```

## 快速开始

### 1. 获取 SDK

从 HiSpark 官方渠道获取 WS63 LiteOS SDK，将本仓库 `firmware/10_iic/` **整个目录**复制到：

```
<SDK>/src/application/samples/course/10_iic/
```

### 2. 配置 WiFi / MQTT

```bash
cd firmware/10_iic/config
cp app_config.h.example app_config.h
# 编辑 app_config.h，填入你的 WiFi、EMQX、手机号等
```

> `app_config.h` 已加入 `.gitignore`，请勿将真实密钥提交到公开仓库。

### 3. 编译选项（menuconfig）

依次开启：

1. `SAMPLE_ENABLE`
2. `ENABLE_COURSE_SAMPLE`
3. `SAMPLE_SUPPORT_IIC`
4. （可选）`BOARD_ROLE_MASTER` / `BOARD_ROLE_KEY`

### 4. 硬件引脚（默认）

| 模块 | 接口 | 引脚 |
|------|------|------|
| MPU6050 / MAX30102 | I2C1 400kHz | SCL=GPIO15, SDA=GPIO16 |
| MAX30102 INT | GPIO | GPIO2 |
| 光敏 DO | GPIO | GPIO14 |
| LED 控制 | GPIO | GPIO10 |
| JQ8900 | GPIO | VPP=GPIO12, BUSY=GPIO13 |
| 4G DTU | UART2 115200 | TX=GPIO7, RX=GPIO8 |

### 5. Web 监测

1. 在 [EMQX Cloud](https://www.emqx.com/) 或自建 Broker 创建实例
2. 编辑 `web/emqx_pc_mqtt_helper.html` 中的 `YOUR_EMQX_HOST`、`YOUR_AMAP_WEB_KEY`（地图功能可选）
3. 用浏览器打开 HTML，连接 MQTT 并订阅 `ws63/001/up`

## MQTT 主题约定

| 主题 | 方向 | 说明 |
|------|------|------|
| `ws63/001/up` | 设备 → 云 | 姿态、心率血氧、光环境 JSON |
| `ws63/001/down` | 云 → 设备 | 下行控制（如 DHT11 读取命令） |
| `ws63/001/status` | 设备 → 云 | 在线状态 |

## 第三方依赖

- **WS63 SDK** — Apache 2.0（华为 / 海思）
- **Eclipse Paho MQTT** — SDK 内置
- **MAX30102 算法** — Maxim 参考实现
- **SLE 示例代码** — 含 HiSilicon 版权声明，请遵循 SDK 许可

## 文档

详见 [`docs/工程报告_WS63智能健康监测终端.md`](docs/工程报告_WS63智能健康监测终端.md)。

## License

Apache License 2.0 — 见 [LICENSE](LICENSE)。
