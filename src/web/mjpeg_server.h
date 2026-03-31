#pragma once
#include <Arduino.h>

// Initialize MJPEG server on port 80 with /stream endpoint
bool mjpeg_server_init();

// Handle client connections (call from Core 1 loop)
void mjpeg_server_loop();

// Pause/resume streaming (called by upload manager before TLS)
void mjpeg_server_pause();
void mjpeg_server_resume();

// Check if actively streaming (upload manager checks before TLS handshake)
bool mjpeg_server_is_streaming();

// Stop server and free port 80 (called before AP config server starts)
void mjpeg_server_stop();
