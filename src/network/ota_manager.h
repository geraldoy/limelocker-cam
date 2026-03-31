#pragma once
#include <Arduino.h>

// Initialize OTA manager: check SD card for firmware.bin, validate boot partition
// Call early in setup() before WiFi connect (SD OTA runs without network)
void ota_manager_init();

// Check for pending MQTT OTA and execute when pipeline is idle
// Call from Core 1 loop()
void ota_manager_loop();
