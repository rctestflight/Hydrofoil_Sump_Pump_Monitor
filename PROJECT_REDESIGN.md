# Hydrofoil Sump Pump Monitor - Complete Redesign Summary

## What Changed

This project has been completely redesigned from a complex servo control system to a **simple sensor broadcaster**. The water level measurement system has been preserved and improved.

### Removed
- ❌ Servo control system (elevator)
- ❌ PID controller
- ❌ WiFi web server and configuration UI
- ❌ File handling (SPIFFS, JSON)
- ❌ OTA updates
- ❌ Master/Slave device architecture
- ❌ All external dependencies (ArduinoJson, AsyncWebServer, etc.)

### Added
- ✅ AC current sensing with TA12 sensor
- ✅ ESP-NOW broadcast (no WiFi needed)
- ✅ Simple 10-second measurement intervals
- ✅ Cleanroom code (single main.cpp file)
- ✅ Minimal dependencies (Arduino + built-in libraries only)

## Device Purpose

The ESP32-C3 is now a **wireless sensor node** that:
1. Measures water level in a sump pump tank (0-100%)
2. Measures AC current draw of the pump
3. Broadcasts both values every 10 seconds over ESP-NOW
4. No WiFi network required

## Code Structure

### Key Functions

| Function | Purpose |
|----------|---------|
| `setup()` | Initialize hardware, timers, and ESP-NOW |
| `loop()` | Main sampling and broadcast loop |
| `startMeasurement()` | Measure capacitance charge time for water level |
| `calculateWaterLevel()` | Convert raw capacitance to 0-100% |
| `measureCurrent()` | Read ADC value and convert to amps |
| `broadcastData()` | Send struct via ESP-NOW to all devices |
| `setupRMTReceiver()` | Configure RMT for capacitance timing |
| `setupEspNow()` | Initialize ESP-NOW protocol |

### Global Variables

```cpp
// Raw measurements
std::vector<int> rawValues;      // Capacitance readings (kept for averaging)
float currentMeasured = 0.0f;    // Current in amps
float waterLevel = 0.0f;         // Water level 0-100%
int median = 0;                  // Median of capacitance samples
```

### Message Format

Each broadcast contains:
- **Device Name** (32-byte string): "Sump 1" - User customizable
- **Water Level** (integer): 0-100 (percent full)
- **Current** (float): Current in amps

Serial output example:
```
Broadcast sent: Sump 1, 89, 1.4
Delivery succeeded
```

## Hardware Connections

```
ESP32-C3 DevKit-M-1
├─ GPIO 6  → Water Level Sensor (Capacitive)
├─ GPIO 1  → TA12 Current Sensor (ADC)
└─ GPIO 8  → Status LED
```

### Water Level Sensor
- Capacitive probe in sump tank
- Measures charge time on GPIO 6
- RMT peripheral measures duration
- Results converted to 0-100% scale

### Current Sensor (TA12)
- AC clamp sensor around pump wire
- Outputs analog voltage 0-3.3V
- ADC converts to digital
- Math converts to amps

## Timing

- **Measurement loop**: Every 100ms
  - Capacitance charge time measured
  - Current ADC sample taken
  
- **Broadcast loop**: Every 10 seconds
  - Calculates median water level
  - Broadcasts both values
  - LED blinks for confirmation

## Configuration Examples

### Change Device Name
```cpp
const char* DEVICE_NAME = "Basement Sump";  // Line 10
```

### Change Broadcast Interval
```cpp
const unsigned long BROADCAST_INTERVAL_MS = 20000;  // 20 seconds
```

### Adjust Water Level Calibration
Measure your sensor:
1. Empty tank: Set `minMeasured` to the raw value shown in Serial
2. Full tank: Set `maxMeasured` to the raw value shown in Serial

```cpp
int minMeasured = 2500;   // Your empty value
int maxMeasured = 18000;  // Your full value
```

### Adjust Current Sensor Calibration
1. Measure your TA12 output voltage at 0A and known current
2. Calculate sensitivity from datasheet or measurement
3. Update:

```cpp
const float CURRENT_SENSOR_MV_PER_A = 185.0f;  // Your sensor's mV/A
const float CURRENT_SENSOR_ZERO_OFFSET_MV = 2500.0f;  // Idle voltage
```

## Compilation & Upload

```bash
# Clean build
pio run --target clean
pio run

# Upload to board
pio run --target upload

# Monitor output
pio device monitor --baud 115200
```

## Expected Serial Output

```
=== Sump Pump Monitor Starting ===
Device Name: Sump 1
Setup complete!
Measurement loop starting...
Broadcast sent: Sump 1, 45, 0.3
Delivery succeeded
Broadcast sent: Sump 1, 48, 0.4
Delivery succeeded
```

## Receiving Data

To receive broadcasts, any ESP32 can use ESP-NOW:

```cpp
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
  struct BroadcastMessage msg;
  memcpy(&msg, data, sizeof(msg));
  
  Serial.print("Device: ");
  Serial.print(msg.deviceName);
  Serial.print(", Water: ");
  Serial.print(msg.waterLevel);
  Serial.print("%, Current: ");
  Serial.print(msg.current);
  Serial.println("A");
}
```

## Power Consumption

Expected current draw:
- Idle (no measurement): ~40mA
- Measuring: ~60-80mA
- Sleeping modes: Not implemented (runs continuously)

For 24/7 operation, use adequate power supply (5V, 1A minimum recommended).

## Troubleshooting Guide

### Q: Broadcasts not appearing in serial?
**A:** 
- Check "Setup complete!" appears
- Verify LED blinks every 10 seconds
- Look for "Delivery succeeded" messages

### Q: LED not blinking?
**A:**
- Verify LED on GPIO 8
- Check LED polarity
- Look for initialization error in serial

### Q: Water level always 0% or 100%?
**A:**
- Sensor not connected to GPIO 6
- Need to calibrate min/max values
- Hardware timer not running (RMT error is OK, falls back)

### Q: Current reading is wrong?
**A:**
- Verify TA12 to GPIO 1 connection
- Check 0A offset voltage with multimeter
- Ensure AC current flows through sensor
- May need ADC calibration

## File Manifest

```
Hydrofoil_Sump_Pump_Monitor/
├── src/
│   └── main.cpp                 ← ONLY source file (300 lines)
├── platformio.ini               ← Minimal configuration
├── README.md                    ← User guide
├── LICENSE                      ← Original project license
└── data/                        ← Unused (kept for compatibility)
```

## Comparison: Before vs After

| Aspect | Before | After |
|--------|--------|-------|
| Purpose | Servo control + telemetry | Sensor broadcasting |
| Code lines | 1100+ | 300 |
| Dependencies | 6 external libs | 0 external libs |
| Complexity | High | Low |
| Power usage | Variable (servo) | Constant |
| Configuration | JSON files | Code #defines |
| Networking | WiFi AP/STA | ESP-NOW only |
| Devices | Master + 2 Slaves | Single broadcaster |

## Next Steps

1. **Build & Test**: Upload firmware and verify broadcasts
2. **Calibrate**: Adjust min/max water level values
3. **Integrate**: Set up receiver to process broadcasts
4. **Deploy**: Mount in sump tank area and power up

---

**Last Updated**: 2024-11-19  
**Version**: 2.0 (Complete Redesign)  
**Status**: Ready for testing
