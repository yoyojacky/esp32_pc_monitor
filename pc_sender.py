#!/usr/bin/env python3
import serial
import json
import time
import psutil
import subprocess
import struct

# 配置
SERIAL_PORT = '/dev/ttyUSB0'  # 根据实际设备调整
BAUD_RATE = 115200

def get_system_info():
    """收集系统状态信息"""
    info = {}
    
    # CPU信息
    cpu_percent = psutil.cpu_percent(interval=0.5)
    cpu_freq = psutil.cpu_freq()
    cpu_count = psutil.cpu_count()
    info['cpu'] = {
        'usage': round(cpu_percent, 1),
        'freq': round(cpu_freq.current, 0) if cpu_freq else 0,
        'cores': cpu_count
    }
    
    # 内存信息
    mem = psutil.virtual_memory()
    info['memory'] = {
        'total': round(mem.total / (1024**3), 2),      # GB
        'used': round(mem.used / (1024**3), 2),          # GB
        'percent': mem.percent,
        'available': round(mem.available / (1024**3), 2) # GB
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
        'sent': round(net_io.bytes_sent / (1024**2), 2),   # MB
        'recv': round(net_io.bytes_recv / (1024**2), 2),   # MB
        'packets_sent': net_io.packets_sent,
        'packets_recv': net_io.packets_recv
    }
    
    # 温度 (树莓派特有)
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
    
    # 负载均衡
    load1, load5, load15 = psutil.getloadavg()
    info['load'] = {
        '1min': round(load1, 2),
        '5min': round(load5, 2),
        '15min': round(load15, 2)
    }
    
    # 时间戳
    info['timestamp'] = time.strftime('%H:%M:%S')
    
    return info

def send_to_esp32(ser, data):
    """发送JSON数据到ESP32，添加帧头帧尾确保数据完整性"""
    json_str = json.dumps(data, separators=(',', ':'))
    # 协议: [0xAA][0x55][长度低字节][长度高字节][JSON数据][0xBB][0xCC]
    data_bytes = json_str.encode('utf-8')
    length = len(data_bytes)
    
    packet = bytearray()
    packet.append(0xAA)  # 帧头1
    packet.append(0x55)  # 帧头2
    packet.append(length & 0xFF)  # 长度低字节
    packet.append((length >> 8) & 0xFF)  # 长度高字节
    packet.extend(data_bytes)  # 数据
    packet.append(0xBB)  # 帧尾1
    packet.append(0xCC)  # 帧尾2
    
    ser.write(packet)
    ser.flush()

def main():
    print(f"Connecting to {SERIAL_PORT} at {BAUD_RATE}...")
    try:
        ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=1)
        print("Connected. Sending system data every 2 seconds...")
        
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
                
    except serial.SerialException as e:
        print(f"Serial error: {e}")
        print("Please check USB connection and permissions")

if __name__ == '__main__':
    main()
