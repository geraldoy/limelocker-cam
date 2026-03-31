#pragma once
#include <Arduino.h>

// Initialize heartbeat: record start time for uptime calculation
void heartbeat_init();

// Check 30s interval, build canonical JSON, publish to MQTT
// Call from Core 1 loop()
void heartbeat_loop();
