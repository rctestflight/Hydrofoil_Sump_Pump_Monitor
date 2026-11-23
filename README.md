# Sump Pump Monitor - ESP-NOW Broadcaster

This project redesigns the original Hydrofoil system as an ESP32-C3 sensor node
that broadcasts measurements via ESP-NOW.

## Overview

The device:
- **Measures water level** using the original GPIO 6 capacitive sensor
- Samples the TA12 signal on GPIO 3 and prints its raw AC RMS in ADC counts
- **Broadcasts measurements** via ESP-NOW at the interval configured in `src/main.cpp`
- Sends measurements as human-readable comma-separated text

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
| Status LED | GPIO 8 | Visual feedback |

### Water Level Sensor
- Capacitive sensor that measures charge time on GPIO 6
- Requires calibration for your specific tank geometry
- Outputs 0-100% water level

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
const char* DEVICE_NAME = "Sump 1";  // User-definable device name
const uint8_t ESPNOW_CHANNEL = 1;  // Must match the receiver
const unsigned long BROADCAST_INTERVAL_MS = 1000;  // 1 second
const unsigned long ACTIVE_BROADCAST_INTERVAL_MS = 500;
constexpr float CURRENT_THRESHOLD = 0.2f;  // Amps
const unsigned long MEASUREMENT_SAMPLE_RATE_MS = 100;  // 100ms sampling
const uint32_t CAPACITANCE_TIMEOUT_US = 50000;  // 50ms maximum charge time
const uint32_t CURRENT_WINDOW_US = 100000;  // Six 60 Hz cycles
const uint32_t CURRENT_SAMPLE_INTERVAL_US = 500;
const unsigned int CURRENT_MIN_SAMPLES = 150;

// Calibration for water level (adjust to your tank)
int minMeasured = 750;     // Raw capacitance at 0% water
int maxMeasured = 22550;   // Raw capacitance at 100% water

// RMS ADC counts and corresponding measured RMS amps
constexpr float CURRENT_CAL_LOW_COUNTS = 17.8f;
constexpr float CURRENT_CAL_LOW_AMPS = 0.075f;
constexpr float CURRENT_CAL_HIGH_COUNTS = 154.0f;
constexpr float CURRENT_CAL_HIGH_AMPS = 0.843f;
```

## Broadcast Message Format

The ESP-NOW payload is text, for example:

```text
Sump 1, 89, -1.0
```

The fields are device name, water level (0-100 percent or `-1` if unavailable),
and estimated current in amps rounded to one decimal place (`-1.0` if
unavailable). Device names must be 1-31 bytes and cannot contain commas or
line breaks. The payload contains no terminating NUL or newline; receivers
must use the received length. Existing binary-struct receivers must be updated;
see `RECEIVER_EXAMPLE.cpp`.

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
Sump 1, 89, 0.7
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
ADC counts, and the queued ESP-NOW message. Errors are also reported. The
current window collects samples at a nominal 500 us interval for 100 ms;
fewer than 150 samples makes the result unavailable until a valid window is
measured. An unavailable reading keeps the previous threshold state; it is not
treated as pump-off. A reading exactly equal to the threshold also preserves
the previous state. Detection can occur only after a sampling window completes;
sensor timeouts and other processing can delay sampling and broadcasts.

## Calibration

### Water Level Calibration

1. Note the `Water raw (median)` timer-tick value in the serial output at
   minimum water level (empty tank).
2. Note the median at maximum water level (full tank).
3. Set `minMeasured` and `maxMeasured` to those values, then rebuild and upload.

The original firmware could store calibrated values in its filesystem. This
firmware does not load them. Existing values from the original firmware can be
entered directly because the timer divider matches.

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

No external libraries required!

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

## Future Enhancements

Possible additions:
- Persistent configuration storage
- Multiple device support with device IDs
- Water level trend logging
- Current spike detection/alerts
- Temperature sensor integration
- Local WiFi dashboard (keep it minimal)
