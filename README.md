# Sump Pump Monitor - ESP-NOW Broadcaster

This project redesigns the original Hydrofoil system as an ESP32-C3 sensor node
that broadcasts measurements via ESP-NOW.

## Overview

The device:
- **Measures water level** using the original GPIO 6 capacitive sensor
- Samples the TA12 signal on GPIO 3 and prints its raw AC RMS in ADC counts
- Reads DHT11 temperature and humidity on GPIO 1 for serial output and broadcasts
- **Broadcasts measurements** via ESP-NOW at the interval configured in `src/main.cpp`
- Sends measurements as human-readable comma-separated text
- Opens a temporary access point for firmware updates after boot

Current readings are experimental. RMS is calculated from the ADC waveform
after subtracting its mean; this is not necessarily the actual current RMS.
The previously observed sensor signal swings below ground and may be clipped
or outside the GPIO's recommended range. Proper input conditioning is needed
for reliable readings; software cannot reconstruct a clipped half-cycle.
Verify the input waveform and calibration before relying on the result.

## Hardware Setup

### Connections

| Component | GPIO Pin | Purpose |
|-----------|----------|---------|
| Water Level Sensor | GPIO 6 | Capacitive water level measurement |
| TA12 Current Sensor | GPIO 3 | Raw current-sensor signal (ADC input) |
| DHT11 | GPIO 1 | Temperature and humidity |
| Status LED | GPIO 8 | Visual feedback |

Connect the DHT11 to 3.3 V and ground, with its data pin on GPIO 1 and a
pull-up to 3.3 V if the module does not already have one. Do not pull the
ESP32 data pin up to 5 V.

### Water Level Sensor
- Capacitive sensor that measures charge time on GPIO 6
- Broadcasts the median raw charge time in timer ticks, without calibration
- A receiver can calibrate those readings for the tank geometry

### TA12 Current Sensor
- TA12-100 current transformer module, connected to ADC1 (GPIO 3)
- The supplied listing rates this module for 0-5 A; confirm both running and
  starting current are within its rating.
- The supplied pin diagram labels N as NC (not connected); leave it disconnected.
- Verify that the signal stays within the ESP32-C3 GPIO input limits and ADC
  measurement range. A negative or clipped waveform requires suitable signal
  conditioning; software cannot reconstruct the missing waveform.

## Configuration

Edit the top of `src/main.cpp` to customize:

```cpp
const uint8_t ESPNOW_CHANNEL = 1;  // Must match the receiver
const unsigned long BROADCAST_INTERVAL_MS = 10000;  // 10 seconds
const unsigned long ACTIVE_BROADCAST_INTERVAL_MS = 200;
const unsigned long SERIAL_INTERVAL_MS = 1000;  // 1 second
constexpr float CURRENT_THRESHOLD = 0.2f;  // Amps
const unsigned long MEASUREMENT_SAMPLE_RATE_MS = 100;  // 100ms sampling
const uint32_t CAPACITANCE_TIMEOUT_US = 50000;  // 50ms maximum charge time
const uint32_t CURRENT_WINDOW_US = 100000;  // Six 60 Hz cycles
const uint32_t CURRENT_SAMPLE_INTERVAL_US = 500;
const unsigned int CURRENT_MIN_SAMPLES = 150;
const unsigned long DHT_INTERVAL_MS = 2000;

// RMS ADC counts and corresponding measured RMS amps
constexpr float CURRENT_CAL_LOW_COUNTS = 17.8f;
constexpr float CURRENT_CAL_LOW_AMPS = 0.075f;
constexpr float CURRENT_CAL_HIGH_COUNTS = 154.0f;
constexpr float CURRENT_CAL_HIGH_AMPS = 0.843f;
```

## Broadcast Message Format

The ESP-NOW payload is text, for example:

```text
AA:BB:CC:DD:EE:FF, 0, 1, 15460, 0.7, 71.6, 55.0
```

The fields are the Wi-Fi station MAC address, hop number, message number, raw
water reading (median timer ticks, or `-1` if unavailable), estimated current in amps (`-1.0`
if unavailable), temperature in Fahrenheit
(`-999.0` if unavailable), and relative humidity percent (`-1.0` if
unavailable). Current, temperature, and humidity are rounded to one decimal
place. The DHT11 values are unavailable before the first reading and after a
failed read; otherwise broadcasts use the latest reading, updated every 2
seconds. This device always sends hop number 0; repeaters may increment it.
The message number starts at 1 after each boot and advances when
ESP-NOW accepts a broadcast for sending; an immediate send error does not
consume a number. A later send failure can still consume a number, and reception
is not guaranteed. After 4294967295 it wraps to 1. The payload contains no
terminating NUL or newline; receivers must use the received length. Receivers
expecting a calibrated percentage must be updated; see `RECEIVER_EXAMPLE.cpp`.

The sender registers the unencrypted broadcast address `FF:FF:FF:FF:FF:FF`
on channel 1 by default. Receivers must listen on the same channel; neither
device needs to join a Wi-Fi network. Change `ESPNOW_CHANNEL` in both the
sender and receiver if a different channel is needed. A send callback does not
confirm that any receiver got the broadcast.

If the water sensor does not charge within 50 ms, the device logs a timeout,
clears the old samples, and continues broadcasting with a water level of `-1`.
It resumes normal readings when the sensor recovers. Receivers should treat
`-1` as unavailable, not as an actual level. The timeout must be longer than
the expected calibrated charge time. Interrupts remain enabled while measuring
so Wi-Fi can run, which can add some timing jitter to water readings.
The sensor uses the original timer divider of 2; the timeout is measured
separately in microseconds. The sampling rate is slower than the original firmware.

**Example Serial Output:**
```
Water raw (median): 15460
Current raw RMS: 123.45 ADC counts
Temperature: 71.6 F, Humidity: 55.0 %
Next broadcast preview: AA:BB:CC:DD:EE:FF, 0, 1, 15460, 0.7, 71.6, 55.0
```

## Operation

1. **Power On**: Device initializes and starts measuring
2. **Measurement Phase**: Samples water level
3. **Broadcast Phase**: Continuously samples current in 100 ms windows. When
   current rises above `CURRENT_THRESHOLD`, broadcasts immediately after that
   window and then every `ACTIVE_BROADCAST_INTERVAL_MS`. When it falls below
   the threshold, broadcasts return to `BROADCAST_INTERVAL_MS`, measured from
   the most recent broadcast attempt.
4. **Status LED**: Blinks once on each broadcast

### Serial Debug Output
Connect via USB/UART at 115200 baud to see the raw water median, AC RMS in
ADC counts, latest DHT11 temperature in Fahrenheit and relative humidity, and
the next ESP-NOW message preview. These are printed every second, independently
of broadcasts; the preview number is not consumed until a broadcast is
accepted. The DHT11 is read every 2 seconds between current sampling windows;
the latest reading is printed each time. Before the
first reading or after a failed read, both values are reported as unavailable
instead of reusing stale data. Errors are also reported. The
current window collects samples at a nominal 500 us interval for 100 ms;
fewer than 150 samples makes the result unavailable until a valid window is
measured. An unavailable reading keeps the previous threshold state; it is not
treated as pump-off. A reading exactly equal to the threshold also preserves
the previous state. Detection can occur only after a sampling window completes;
sensor timeouts and other processing can delay sampling and broadcasts. A
DHT11 transaction briefly pauses current sampling, so a threshold crossing
during it will be detected only after the next valid current window.

## Calibration

### Water Level Calibration

1. Note the `Water raw (median)` timer-tick value in the serial output at
   minimum water level (empty tank).
2. Note the median at maximum water level (full tank).
3. Use those values as `minMeasured` and `maxMeasured` in your receiver if
   it needs to convert raw readings to a percentage.

The original firmware could store calibrated values in its filesystem. This
firmware does not load or transmit them. Existing calibration values from the
original firmware can be used by the receiver because the timer divider matches.

### Current Sensor Calibration

The current estimate uses a linear calibration between 17.8 RMS ADC counts at
0.075 A and 154 RMS ADC counts at 0.843 A. Values outside those points are
extrapolated; negative estimates are clamped to zero. The transmitted value
is rounded to one decimal place, so these points appear approximately as
`0.1` and `0.8` A. The raw RMS counts remain visible on serial.

To recalibrate, verify the input waveform is safely within the ADC range and
not clipped, then measure two known loads within the sensor rating using an
AC ammeter. Update the four current calibration constants and rebuild.
Compare readings at several loads, including zero current: extrapolation,
noise, ADC nonlinearity, and clipping can invalidate the estimate. Calibration
cannot restore the missing half of a clipped waveform.

## Project Structure

```
src/
  main.cpp          - Complete sensor measurement and broadcasting logic
platformio.ini      - PlatformIO configuration (minimal dependencies)
```

## Dependencies

- Arduino Framework (built-in)
- WiFi library (for ESP-NOW)
- Hardware timer (for water level timing)
- Adafruit DHT sensor library (installed by PlatformIO)


## Troubleshooting

### No broadcasts appearing
- Check serial output for initialization messages
- Verify receiving device is in range and also uses ESP-NOW
- Ensure sender and receiver use the same ESP-NOW channel
- Check for peer registration, channel, or send errors in the serial output
- Check for water sensor timeout and recovery messages in the serial output

### Incorrect water level readings
- Run calibration procedure
- Verify sensor wiring on GPIO 6
- Check for electrical noise interference

### Incorrect current readings
- Verify TA12 sensor connections
- Compare raw RMS counts with the pump off and running, and check the ADC
  waveform for clipping and appropriate bias
- Ensure AC current flows through sensor core

### DHT11 readings unavailable
- Verify power, ground, GPIO 1, and the 3.3 V data pull-up
- Check serial output for DHT11 read failures

### Compilation errors
- Verify platformio.ini has minimal dependencies
- Ensure no old library includes remain
- Check ESP32-C3 board selection in PlatformIO

## Building and Uploading

```bash
# Build
platformio run

# Upload
platformio run -t upload

# Monitor Serial
platformio device monitor
```

### Wireless firmware updates

First install this OTA-capable firmware over USB. After each boot, the device
opens an access point until 120 seconds after boot and blinks its LED rapidly.
Its name is `Sump_OTA_Update(AABBCCDDEEFF)`, using the device's station MAC
address without colons. The actual name and access point IP are also printed
to serial. ESP-NOW continues on the same channel while the access point is up.

Connect your computer to that access point, then start the upload early in the
window:

```bash
platformio run -e esp32-c3-devkitm-1-ota -t upload
```

The OTA environment uses the default access point IP, `192.168.4.1`. Build in
advance if needed; the upload must begin before the window closes. An update
already in progress can finish after the deadline, then the device reboots.
Measurement and broadcasting pause during the firmware transfer. The default
USB upload remains available with `platformio run -t upload`. The default
partition layout has two OTA app slots; the new firmware must fit in one slot.

**Security warning:** The access point is open and OTA uploads are
unauthenticated. Anyone within range during the window can install firmware.
Only use this configuration in a trusted environment.

## Future Enhancements

Possible additions:
- Persistent configuration storage
- Multiple device support with device IDs
- Water level trend logging
- Current spike detection/alerts
- Temperature sensor integration
- Local WiFi dashboard (keep it minimal)
