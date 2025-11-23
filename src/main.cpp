#include <Arduino.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include "esp_camera.h"
#include "img_converters.h"

// WiFi credentials - UPDATE THESE
const char* ssid = "YOUR_SSID";
const char* password = "YOUR_PASSWORD";

// Camera pins for AI-Thinker ESP32-CAM
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

// Rectangle detection result
struct Rectangle {
    int x, y, w, h;
    bool found;
};

// Simple Sobel edge detection on grayscale image
void sobelEdgeDetection(uint8_t* gray, uint8_t* edges, int width, int height) {
    for (int y = 1; y < height - 1; y++) {
        for (int x = 1; x < width - 1; x++) {
            // Sobel kernels
            int gx = -gray[(y-1)*width + (x-1)] + gray[(y-1)*width + (x+1)]
                    -2*gray[y*width + (x-1)] + 2*gray[y*width + (x+1)]
                    -gray[(y+1)*width + (x-1)] + gray[(y+1)*width + (x+1)];

            int gy = -gray[(y-1)*width + (x-1)] - 2*gray[(y-1)*width + x] - gray[(y-1)*width + (x+1)]
                    +gray[(y+1)*width + (x-1)] + 2*gray[(y+1)*width + x] + gray[(y+1)*width + (x+1)];

            int magnitude = abs(gx) + abs(gy);
            edges[y*width + x] = (magnitude > 100) ? 255 : 0;
        }
    }
}

// Find bounding box of largest connected region (simple flood fill approach)
Rectangle findLargestRectangle(uint8_t* edges, int width, int height) {
    Rectangle best = {0, 0, 0, 0, false};
    int bestArea = 0;

    // Simple approach: scan for rectangular regions
    // Look for horizontal and vertical lines that form rectangles

    int minX = width, minY = height, maxX = 0, maxY = 0;
    int edgeCount = 0;

    // Find bounding box of all edge pixels
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (edges[y*width + x] == 255) {
                edgeCount++;
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }

    // Check if we have a significant rectangular shape
    if (edgeCount > 100 && maxX > minX && maxY > minY) {
        int w = maxX - minX;
        int h = maxY - minY;
        int area = w * h;

        // Filter for TV-like aspect ratios (between 4:3 and 21:9)
        float aspect = (float)w / (float)h;
        if (aspect > 1.0 && aspect < 3.0 && area > 1000) {
            best.x = minX;
            best.y = minY;
            best.w = w;
            best.h = h;
            best.found = true;
        }
    }

    return best;
}

// Process frame and detect rectangle
Rectangle detectRectangle(camera_fb_t* fb) {
    Rectangle result = {0, 0, 0, 0, false};

    if (fb->format != PIXFORMAT_GRAYSCALE) {
        return result;
    }

    int width = fb->width;
    int height = fb->height;

    // Allocate edge buffer
    uint8_t* edges = (uint8_t*)ps_malloc(width * height);
    if (!edges) {
        return result;
    }

    memset(edges, 0, width * height);

    // Apply edge detection
    sobelEdgeDetection(fb->buf, edges, width, height);

    // Find rectangle
    result = findLargestRectangle(edges, width, height);

    free(edges);
    return result;
}

void initCamera() {
    camera_config_t config;
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer = LEDC_TIMER_0;
    config.pin_d0 = Y2_GPIO_NUM;
    config.pin_d1 = Y3_GPIO_NUM;
    config.pin_d2 = Y4_GPIO_NUM;
    config.pin_d3 = Y5_GPIO_NUM;
    config.pin_d4 = Y6_GPIO_NUM;
    config.pin_d5 = Y7_GPIO_NUM;
    config.pin_d6 = Y8_GPIO_NUM;
    config.pin_d7 = Y9_GPIO_NUM;
    config.pin_xclk = XCLK_GPIO_NUM;
    config.pin_pclk = PCLK_GPIO_NUM;
    config.pin_vsync = VSYNC_GPIO_NUM;
    config.pin_href = HREF_GPIO_NUM;
    config.pin_sscb_sda = SIOD_GPIO_NUM;
    config.pin_sscb_scl = SIOC_GPIO_NUM;
    config.pin_pwdn = PWDN_GPIO_NUM;
    config.pin_reset = RESET_GPIO_NUM;
    config.xclk_freq_hz = 20000000;
    config.pixel_format = PIXFORMAT_JPEG;
    config.grab_mode = CAMERA_GRAB_LATEST;

    // Lower resolution for faster processing
    config.frame_size = FRAMESIZE_QVGA;  // 320x240
    config.jpeg_quality = 12;
    config.fb_count = 2;

    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        Serial.printf("Camera init failed: 0x%x\n", err);
        return;
    }

    Serial.println("Camera initialized");
}

void onWebSocketEvent(AsyncWebSocket* server, AsyncWebSocketClient* client,
                      AwsEventType type, void* arg, uint8_t* data, size_t len) {
    if (type == WS_EVT_CONNECT) {
        Serial.printf("WebSocket client connected: %u\n", client->id());
    } else if (type == WS_EVT_DISCONNECT) {
        Serial.printf("WebSocket client disconnected: %u\n", client->id());
    }
}

// HTML page with WebSocket client
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
    <title>ESP32-CAM Rectangle Detection</title>
    <style>
        body { font-family: Arial; text-align: center; margin: 20px; background: #1a1a1a; color: #fff; }
        #container { position: relative; display: inline-block; }
        #stream { max-width: 100%; border: 2px solid #333; }
        #overlay { position: absolute; top: 0; left: 0; pointer-events: none; }
        #info { margin: 20px; padding: 10px; background: #333; border-radius: 5px; }
        .detected { color: #4CAF50; }
        .not-detected { color: #f44336; }
    </style>
</head>
<body>
    <h1>ESP32-CAM Rectangle Detection</h1>
    <div id="container">
        <img id="stream" src="">
        <canvas id="overlay"></canvas>
    </div>
    <div id="info">
        <p>Status: <span id="status">Connecting...</span></p>
        <p>Rectangle: <span id="rect-info">None</span></p>
    </div>

    <script>
        const img = document.getElementById('stream');
        const canvas = document.getElementById('overlay');
        const ctx = canvas.getContext('2d');
        const status = document.getElementById('status');
        const rectInfo = document.getElementById('rect-info');

        let ws;

        function connect() {
            ws = new WebSocket(`ws://${window.location.hostname}/ws`);

            ws.onopen = () => {
                status.textContent = 'Connected';
                status.className = 'detected';
            };

            ws.onclose = () => {
                status.textContent = 'Disconnected - Reconnecting...';
                status.className = 'not-detected';
                setTimeout(connect, 1000);
            };

            ws.onmessage = (event) => {
                const data = JSON.parse(event.data);

                // Update image
                img.src = 'data:image/jpeg;base64,' + data.image;

                // Update canvas size
                img.onload = () => {
                    canvas.width = img.width;
                    canvas.height = img.height;
                    ctx.clearRect(0, 0, canvas.width, canvas.height);

                    // Draw rectangle if found
                    if (data.rect.found) {
                        const scaleX = img.width / data.width;
                        const scaleY = img.height / data.height;

                        ctx.strokeStyle = '#00FF00';
                        ctx.lineWidth = 3;
                        ctx.strokeRect(
                            data.rect.x * scaleX,
                            data.rect.y * scaleY,
                            data.rect.w * scaleX,
                            data.rect.h * scaleY
                        );

                        rectInfo.textContent = `Found at (${data.rect.x}, ${data.rect.y}) - ${data.rect.w}x${data.rect.h}`;
                        rectInfo.className = 'detected';
                    } else {
                        rectInfo.textContent = 'None detected';
                        rectInfo.className = 'not-detected';
                    }
                };
            };
        }

        connect();
    </script>
</body>
</html>
)rawliteral";

void setup() {
    Serial.begin(115200);
    Serial.println();

    // Initialize camera
    initCamera();

    // Connect to WiFi
    WiFi.begin(ssid, password);
    Serial.print("Connecting to WiFi");
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println();
    Serial.print("Connected! IP: ");
    Serial.println(WiFi.localIP());

    // Setup WebSocket
    ws.onEvent(onWebSocketEvent);
    server.addHandler(&ws);

    // Serve HTML page
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
        request->send_P(200, "text/html", index_html);
    });

    server.begin();
    Serial.println("Server started");
}

void loop() {
    // Capture frame for detection (grayscale)
    sensor_t* sensor = esp_camera_sensor_get();
    sensor->set_pixformat(sensor, PIXFORMAT_GRAYSCALE);

    camera_fb_t* fb_gray = esp_camera_fb_get();
    if (!fb_gray) {
        Serial.println("Failed to get grayscale frame");
        delay(100);
        return;
    }

    // Detect rectangle
    Rectangle rect = detectRectangle(fb_gray);
    int width = fb_gray->width;
    int height = fb_gray->height;

    esp_camera_fb_return(fb_gray);

    // Capture JPEG frame to send
    sensor->set_pixformat(sensor, PIXFORMAT_JPEG);
    camera_fb_t* fb_jpeg = esp_camera_fb_get();
    if (!fb_jpeg) {
        Serial.println("Failed to get JPEG frame");
        delay(100);
        return;
    }

    // Send to WebSocket clients
    if (ws.count() > 0) {
        // Base64 encode the image
        size_t base64_len = 4 * ((fb_jpeg->len + 2) / 3);
        char* base64_buf = (char*)ps_malloc(base64_len + 1);

        if (base64_buf) {
            size_t out_len;
            mbedtls_base64_encode((unsigned char*)base64_buf, base64_len + 1,
                                  &out_len, fb_jpeg->buf, fb_jpeg->len);

            // Create JSON response
            String json = "{\"image\":\"";
            json += base64_buf;
            json += "\",\"width\":";
            json += width;
            json += ",\"height\":";
            json += height;
            json += ",\"rect\":{\"found\":";
            json += rect.found ? "true" : "false";
            json += ",\"x\":";
            json += rect.x;
            json += ",\"y\":";
            json += rect.y;
            json += ",\"w\":";
            json += rect.w;
            json += ",\"h\":";
            json += rect.h;
            json += "}}";

            ws.textAll(json);
            free(base64_buf);
        }
    }

    esp_camera_fb_return(fb_jpeg);

    // Clean up disconnected clients
    ws.cleanupClients();

    delay(100);  // ~10 FPS
}
