#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <vector>
#include <algorithm>
#include <math.h>

// ===== CONFIGURATION =====
const char* DEVICE_NAME = "Sump 1";  // Set to "Sump 1" for the first device, "Sump 2" for the second, etc.
const uint8_t ESPNOW_CHANNEL = 1;    // Receiver must use the same channel

// ===== PIN DEFINITIONS =====
const int CAPACITANCE_PIN = GPIO_NUM_6;  // Water level measurement
const int CURRENT_SENSOR_PIN = GPIO_NUM_3;  // TA12 current sensor (ADC pin)
const int LED_PIN = GPIO_NUM_8;  // Status LED

// ===== MEASUREMENT TIMING =====
const unsigned long BROADCAST_INTERVAL_MS = 10000;
const unsigned long ACTIVE_BROADCAST_INTERVAL_MS = 500; // broadcast at this rate when the pump turns on
constexpr float CURRENT_THRESHOLD = 0.2f;  // Above this number of Amps the pump is considered on
const unsigned long MEASUREMENT_SAMPLE_RATE_MS = 100;  // Sample every 100ms for averaging
const uint32_t CAPACITANCE_TIMEOUT_US = 50000;
const uint32_t CURRENT_WINDOW_US = 100000;  // Six 60 Hz cycles
const uint32_t CURRENT_SAMPLE_INTERVAL_US = 500;
const unsigned int CURRENT_MIN_SAMPLES = 150;

// ===== WATER LEVEL CALIBRATION CONSTANTS =====
// Water level measurement calibration
int minMeasured = 750;
int maxMeasured = 22550;

// Two-point calibration: RMS ADC counts and corresponding reference amps.
constexpr float CURRENT_CAL_LOW_COUNTS = 17.8f;
constexpr float CURRENT_CAL_LOW_AMPS = 0.075f;
constexpr float CURRENT_CAL_HIGH_COUNTS = 154.0f;
constexpr float CURRENT_CAL_HIGH_AMPS = 0.843f;
static_assert(CURRENT_CAL_HIGH_COUNTS > CURRENT_CAL_LOW_COUNTS &&
              CURRENT_CAL_HIGH_AMPS > CURRENT_CAL_LOW_AMPS &&
              CURRENT_CAL_LOW_AMPS >= 0.0f,
              "Current calibration points must be positive and increasing");

// ===== GLOBAL VARIABLES =====
// Water level measurement
std::vector<int> rawValues;
int median = 0;
float waterLevel = -1;
bool waterSensorTimedOut = false;

float currentRmsCounts = -1.0f;
float currentMeasured = -1.0f;
bool highCurrent = false;
bool broadcastOnThresholdCrossing = false;

struct CurrentWindow {
  uint32_t startUs = 0;
  uint32_t nextSampleUs = 0;
  unsigned int sampleCount = 0;
  double sum = 0.0;
  double sumSquares = 0.0;
};
CurrentWindow currentWindow;

// Timing
unsigned long lastBroadcastTime = 0;
unsigned long lastMeasurementTime = 0;
bool espNowReady = false;
bool setupReady = false;
bool broadcastLedOn = false;
unsigned long broadcastLedStarted = 0;

constexpr bool nextHighCurrent(bool previous, float amps) {
  return amps < 0.0f ? previous
       : amps > CURRENT_THRESHOLD ? true
       : amps < CURRENT_THRESHOLD ? false : previous;
}

constexpr bool broadcastDue(uint32_t now, uint32_t last, bool active,
                            bool crossing) {
  return crossing ||
         static_cast<uint32_t>(now - last) >=
             (active ? ACTIVE_BROADCAST_INTERVAL_MS : BROADCAST_INTERVAL_MS);
}

static_assert(!nextHighCurrent(false, -1.0f) &&
              nextHighCurrent(true, -1.0f) &&
              nextHighCurrent(false, 0.21f) &&
              !nextHighCurrent(true, 0.19f) &&
              nextHighCurrent(true, CURRENT_THRESHOLD) &&
              !nextHighCurrent(false, CURRENT_THRESHOLD),
              "Current threshold state must preserve unavailable and equal readings");
static_assert(broadcastDue(1, 0, true, true) &&
              !broadcastDue(499, 0, true, false) &&
              broadcastDue(500, 0, true, false) &&
              !broadcastDue(9999, 0, false, false) &&
              broadcastDue(10000, 0, false, false) &&
              broadcastDue(0x00000100U, 0xffffff00U, true, false),
              "Broadcast scheduling must respect intervals and timer rollover");

// Hardware timer for capacitance measurement
hw_timer_t *timer = NULL;

// ===== FUNCTION DECLARATIONS =====
void setupCapacitanceMeasurement();
void setupCurrentMeasurement();
bool setupEspNow();
void startMeasurement();
void calculateWaterLevel();
void updateCurrentMeasurement();
void broadcastData();
void blinkLed(int times);
void onDataSent(const uint8_t *mac_addr, esp_now_send_status_t status);
int getMedian(const std::vector<int> &values);

// ===== SETUP =====
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  if (strlen(DEVICE_NAME) == 0 || strlen(DEVICE_NAME) > 31 ||
      strpbrk(DEVICE_NAME, ",\r\n") != NULL) {
    Serial.println("Invalid device name: use 1-31 bytes without commas or line breaks");
    return;
  }
  
  // Set up LED
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  
  // Set up analog input for current sensor
  pinMode(CURRENT_SENSOR_PIN, INPUT);
  analogReadResolution(12);  // 12-bit ADC
  analogSetPinAttenuation(CURRENT_SENSOR_PIN, ADC_11db);
  
  // Initialize WiFi in station mode (required for ESP-NOW)
  if (!WiFi.mode(WIFI_STA)) {
    Serial.println("Failed to start WiFi station mode");
    return;
  }
  WiFi.disconnect();
  
  // Set up hardware timer for capacitance measurement
  timer = timerBegin(0, 2, true);  // Match the original calibration's timer scale
  if (timer == NULL) {
    Serial.println("Failed to initialize capacitance timer");
    return;
  }
  timerStart(timer);
  setupReady = true;
  
  // Initialize ESP-NOW
  espNowReady = setupEspNow();
  if (!espNowReady) {
    Serial.println("ESP-NOW unavailable; broadcasts disabled until restart");
    return;
  }

  blinkLed(2);
  currentWindow.startUs = micros();
}

// ===== MAIN LOOP =====
void loop() {
  if (!setupReady) {
    delay(1000);
    return;
  }
  unsigned long currentTime = millis();
  
  updateCurrentMeasurement();
  currentTime = millis();

  if (broadcastLedOn && currentTime - broadcastLedStarted >= 100) {
    digitalWrite(LED_PIN, HIGH);
    broadcastLedOn = false;
  }

  if (espNowReady &&
      broadcastDue(currentTime, lastBroadcastTime, highCurrent,
                   broadcastOnThresholdCrossing)) {
    calculateWaterLevel();
    broadcastData();
    lastBroadcastTime = millis();
    broadcastOnThresholdCrossing = false;
    digitalWrite(LED_PIN, LOW);
    broadcastLedStarted = lastBroadcastTime;
    broadcastLedOn = true;
  }

  currentTime = millis();
  if (currentTime - lastMeasurementTime >= MEASUREMENT_SAMPLE_RATE_MS) {
    lastMeasurementTime = currentTime;
    startMeasurement();  // Capacitance measurement
  }

  delayMicroseconds(100);
}

// ===== WATER LEVEL MEASUREMENT =====
void startMeasurement() {
  // Charge/discharge cycle for capacitance measurement
  pinMode(CAPACITANCE_PIN, OUTPUT);
  digitalWrite(CAPACITANCE_PIN, LOW);
  delayMicroseconds(50);
  
  pinMode(CAPACITANCE_PIN, INPUT);
  const uint32_t startUs = micros();
  timerRestart(timer);

  // Keep interrupts enabled so Wi-Fi can run during a slow or failed reading.
  bool timedOut = false;
  while (digitalRead(CAPACITANCE_PIN) == LOW) {
    if (static_cast<uint32_t>(micros() - startUs) >= CAPACITANCE_TIMEOUT_US) {
      timedOut = true;
      break;
    }
  }
  uint64_t elapsed = timerRead(timer);
  if (timedOut) {
    if (!waterSensorTimedOut) {
      Serial.println("Water sensor charge timed out; reporting unavailable");
    }
    waterSensorTimedOut = true;
    rawValues.clear();
    waterLevel = -1;
    return;
  }

  waterSensorTimedOut = false;
  int rawValue = static_cast<int>(elapsed);
  
  // Store up to 20 raw values for the median filter.
  rawValues.push_back(rawValue);
  if (rawValues.size() > 20) {
    rawValues.erase(rawValues.begin());
  }
}

void calculateWaterLevel() {
  if (rawValues.size() == 0) {
    return;
  }
  
  // Get median of measurements
  median = getMedian(rawValues);
  
  // Convert raw capacitance to water level (0-100%)
  float progress = static_cast<float>(median - minMeasured) /
                   (maxMeasured - minMeasured);
  
  // Clamp between 0 and 100
  progress = constrain(progress, 0.0f, 1.0f);
  
  // Scale to 0-100 for display
  waterLevel = progress * 100.0f;
}

int getMedian(const std::vector<int> &values) {
  std::vector<int> temp = values;
  std::sort(temp.begin(), temp.end());
  return temp[temp.size() / 2];
}

// ===== CURRENT MEASUREMENT =====
void updateCurrentMeasurement() {
  const uint32_t now = micros();
  const uint32_t elapsed = now - currentWindow.startUs;
  if (elapsed < CURRENT_WINDOW_US) {
    if (elapsed < currentWindow.nextSampleUs) {
      return;
    }
    const int sample = analogRead(CURRENT_SENSOR_PIN);
    currentWindow.sum += sample;
    currentWindow.sumSquares += static_cast<double>(sample) * sample;
    ++currentWindow.sampleCount;
    currentWindow.nextSampleUs += CURRENT_SAMPLE_INTERVAL_US;
    if (currentWindow.nextSampleUs <= elapsed) {
      currentWindow.nextSampleUs = elapsed + CURRENT_SAMPLE_INTERVAL_US;
    }
    return;
  }

  if (currentWindow.sampleCount < CURRENT_MIN_SAMPLES) {
    Serial.printf("Current RMS unavailable: only %u samples\n",
                  currentWindow.sampleCount);
    currentRmsCounts = -1.0f;
    currentMeasured = -1.0f;
  } else {
    const double mean = currentWindow.sum / currentWindow.sampleCount;
    const double variance = currentWindow.sumSquares / currentWindow.sampleCount -
                            mean * mean;
    currentRmsCounts = sqrt(variance > 0.0 ? variance : 0.0);
    const float amps = CURRENT_CAL_LOW_AMPS +
        (currentRmsCounts - CURRENT_CAL_LOW_COUNTS) *
        (CURRENT_CAL_HIGH_AMPS - CURRENT_CAL_LOW_AMPS) /
        (CURRENT_CAL_HIGH_COUNTS - CURRENT_CAL_LOW_COUNTS);
    if (isfinite(amps)) {
      currentMeasured = max(0.0f, amps);
    } else {
      currentMeasured = -1.0f;
      Serial.println("Current RMS unavailable: invalid calibrated value");
    }
  }

  const bool wasHigh = highCurrent;
  highCurrent = nextHighCurrent(highCurrent, currentMeasured);
  if (highCurrent && !wasHigh) {
    broadcastOnThresholdCrossing = true;
  }
  currentWindow = CurrentWindow{};
  currentWindow.startUs = micros();
}

// ===== ESP-NOW COMMUNICATION =====
bool setupEspNow() {
  esp_err_t result = esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (result != ESP_OK) {
    Serial.printf("Failed to set ESP-NOW channel: %s\n", esp_err_to_name(result));
    return false;
  }

  result = esp_now_init();
  if (result != ESP_OK) {
    Serial.printf("Error initializing ESP-NOW: %s\n", esp_err_to_name(result));
    return false;
  }

  result = esp_now_register_send_cb(onDataSent);
  if (result != ESP_OK) {
    Serial.printf("Failed to register send callback: %s\n", esp_err_to_name(result));
    return false;
  }

  esp_now_peer_info_t peer = {};
  memset(peer.peer_addr, 0xFF, sizeof(peer.peer_addr));
  peer.channel = 0;
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;
  result = esp_now_add_peer(&peer);
  if (result != ESP_OK) {
    Serial.printf("Failed to add broadcast peer: %s\n", esp_err_to_name(result));
    return false;
  }

  return true;
}

void broadcastData() {
  if (rawValues.empty()) {
    Serial.println("Water raw: unavailable");
  } else {
    Serial.printf("Water raw (median): %d\n", median);
  }
  if (currentRmsCounts >= 0.0f) {
    Serial.printf("Current raw RMS: %.2f ADC counts\n", currentRmsCounts);
  } else {
    Serial.println("Current raw RMS: unavailable");
  }
  char message[ESP_NOW_MAX_DATA_LEN + 1];
  int length = snprintf(message, sizeof(message), "%s, %d, %.1f",
                        DEVICE_NAME, static_cast<int>(waterLevel),
                        static_cast<double>(currentMeasured));
  if (length <= 0 || length > ESP_NOW_MAX_DATA_LEN) {
    Serial.println("Cannot broadcast: formatted message is invalid or too long");
    return;
  }
  
  // Broadcast to all devices (0xFF:0xFF:0xFF:0xFF:0xFF:0xFF)
  uint8_t broadcastAddr[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  
  esp_err_t result = esp_now_send(
      broadcastAddr, reinterpret_cast<const uint8_t *>(message), length);
  
  if (result == ESP_OK) {
    Serial.println(message);
  } else {
    Serial.print("Send failed with error code: ");
    Serial.println(esp_err_to_name(result));
  }
}

void onDataSent(const uint8_t *mac_addr, esp_now_send_status_t status) {
  if (status != ESP_NOW_SEND_SUCCESS) {
    Serial.println("Broadcast send failed");
  }
}

// ===== UTILITY FUNCTIONS =====
void blinkLed(int times) {
  for (int i = 0; i < times; i++) {
    digitalWrite(LED_PIN, LOW);
    delay(100);
    digitalWrite(LED_PIN, HIGH);
    delay(100);
  }
}
