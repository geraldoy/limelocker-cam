#include "mjpeg_server.h"
#include "../config.h"
#include "../network/wifi_manager.h"
#include <WiFi.h>
#include <WebServer.h>
#include <esp_camera.h>
#include <esp_task_wdt.h>

static bool s_initialized = false;
static bool s_paused = false;
static volatile int s_client_count = 0;
static WebServer* s_server = NULL;

#define MJPEG_BOUNDARY   "limecam_frame"
#define MJPEG_PORT       80
#define STREAM_FPS       5
#define STREAM_INTERVAL  (1000 / STREAM_FPS)

// Stream handler: sends multipart MJPEG frames
static void handle_stream() {
    // Single client limit (AC: #5)
    if (s_client_count >= 1) {
        s_server->send(503, "text/plain", "Stream busy (max 1 client)");
        return;
    }

    s_client_count++;
    log_i("MJPEG stream started (client %d)", s_client_count);

    WiFiClient client = s_server->client();

    // Send multipart header
    String header = "HTTP/1.1 200 OK\r\n"
                    "Content-Type: multipart/x-mixed-replace;boundary=" MJPEG_BOUNDARY "\r\n"
                    "\r\n";
    client.print(header);

    while (client.connected()) {
        esp_task_wdt_reset();

        if (s_paused) {
            delay(100);  // Wait while paused (upload in progress)
            continue;
        }

        camera_fb_t* fb = esp_camera_fb_get();
        if (!fb) {
            delay(STREAM_INTERVAL);
            continue;
        }

        // Send MJPEG frame
        String part = "--" MJPEG_BOUNDARY "\r\n"
                      "Content-Type: image/jpeg\r\n"
                      "Content-Length: " + String(fb->len) + "\r\n"
                      "\r\n";
        client.print(part);
        client.write(fb->buf, fb->len);
        client.print("\r\n");

        esp_camera_fb_return(fb);

        delay(STREAM_INTERVAL);  // ~5fps
    }

    s_client_count--;
    log_i("MJPEG stream ended (client %d)", s_client_count);
}

static void handle_root() {
    String html = "<html><body><h1>LimeLocker-Cam</h1>"
                  "<p><a href=\"/stream\">Live Stream</a></p>"
                  "<p>Camera: " + String(FIRMWARE_VERSION) + "</p>"
                  "</body></html>";
    s_server->send(200, "text/html", html);
}

bool mjpeg_server_init() {
    if (s_initialized) return true;

    // Only start in STA mode (not AP mode)
    if (wifi_get_state() == WIFI_STATE_AP_MODE) {
        log_i("MJPEG server skipped — AP mode active");
        return false;
    }

    s_server = new WebServer(MJPEG_PORT);
    if (!s_server) {
        log_e("MJPEG server allocation failed");
        return false;
    }

    s_server->on("/", handle_root);
    s_server->on("/stream", HTTP_GET, handle_stream);
    s_server->begin();

    s_initialized = true;
    log_i("MJPEG server started on port %d", MJPEG_PORT);
    return true;
}

void mjpeg_server_loop() {
    if (!s_initialized || !s_server) return;
    if (!wifi_is_connected()) return;
    s_server->handleClient();
}

void mjpeg_server_pause() {
    s_paused = true;
    log_d("MJPEG stream paused (upload in progress)");
}

void mjpeg_server_resume() {
    s_paused = false;
    log_d("MJPEG stream resumed");
}

bool mjpeg_server_is_streaming() {
    return s_client_count > 0 && !s_paused;
}

void mjpeg_server_stop() {
    if (!s_initialized || !s_server) return;
    log_i("MJPEG server stopping — freeing port 80");
    s_server->stop();
    delete s_server;
    s_server = NULL;
    s_initialized = false;
    s_client_count = 0;
    log_i("MJPEG server stopped");
}
