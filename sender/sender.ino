#include <Arduino.h>
#include <esp_now.h>
#include <WiFi.h>

#define BUFFER_SIZE 1024
uint8_t rx_buffer[BUFFER_SIZE];
uint16_t rx_index = 0;
bool frame_started = false;
uint16_t expected_length = 0;

// 替换为 ESP32-B 的实际 MAC 地址
uint8_t broadcastAddress[] = {0x3C, 0x71, 0xBF, 0x0E, 0x79, 0x9C};

void OnDataSent(const wifi_tx_info_t *tx_info, esp_now_send_status_t status) {
    // 空回调，不打印任何调试
}

void setup() {
    // 注意：这里开启 Serial 只是为了接收树莓派数据
    // 不要打印任何调试信息，否则会污染数据流
    Serial.begin(115200);
    
    WiFi.mode(WIFI_STA);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);
    
    if (esp_now_init() != ESP_OK) {
        return;  // 静默失败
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
                    // 只发送有效长度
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
