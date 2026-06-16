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
#define LED_PIN 2  // 大多数ESP32开发板板载LED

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
    // 收到数据时快速闪烁LED
    digitalWrite(LED_PIN, HIGH);
    delay(50);
    digitalWrite(LED_PIN, LOW);
    
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, incomingData, len);
    
    if (error) {
        // JSON解析失败：LED长亮2秒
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
    digitalWrite(LED_PIN, HIGH);  // 启动时LED亮
    delay(500);
    digitalWrite(LED_PIN, LOW);
    
    if(!display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS)) {
        // OLED初始化失败：LED快闪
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
        // ESP-NOW失败：LED慢闪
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
    
    // 心跳闪烁：有数据时快，无数据时慢
    unsigned long interval = currentData.valid ? 1000 : 200;
    if (millis() - lastBlink > interval) {
        lastBlink = millis();
        ledState = !ledState;
        digitalWrite(LED_PIN, ledState);
    }
    
    delay(500);
}
