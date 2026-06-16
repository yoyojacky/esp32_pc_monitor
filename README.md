# 树莓派 + ESP32 系统监控无线显示项目

## 项目概述

通过树莓派采集系统状态信息（CPU、内存、磁盘、网络、温度等），经 USB 串口发送给 ESP32-A，ESP32-A 通过 ESP-NOW 无线协议转发给 ESP32-B，ESP32-B 驱动 0.96 英寸 OLED 屏幕实时显示。

```
┌──────────────┐    USB串口  ┌──────────────┐    ESP-NOW   ┌──────────────┐
│   树莓派     │  115200bps  │  ESP32-A     │  无线传输    │  ESP32-B     │
│  (数据收集)  │ ───────────>│ (接收/转发)  │ ───────────> │ (显示终端)   │
│              │  JSON+帧协议│              │              │ + OLED 0.96" │
└──────────────┘             └──────────────┘              └──────────────┘
```

---

## 一、树莓派端配置

### 1.1 安装依赖

```bash
sudo apt update
sudo apt install python3-pip minicom
pip3 install pyserial psutil
```

### 1.2 数据采集与发送脚本

创建 `~/system_monitor.py`：

```python
#!/usr/bin/env python3
import serial
import json
import time
import psutil

SERIAL_PORT = '/dev/ttyUSB0'  # 根据实际设备调整
BAUD_RATE = 115200

def get_system_info():
    info = {}
    
    # CPU信息
    cpu_percent = psutil.cpu_percent(interval=0.5)
    cpu_freq = psutil.cpu_freq()
    info['cpu'] = {
        'usage': round(cpu_percent, 1),
        'freq': round(cpu_freq.current, 0) if cpu_freq else 0,
        'cores': psutil.cpu_count()
    }
    
    # 内存信息
    mem = psutil.virtual_memory()
    info['memory'] = {
        'total': round(mem.total / (1024**3), 2),
        'used': round(mem.used / (1024**3), 2),
        'percent': mem.percent,
        'available': round(mem.available / (1024**3), 2)
    }
    
    # 磁盘信息
    disk = psutil.disk_usage('/')
    info['disk'] = {
        'total': round(disk.total / (1024**3), 2),
        'used': round(disk.used / (1024**3), 2),
        'percent': disk.percent,
        'free': round(disk.free / (1024**3), 2)
    }
    
    # 网络信息
    net_io = psutil.net_io_counters()
    info['network'] = {
        'sent': round(net_io.bytes_sent / (1024**2), 2),
        'recv': round(net_io.bytes_recv / (1024**2), 2),
        'packets_sent': net_io.packets_sent,
        'packets_recv': net_io.packets_recv
    }
    
    # 温度
    try:
        temp = psutil.sensors_temperatures()
        if 'cpu_thermal' in temp:
            info['temperature'] = round(temp['cpu_thermal'][0].current, 1)
        else:
            info['temperature'] = 0
    except:
        info['temperature'] = 0
    
    # 运行时间
    uptime = time.time() - psutil.boot_time()
    info['uptime'] = {
        'days': int(uptime // 86400),
        'hours': int((uptime % 86400) // 3600),
        'minutes': int((uptime % 3600) // 60)
    }
    
    # 负载
    load1, load5, load15 = psutil.getloadavg()
    info['load'] = {
        '1min': round(load1, 2),
        '5min': round(load5, 2),
        '15min': round(load15, 2)
    }
    
    info['timestamp'] = time.strftime('%H:%M:%S')
    return info

def send_to_esp32(ser, data):
    """发送JSON数据，使用帧头帧尾协议保证数据完整性"""
    json_str = json.dumps(data, separators=(',', ':'))
    data_bytes = json_str.encode('utf-8')
    length = len(data_bytes)
    
    # 协议: [0xAA][0x55][长度低][长度高][JSON数据][0xBB][0xCC]
    packet = bytearray()
    packet.append(0xAA)
    packet.append(0x55)
    packet.append(length & 0xFF)
    packet.append((length >> 8) & 0xFF)
    packet.extend(data_bytes)
    packet.append(0xBB)
    packet.append(0xCC)
    
    ser.write(packet)
    ser.flush()

def main():
    print(f"Connecting to {SERIAL_PORT} at {BAUD_RATE}...")
    ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=1)
    print("Connected. Sending data every 2 seconds...")
    
    while True:
        try:
            data = get_system_info()
            send_to_esp32(ser, data)
            print(f"[{data['timestamp']}] CPU:{data['cpu']['usage']}% "
                  f"MEM:{data['memory']['percent']}% "
                  f"TEMP:{data['temperature']}°C")
            time.sleep(2)
        except Exception as e:
            print(f"Error: {e}")
            time.sleep(1)

if __name__ == '__main__':
    main()
```

### 1.3 创建 systemd 开机自启服务

创建 `/etc/systemd/system/system-monitor.service`：

```ini
[Unit]
Description=System Monitor to ESP32
After=network.target

[Service]
Type=simple
User=pi
ExecStart=/usr/bin/python3 /home/pi/system_monitor.py
Restart=always
RestartSec=5

[Install]
WantedBy=multi-user.target
```

启用服务：
```bash
sudo systemctl daemon-reload
sudo systemctl enable system-monitor.service
sudo systemctl start system-monitor.service
```

---

## 二、ESP32-A 端（数据接收/转发）

### 2.1 需要安装的库

- ESP32 Arduino Core（通过 Arduino IDE 或 arduino-cli）

### 2.2 完整代码

```cpp
#include <Arduino.h>
#include <esp_now.h>
#include <WiFi.h>

#define BUFFER_SIZE 1024
uint8_t rx_buffer[BUFFER_SIZE];
uint16_t rx_index = 0;
bool frame_started = false;
uint16_t expected_length = 0;

// 替换为 ESP32-B 的实际 MAC 地址
uint8_t broadcastAddress[] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};

void OnDataSent(const wifi_tx_info_t *tx_info, esp_now_send_status_t status) {
    // 空回调，不输出调试信息以免污染串口数据流
}

void setup() {
    Serial.begin(115200);
    
    WiFi.mode(WIFI_STA);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);  // 降低功耗，避免USB供电不足
    
    if (esp_now_init() != ESP_OK) {
        return;
    }
    
    esp_now_register_send_cb(OnDataSent);
    
    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, broadcastAddress, 6);
    peerInfo.channel = 0;
    peerInfo.encrypt = false;
    
    if (esp_now_add_peer(&peerInfo) != ESP_OK) {
        return;
    }
}

void loop() {
    while (Serial.available()) {
        uint8_t byte = Serial.read();
        
        if (!frame_started) {
            static uint8_t header_state = 0;
            if (byte == 0xAA) header_state = 1;
            else if (header_state == 1 && byte == 0x55) {
                frame_started = true;
                header_state = 0;
                rx_index = 0;
            } else {
                header_state = 0;
            }
        } else {
            if (rx_index < 2) {
                if (rx_index == 0) expected_length = byte;
                else expected_length |= (byte << 8);
                rx_index++;
            } else if (rx_index < (2 + expected_length)) {
                if (rx_index - 2 < BUFFER_SIZE) {
                    rx_buffer[rx_index - 2] = byte;
                }
                rx_index++;
            } else {
                static uint8_t footer_state = 0;
                if (byte == 0xBB) footer_state = 1;
                else if (footer_state == 1 && byte == 0xCC) {
                    uint16_t send_len = expected_length;
                    if (send_len > BUFFER_SIZE) send_len = BUFFER_SIZE;
                    esp_now_send(broadcastAddress, rx_buffer, send_len);
                    frame_started = false;
                    footer_state = 0;
                } else {
                    frame_started = false;
                    footer_state = 0;
                }
            }
        }
    }
}
```

### 2.3 编译上传

```bash
arduino-cli compile --fqbn esp32:esp32:esp32 -p /dev/ttyUSB0 --upload .
```

---

## 三、ESP32-B 端（显示终端）

### 3.1 需要安装的库

```bash
arduino-cli lib install "Adafruit SSD1306"
arduino-cli lib install "Adafruit GFX Library"
arduino-cli lib install ArduinoJson
```

### 3.2 硬件连接

| ESP32-B | OLED 0.96" (I2C) |
|---------|------------------|
| 3.3V | VCC |
| GND | GND |
| GPIO21 | SDA |
| GPIO22 | SCL |

### 3.3 完整代码

```cpp
#include <Arduino.h>
#include <esp_now.h>
#include <WiFi.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ArduinoJson.h>

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define SCREEN_ADDRESS 0x3C
#define LED_PIN 2

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

struct SystemData {
    float cpu_usage = 0;
    float cpu_freq = 0;
    int memory_percent = 0;
    float memory_used = 0;
    float memory_total = 0;
    int disk_percent = 0;
    float temperature = 0;
    float net_sent = 0;
    float net_recv = 0;
    char timestamp[10] = "00:00:00";
    int uptime_days = 0;
    int uptime_hours = 0;
    int uptime_minutes = 0;
    bool valid = false;
};

SystemData currentData;
unsigned long lastDataTime = 0;
const unsigned long DATA_TIMEOUT = 10000;
unsigned long lastBlink = 0;
bool ledState = false;

void OnDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *incomingData, int len) {
    digitalWrite(LED_PIN, HIGH);
    delay(50);
    digitalWrite(LED_PIN, LOW);
    
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, incomingData, len);
    
    if (error) {
        digitalWrite(LED_PIN, HIGH);
        delay(2000);
        digitalWrite(LED_PIN, LOW);
        return;
    }
    
    currentData.cpu_usage = doc["cpu"]["usage"].as<float>();
    currentData.cpu_freq = doc["cpu"]["freq"].as<float>();
    currentData.memory_percent = doc["memory"]["percent"].as<int>();
    currentData.memory_used = doc["memory"]["used"].as<float>();
    currentData.memory_total = doc["memory"]["total"].as<float>();
    currentData.disk_percent = doc["disk"]["percent"].as<int>();
    currentData.temperature = doc["temperature"].as<float>();
    currentData.net_sent = doc["network"]["sent"].as<float>();
    currentData.net_recv = doc["network"]["recv"].as<float>();
    
    const char* ts = doc["timestamp"].as<const char*>();
    if (ts) {
        strncpy(currentData.timestamp, ts, 9);
        currentData.timestamp[9] = '\0';
    }
    
    currentData.uptime_days = doc["uptime"]["days"].as<int>();
    currentData.uptime_hours = doc["uptime"]["hours"].as<int>();
    currentData.uptime_minutes = doc["uptime"]["minutes"].as<int>();
    
    currentData.valid = true;
    lastDataTime = millis();
}

void drawProgressBar(int x, int y, int width, int height, int percent) {
    display.drawRect(x, y, width, height, SSD1306_WHITE);
    int fillWidth = (width - 2) * percent / 100;
    if (fillWidth > 0) {
        display.fillRect(x + 1, y + 1, fillWidth, height - 2, SSD1306_WHITE);
    }
}

void displayData() {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    
    if (!currentData.valid || (millis() - lastDataTime > DATA_TIMEOUT)) {
        display.setCursor(20, 28);
        display.print("Waiting for data...");
        display.display();
        return;
    }
    
    display.setCursor(0, 0);
    display.print("RPI ");
    display.print(currentData.timestamp);
    display.print(" ");
    display.print(currentData.uptime_days);
    display.print("d");
    
    display.setCursor(0, 10);
    display.print("CPU:");
    display.print(currentData.cpu_usage, 0);
    display.print("% ");
    display.print(currentData.cpu_freq / 1000, 1);
    display.print("G");
    drawProgressBar(0, 19, 60, 6, (int)currentData.cpu_usage);
    
    display.setCursor(80, 10);
    display.print("T:");
    display.print(currentData.temperature, 1);
    display.print("C");
    
    display.setCursor(0, 28);
    display.print("MEM:");
    display.print(currentData.memory_used, 1);
    display.print("/");
    display.print(currentData.memory_total, 0);
    display.print("G");
    drawProgressBar(0, 37, 60, 6, currentData.memory_percent);
    
    display.setCursor(0, 46);
    display.print("DSK:");
    display.print(currentData.disk_percent);
    display.print("%");
    drawProgressBar(0, 55, 60, 6, currentData.disk_percent);
    
    display.setCursor(80, 28);
    display.print("NET TX:");
    display.setCursor(80, 37);
    display.print(currentData.net_sent, 0);
    display.print("M");
    display.setCursor(80, 46);
    display.print("RX:");
    display.print(currentData.net_recv, 0);
    display.print("M");
    
    display.display();
}

void setup() {
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, HIGH);
    delay(500);
    digitalWrite(LED_PIN, LOW);
    
    if(!display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS)) {
        for (;;) {
            digitalWrite(LED_PIN, !digitalRead(LED_PIN));
            delay(100);
        }
    }
    display.clearDisplay();
    display.setCursor(20, 28);
    display.print("Init...");
    display.display();
    
    WiFi.mode(WIFI_STA);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
    
    if (esp_now_init() != ESP_OK) {
        display.clearDisplay();
        display.setCursor(10, 28);
        display.print("ESP-NOW Fail!");
        display.display();
        for (;;) {
            digitalWrite(LED_PIN, !digitalRead(LED_PIN));
            delay(500);
        }
    }
    
    esp_now_register_recv_cb(OnDataRecv);
    
    display.clearDisplay();
    display.setCursor(20, 28);
    display.print("Ready");
    display.display();
    delay(1000);
}

void loop() {
    displayData();
    
    unsigned long interval = currentData.valid ? 1000 : 200;
    if (millis() - lastBlink > interval) {
        lastBlink = millis();
        ledState = !ledState;
        digitalWrite(LED_PIN, ledState);
    }
    
    delay(500);
}
```

---

## 四、ESP32-B LED 状态诊断

| LED 行为 | 含义 |
|---------|------|
| 启动时亮0.5秒然后灭 | 正常启动 |
| 快闪（100ms间隔） | OLED 初始化失败 |
| 慢闪（500ms间隔） | ESP-NOW 初始化失败 |
| 收到数据时短闪（50ms） | 收到 ESP-NOW 数据 |
| 收到数据后长亮2秒 | JSON 解析失败 |
| 持续慢闪（1秒间隔） | 等待数据（未收到） |
| 持续快闪（0.5秒间隔） | 数据正常接收中 |

---

## 五、常见问题与解决

### 5.1 串口权限问题

```bash
sudo usermod -a -G dialout $USER
# 重新登录生效
```

### 5.2 USB 供电不足（Errno 5）

- 使用带独立供电的 USB Hub
- 或降低 ESP32 发射功率：`WiFi.setTxPower(WIFI_POWER_8_5dBm)`

### 5.3 获取 ESP32 MAC 地址

```cpp
#include <WiFi.h>
void setup() { Serial.begin(115200); WiFi.mode(WIFI_STA); Serial.println(WiFi.macAddress()); }
void loop() {}
```

### 5.4 ESP32 Arduino 3.x API 变更

- 发送回调：`void OnDataSent(const wifi_tx_info_t *tx_info, esp_now_send_status_t status)`
- 接收回调：`void OnDataRecv(const esp_now_recv_info_t *recv_info, const uint8_t *data, int len)`
- ArduinoJson 7.x 使用 `JsonDocument` 和 `.as<T>()`

### 5.5 串口调试注意事项

ESP32-A 的 `Serial` 同时用于接收树莓派二进制数据和打印调试会互相干扰。生产环境应移除所有 `Serial.println()` 调试输出。

---

## 六、项目文件结构

```
~/ESP32-PC/
├── pc_sender.py              # 树莓派数据采集脚本
├── system-monitor.service    # systemd 服务配置
├── sender/
│   └── sender.ino            # ESP32-A 转发程序
└── monitor-esp32/
    └── monitor-esp32.ino     # ESP32-B 显示程序
```

---

## 七、参考命令

```bash
# 查看串口设备
ls /dev/ttyUSB* /dev/ttyACM*

# 查看服务日志
sudo journalctl -u system-monitor -f

# 串口监视器
minicom -D /dev/ttyUSB0 -b 115200

# 编译上传 ESP32
arduino-cli compile --fqbn esp32:esp32:esp32 -p /dev/ttyUSB0 --upload .

# 安装库
arduino-cli lib install ArduinoJson
arduino-cli lib install "Adafruit SSD1306"
arduino-cli lib install "Adafruit GFX Library"
```

---
