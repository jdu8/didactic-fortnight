# ESP32-CAM Rectangle Detection

Simple web server for ESP32-CAM that streams images and detects rectangular screens (TVs).

## Setup

1. Update WiFi credentials in `src/main.cpp`:
   ```cpp
   const char* ssid = "YOUR_SSID";
   const char* password = "YOUR_PASSWORD";
   ```

2. Build and upload using PlatformIO:
   ```bash
   pio run -t upload
   ```

3. Open Serial Monitor to get the IP address

4. Navigate to `http://<ESP32_IP>/` in your browser

## Features

- WebSocket-based image streaming (~10 FPS)
- Simple Sobel edge detection for rectangle finding
- Filters for TV-like aspect ratios (16:9, etc.)
- Real-time overlay drawing of detected rectangles

## Limitations

- Basic detection - works best with high contrast screens
- ESP32 processing power limits accuracy
- For better detection, consider offloading to a server with OpenCV
