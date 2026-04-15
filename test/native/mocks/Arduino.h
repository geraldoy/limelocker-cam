// Minimal Arduino.h mock for PlatformIO native (host) unit tests
// Provides just enough to compile firmware logic without hardware SDK
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

// Log macros → stdout (captured during test output)
#define log_i(fmt, ...) printf("[I] " fmt "\n", ##__VA_ARGS__)
#define log_w(fmt, ...) printf("[W] " fmt "\n", ##__VA_ARGS__)
#define log_e(fmt, ...) printf("[E] " fmt "\n", ##__VA_ARGS__)
#define log_d(fmt, ...) printf("[D] " fmt "\n", ##__VA_ARGS__)

// Arduino time
#define millis() ((unsigned long)(clock() * 1000 / CLOCKS_PER_SEC))
#define delay(ms) /* no-op in native tests */

// Arduino String — minimal stub
#include <string>
typedef std::string String;

// Arduino types
typedef unsigned char byte;
typedef bool boolean;

// HIGH/LOW
#define HIGH 1
#define LOW  0

// NULL already defined in stdlib
