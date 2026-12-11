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
Next broadcast preview: AA:BB:CC:DD:EE:FF, 0, 1, 15460, 0.3, 71.6, 55.0
```

**LED behavior:** Blinks rapidly while the OTA access point is active, then
blinks on each broadcast.

## ⚙️ Configuration Adjustments

### Device Identity
Each device identifies itself using its Wi-Fi station MAC address.

### Calibrate Water Level
1. Empty your tank completely
2. Note the `Water raw (median)` value in the serial output
3. Fill tank completely
4. Note the new value
5. Use the empty and full values in your receiver if it needs a percentage.
   The sender always broadcasts the raw median.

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
Watch the sender's serial output for the next broadcast preview.

### Option 2: Another ESP32 Receiver
Use `RECEIVER_EXAMPLE.cpp` on a second ESP32:

1. Copy [RECEIVER_EXAMPLE.cpp](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\RECEIVER_EXAMPLE.cpp) to your PlatformIO project
2. Build and upload
3. Open serial monitor at 115200 baud
4. Displays received data like:
```
┌─────────────────────────────┐
│ MAC: AA:BB:CC:DD:EE:FF      │
│ Hops: 0                     │
│ Message: 1                  │
├─────────────────────────────┤
│ Water raw: 15460 timer ticks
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

Each broadcast:
```
MAC address, hop number, message number, raw water timer ticks, current, temperature, humidity
```

Serial output example:
```
Next broadcast preview: AA:BB:CC:DD:EE:FF, 0, 1, 15460, 0.7, 71.6, 55.0
```
See `README.md` for message numbering, units, and unavailable values.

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
| Water level | Raw median timer ticks |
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

Multiple sensors identify themselves by their distinct station MAC addresses.
The example receiver displays the most recently received message.

## 📞 Support

- **Build fails?** Check [platformio.ini](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\platformio.ini) has correct board
- **No data?** Check [README.md](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\README.md) troubleshooting section
- **Code help?** See [PROJECT_REDESIGN.md](C:\Users\dirtj\OneDrive\Documents\GitHub\Hydrofoil_Sump_Pump_Monitor\PROJECT_REDESIGN.md) for detailed explanation

---

**Estimated setup time: 15 minutes**  
**Difficulty: Beginner friendly ✓**
