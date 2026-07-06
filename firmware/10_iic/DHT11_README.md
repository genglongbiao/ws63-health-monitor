# DHT11 温湿度集成说明（WS63 / 10_iic）

## 1. 功能概述

在 `10_iic` 工程中，将 DHT11 温湿度模块接入 WS63 主板，通过 **网页按需读取**，经 EMQX/MQTT 返回结果。

- **硬件**：DHT11 DATA → GPIO14（板子 pin 8），VDD 3.3V，GND 共地；模块自带 4.7kΩ 上拉
- **触发方式**：网页点击 `GET TH`，下发 MQTT 指令，主板读一次 DHT11
- **回传方式**：`ws63/001/up` 发布 JSON，网页 DHT11 面板显示
- **不影响**：MPU6050、WiFi/MQTT 周期上云、4G DTU、JQ8900、SLE 等原有功能

---

## 2. 为什么比 STM32 例程难很多

STM32 裸机例程常见做法：

```c
__disable_irq();
delay_us(30);
读一位;
__enable_irq();
```

在 WS63 `10_iic` 上 **不能照搬**，原因如下。

| 问题 | 后果 |
|------|------|
| 关中断读 40 位（约 5~15ms） | NMI / 看门狗重启，WiFi 整体挂掉 |
| GPIO 切 INPUT 默认开 debounce | 26~70µs 脉冲被滤掉 → 读不到响应 |
| LiteOS + WiFi 任务抢占 | 固定 `delay_us` 采样点错位 |
| `uapi_gpio_*` 内部已有 irq lock | 外层再锁会嵌套不稳定 |

**结论**：难点不在 DHT11 协议本身，而在 **RTOS + WiFi 环境下的微秒时序**。

---

## 3. 最终方案思路

### 3.1 按需读取，不做周期轮询

DHT11 刷新慢（通常 ≥1s，实际建议 ≥2s）。采用 **事件驱动**：

```
网页 GET TH
  → MQTT down: {"cmd":"get_th"}
  → mqtt_message_arrived 只置位事件（不直接读传感器）
  → dht11_task 收到事件后读 DHT11
  → MQTT up 回传 JSON
```

与 JQ8900 类似：**回调里只 PostEvent，真正读数在独立任务里完成**。

### 3.2 TCXO 脉宽测量（非 GPIO 中断）

最终驱动采用 **任务内 TCXO 紧轮询**，不用 GPIO 双边沿中断收边沿。

原因：DHT11 的 0 位 HIGH 仅约 26µs，WS63 的 `uapi_gpio_register_isr_func` 回调链路较重，中断方案会出现边沿数不稳定（77、82、1 等）。

**读位方式**（符合 DHT11 手册）：

- 每位：先 LOW ~50µs，再 HIGH
  - **0**：HIGH ~26µs
  - **1**：HIGH ~70µs
- 用 `uapi_tcxo_get_us()` 量 HIGH 持续时间
- 阈值 40µs：`<40` → 0，`≥40` → 1

### 3.3 读数时临时提优先级

- 常态：`dht11_task` 为 `BelowNormal`，阻塞等事件
- 读数时：临时 `AboveNormal`，约 20ms reset + 数 ms 读 40 位
- **禁止** 关长中断 / `osal_kthread_lock`

### 3.4 冷却与重试

| 机制 | 值 | 作用 |
|------|-----|------|
| 主板两次读间隔 | 2.2s | 避免 DHT11 未就绪 |
| 内部重试 | 3 次，间隔 2.2s | 偶发失败可恢复 |
| 网页 GET TH 冷却 | 2.2s | 防止连点 |

---

## 4. DHT11 协议与驱动流程

### 4.1 一次通信四段

1. **主机起始**：拉低 ≥18ms → 释放总线（切 INPUT，靠上拉拉高）
2. **传感器应答**：LOW ~80µs → HIGH ~80µs → LOW
3. **40 位数据**：每位 LOW ~50µs + HIGH 26/70µs
4. **校验**：byte0+byte1+byte2+byte3 == byte4

### 4.2 驱动实现要点（`dht11_bsp.c`）

1. **起始**：OUTPUT 拉低 20ms → `dht11_release_bus()` 切 INPUT 并关 debounce
2. **应答**：`dht11_wait_level()` 等 LOW → HIGH → LOW
3. **数据**：循环 40 次 `dht11_measure_high_us()` 测脉宽判 0/1
4. **GPIO**：INPUT 必须 HAL 层关 debounce（uapi 无公开 API）
5. **上拉**：`PIN_PULL_TYPE_UP`，与模块 4.7kΩ 不冲突

---

## 5. 系统架构

```mermaid
sequenceDiagram
    participant Web as emqx_pc_mqtt_helper
    participant EMQX as EMQX
    participant MqttCb as mqtt_message_arrived
    participant DhtTask as dht11_task
    participant DHT as DHT11_GPIO14

    Web->>EMQX: publish down get_th
    EMQX->>MqttCb: 下行消息
    MqttCb->>DhtTask: osEventFlagsSet
    DhtTask->>DhtTask: 提优先级 + 冷却检查
    DhtTask->>DHT: Reset + TCXO 读 40 位
    DhtTask->>EMQX: publish up JSON
    EMQX->>Web: 订阅 up 更新面板
```

---

## 6. MQTT 协议

### 下行（网页 → 设备）

- **Topic**：`ws63/001/down`
- **Payload**：

```json
{"cmd":"get_th","from":"pc_helper"}
```

### 上行（设备 → 网页）

- **Topic**：`ws63/001/up`

成功：

```json
{"device":"ws63_001","type":"dht11","ok":true,"temp":30.5,"humidity":58.0}
```

失败：

```json
{"device":"ws63_001","type":"dht11","ok":false,"err":"RESP_LOW"}
```

---

## 7. 相关文件

| 文件 | 说明 |
|------|------|
| `dht11_bsp.h` / `dht11_bsp.c` | DHT11 驱动：Init、Read、错误码 |
| `main.c` | `dht11_task`、MQTT 解析 `get_th`、结果上报 |
| `CMakeLists.txt` | 编译 `dht11_bsp.c` |
| `Kconfig` | `DHT11_DATA_GPIO` 默认 14 |
| `emqx_pc_mqtt_helper.html` | GET TH 按钮、DHT11 面板、2.2s 冷却 |

---

## 8. 调试与常见错误

### 串口日志

- 成功：`[DHT11] T=xx.x C H=xx.x % ...`
- 失败：`DHT11 read failed: <err> edges=... level=...`

### 错误码含义

| err | 含义 |
|-----|------|
| `RESP_LOW` | 释放总线后 DHT11 没拉低应答 → 接线/上电/模块未就绪 |
| `RESP_HIGH` | 应答 LOW 后没拉高 |
| `DATA_START` | 应答 HIGH 后没进入数据段 |
| `EDGE_COUNT` | 某位脉宽没测到 |
| `CHECKSUM` | 40 位读到但校验失败 |
| `TIMEOUT` | 等待电平超时 |

### 上电第一次容易失败

DHT11 上电后需稳定约 1~2s，且 WiFi/MQTT 刚连上时系统负载高。建议：

- 上电后等 3~5 秒再点 GET TH
- 或代码里 `dht11_task` 启动后延迟 3s 再响应首次请求

### 与 JQ8900 对比

| | JQ8900 | DHT11 |
|--|--------|-------|
| 方向 | 主机只发（OUTPUT） | 主机发 + 从机回（INPUT 读 µs 脉冲） |
| 时序 | ms 级 | µs 级 |
| 关中断 | 偶发 ~12ms/字节可行 | 关长中断会 NMI |

---

## 9. 方案演进（简要）

1. **bit-bang + 关中断** → NMI，整机挂
2. **TCXO 任务轮询** → 易被 WiFi 抢占
3. **GPIO ISR + TCXO 时间戳** → 边沿数不稳定（26µs 太短）
4. **TCXO 任务紧轮询 + 按需读取 + 提优先级 + 2.2s 冷却** → 当前完工方案

---

## 10. 使用说明

1. 编译烧录 `10_iic`（增量编译即可，勿随意 `-c` 全清）
2. 打开 `emqx_pc_mqtt_helper.html`，连接 EMQX
3. 上电稳定 3~5 秒后，点 **GET TH**
4. 在 DHT11 温湿度面板或消息区查看结果
5. 两次读取间隔建议 ≥2.2s（网页会自动冷却提示）
