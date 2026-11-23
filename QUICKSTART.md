# Quick Start Guide - Sump Pump Monitor ESP-NOW Broadcaster

## 🚀 5-Minute Setup

### Step 1: Hardware Assembly
1. Connect **water level sensor** to **GPIO 6**
2. Connect **TA12 current sensor** signal wire to **GPIO 1** (ADC)
3. Connect **status LED** to **GPIO 8** (optional but helpful)
4. Power the ESP32-C3 with 5V via USB

### Step 2: Build Firmware
```bash
cd Hydrofoil_Sump_Pump_Monitor
platformio run
```

**Expected output:**
```
========================= [SUCCESS] Took 53.89 seconds =========================
```

### Step 3: Upload to Board
```bash
platformio run -t upload
```

### Step 4: Verify Operation
```bash
platformio device monitor --baud 115200
```

**Look for:**
```
=== Sump Pump Monitor Starting ===
Device Name: Sump 1
Setup complete!
Broadcast sent: Sump 1, 45, 0.3
Delivery succeeded
```

**LED behavior:** Blinks once every 10 seconds (broadcast event)

## ⚙️ Configuration Adjustments

### Change Device Name
Edit [src/main.cpp:10](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\src\main.cpp:10):
```cpp
const char* DEVICE_NAME = "Sump 1";  // Change to your name
```

### Calibrate Water Level
1. Empty your tank completely
2. Note the value shown for "Broadcast sent" (the middle number)
3. Fill tank completely
4. Note the new value
5. Update [src/main.cpp](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\src\main.cpp):

```cpp
int minMeasured = YOUR_EMPTY_VALUE;    // e.g., 2500
int maxMeasured = YOUR_FULL_VALUE;     // e.g., 18000
```

6. Recompile and upload

### Calibrate Current Sensor
1. Turn off pump and verify no current flows
2. With multimeter, measure voltage on GPIO 1 → Ground
3. Note this "zero offset" voltage (should be ~2.5V)
4. Turn on pump and measure voltage at known current
5. Update [src/main.cpp](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\src\main.cpp):

```cpp
const float CURRENT_SENSOR_MV_PER_A = 185.0f;        // Check your TA12 datasheet
const float CURRENT_SENSOR_ZERO_OFFSET_MV = 2500.0f; // Your measured value
```

## 📡 Receiving Data

### Option 1: Simple Serial Monitor
Just watch the sender's serial output - broadcasts appear every 10 seconds.

### Option 2: Another ESP32 Receiver
Use `RECEIVER_EXAMPLE.cpp` on a second ESP32:

1. Copy [RECEIVER_EXAMPLE.cpp](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\RECEIVER_EXAMPLE.cpp) to your PlatformIO project
2. Build and upload
3. Open serial monitor at 115200 baud
4. Displays received data like:
```
┌─────────────────────────────┐
│ Device: Sump 1              │
├─────────────────────────────┤
│ Water Level: 45% [████░░░░] │
│ Current Draw: 0.30 A        │
└─────────────────────────────┘
```

## 🔍 Troubleshooting

| Problem | Solution |
|---------|----------|
| **Won't compile** | Run `pio run --target clean` then `pio run` |
| **No "Setup complete"** | Check USB cable and board selection in platformio.ini |
| **LED not blinking** | Verify LED on GPIO 8, check polarity |
| **Water level wrong** | Run calibration procedure above |
| **Current reading 0** | Verify TA12 connections, check zero voltage |
| **Can't see broadcasts on receiver** | Ensure receiver is in same room, check MAC address in serial output |

## 📋 Message Format

Each broadcast (every 10 seconds):
```
Device Name: "Sump 1"
Water Level: 0-100 (percent)
Current: -50 to +50 (amps, negative = reverse current)
```

Serial output example:
```
Broadcast sent: Sump 1, 89, 1.4
```
Means: Sump 1 device, 89% water, 1.4 amps current

## 🔧 Common Customizations

### Change broadcast interval to 20 seconds:
```cpp
const unsigned long BROADCAST_INTERVAL_MS = 20000;  // Line 18
```

### More frequent measurements (every 50ms):
```cpp
const unsigned long MEASUREMENT_SAMPLE_RATE_MS = 50;  // Line 19
```

### Faster sampling of current (improves accuracy):
```cpp
const int CURRENT_MEASUREMENT_SAMPLES = 50;  // Line 32 (default 20)
```

## 📊 Expected Performance

| Metric | Value |
|--------|-------|
| Measurement frequency | Every 100ms |
| Broadcast frequency | Every 10 seconds |
| Water level accuracy | ±5% (after calibration) |
| Current accuracy | ±0.2A (depends on TA12) |
| Power usage | ~60mA continuous |
| Range (line-of-sight) | ~100-250m |

## 🎯 Next Steps

1. ✅ Verify broadcasts in serial monitor
2. ✅ Calibrate water level sensor
3. ✅ Calibrate current sensor
4. ✅ Set up receiver device (optional)
5. ✅ Deploy to sump pump location
6. ✅ Monitor tank levels remotely!

## 🛠️ Advanced: Set Up Multiple Devices

Want multiple sensors? Create copies for different pumps:

**Sender 1:**
```cpp
const char* DEVICE_NAME = "Sump 1 - Main";
```

**Sender 2:**
```cpp
const char* DEVICE_NAME = "Sump 2 - Backup";
```

**Receiver:** Will show both!
```
Broadcast sent: Sump 1 - Main, 75, 2.1
Broadcast sent: Sump 2 - Backup, 45, 0.0
```

## 📞 Support

- **Build fails?** Check [platformio.ini](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\platformio.ini) has correct board
- **No data?** Check [README.md](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\README.md) troubleshooting section
- **Code help?** See [PROJECT_REDESIGN.md](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\PROJECT_REDESIGN.md) for detailed explanation

---

**Estimated setup time: 15 minutes**  
**Difficulty: Beginner friendly ✓**
