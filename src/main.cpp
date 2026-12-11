#include <Arduino.h>
#include <ArduinoOTA.h>
#include <WiFi.h>
#include <DHT.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <vector>
#include <algorithm>
#include <inttypes.h>
#include <math.h>

// ===== CONFIGURATION =====
const uint8_t ESPNOW_CHANNEL = 1;    // Receiver must use the same channel
const uint32_t OTA_WINDOW_MS = 300000; // access point is up for 5 minutes after boot
// Run this in the terminal to upload: pio run -e esp32-c3-devkitm-1-ota -t upload

// ===== PIN DEFINITIONS =====
const int CAPACITANCE_PIN = GPIO_NUM_6;  // Water level measurement
const int CURRENT_SENSOR_PIN = GPIO_NUM_3;  // TA12 current sensor (ADC pin)
const int DHT_PIN = GPIO_NUM_1;
const int LED_PIN = GPIO_NUM_8;  // Status LED

// ===== MEASUREMENT TIMING =====
const unsigned long BROADCAST_INTERVAL_MS = 10000;
const unsigned long ACTIVE_BROADCAST_INTERVAL_MS = 200; // broadcast at this rate when the pump turns on
const unsigned long SERIAL_INTERVAL_MS = 1000;
constexpr float CURRENT_THRESHOLD = 0.2f;  // Above this number of Amps the pump is considered on
const unsigned long MEASUREMENT_SAMPLE_RATE_MS = 100;  // Sample every 100ms for averaging
const uint32_t CAPACITANCE_TIMEOUT_US = 50000;
const uint32_t CURRENT_WINDOW_US = 100000;  // Six 60 Hz cycles
const uint32_t CURRENT_SAMPLE_INTERVAL_US = 500;
const unsigned int CURRENT_MIN_SAMPLES = 150;
const unsigned long DHT_INTERVAL_MS = 2000;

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
int median = -1;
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
DHT dht(DHT_PIN, DHT11);
float temperatureF = NAN;
float humidity = NAN;
bool dhtFailureReported = false;

// Timing
unsigned long lastBroadcastTime = 0;
unsigned long lastSerialTime = 0;
unsigned long lastMeasurementTime = 0;
unsigned long lastDhtReadTime = 0;
bool espNowReady = false;
bool setupReady = false;
const uint32_t OTA_LED_INTERVAL_MS = 100;
bool broadcastLedOn = false;
unsigned long broadcastLedStarted = 0;
bool otaAccessPointActive = false;
TaskHandle_t otaLedTaskHandle = nullptr;
uint32_t lastOtaStopAttempt = 0;
uint8_t deviceMac[6];
char deviceMacText[18];
uint32_t nextMessageNumber = 1;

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
static_assert(broadcastDue(0, 0, true, true) &&
              (ACTIVE_BROADCAST_INTERVAL_MS == 0 ||
               !broadcastDue(ACTIVE_BROADCAST_INTERVAL_MS - 1, 0, true, false)) &&
              broadcastDue(ACTIVE_BROADCAST_INTERVAL_MS, 0, true, false) &&
              (BROADCAST_INTERVAL_MS == 0 ||
               !broadcastDue(BROADCAST_INTERVAL_MS - 1, 0, false, false)) &&
              broadcastDue(BROADCAST_INTERVAL_MS, 0, false, false) &&
              (ACTIVE_BROADCAST_INTERVAL_MS == 0 ||
               !broadcastDue(ACTIVE_BROADCAST_INTERVAL_MS - 2, UINT32_MAX, true, false)) &&
              broadcastDue(ACTIVE_BROADCAST_INTERVAL_MS - 1, UINT32_MAX, true, false),
              "Broadcast scheduling must respect intervals and timer rollover");

// Hardware timer for capacitance measurement
hw_timer_t *timer = NULL;

// ===== FUNCTION DECLARATIONS =====
void setupCapacitanceMeasurement();
void setupCurrentMeasurement();
bool setupEspNow();
void setupOtaAccessPoint();
void updateOtaAccessPoint();
void otaLedTask(void *parameter);
void startMeasurement();
void updateWaterMedian();
bool updateCurrentMeasurement();
void updateDhtMeasurement();
bool formatMessage(char *message, size_t size);
void printMeasurements();
void broadcastData();
void blinkLed(int times);
void onDataSent(const uint8_t *mac_addr, esp_now_send_status_t status);
int getMedian(const std::vector<int> &values);

// ===== SETUP =====
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  // Set up LED
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  
  // Set up analog input for current sensor
  pinMode(CURRENT_SENSOR_PIN, INPUT);
  analogReadResolution(12);  // 12-bit ADC
  analogSetPinAttenuation(CURRENT_SENSOR_PIN, ADC_11db);
  dht.begin();
  
  // Initialize WiFi in station mode (required for ESP-NOW)
  if (!WiFi.mode(WIFI_STA)) {
    Serial.println("Failed to start WiFi station mode");
    return;
  }
  WiFi.disconnect();

  esp_err_t macResult = esp_wifi_get_mac(WIFI_IF_STA, deviceMac);
  if (macResult != ESP_OK) {
    Serial.printf("Failed to read station MAC address: %s\n", esp_err_to_name(macResult));
    return;
  }
  snprintf(deviceMacText, sizeof(deviceMacText), "%02X:%02X:%02X:%02X:%02X:%02X",
           static_cast<unsigned int>(deviceMac[0]), static_cast<unsigned int>(deviceMac[1]),
           static_cast<unsigned int>(deviceMac[2]), static_cast<unsigned int>(deviceMac[3]),
           static_cast<unsigned int>(deviceMac[4]), static_cast<unsigned int>(deviceMac[5]));

  setupOtaAccessPoint();
  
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

  if (!otaAccessPointActive) {
    blinkLed(2);
  }
  lastDhtReadTime = millis();
  currentWindow.startUs = micros();
}

// ===== MAIN LOOP =====
void loop() {
  updateOtaAccessPoint();
  if (!setupReady) {
    delay(otaAccessPointActive ? 10 : 1000);
    return;
  }
  unsigned long currentTime = millis();
  
  bool currentWindowCompleted = updateCurrentMeasurement();
  currentTime = millis();

  if (!otaAccessPointActive && broadcastLedOn &&
      currentTime - broadcastLedStarted >= 100) {
    digitalWrite(LED_PIN, HIGH);
    broadcastLedOn = false;
  }

  if (espNowReady &&
      broadcastDue(currentTime, lastBroadcastTime, highCurrent,
                   broadcastOnThresholdCrossing)) {
    updateWaterMedian();
    broadcastData();
    lastBroadcastTime = millis();
    broadcastOnThresholdCrossing = false;
    if (!otaAccessPointActive) {
      digitalWrite(LED_PIN, LOW);
      broadcastLedStarted = lastBroadcastTime;
      broadcastLedOn = true;
    }
  }

  if (currentWindowCompleted && millis() - lastDhtReadTime >= DHT_INTERVAL_MS) {
    updateDhtMeasurement();
    currentWindow.startUs = micros();
  }

  currentTime = millis();
  if (currentTime - lastSerialTime >= SERIAL_INTERVAL_MS) {
    updateWaterMedian();
    printMeasurements();
    lastSerialTime = millis();
  }

  currentTime = millis();
  if (currentTime - lastMeasurementTime >= MEASUREMENT_SAMPLE_RATE_MS) {
    lastMeasurementTime = currentTime;
    startMeasurement();  // Capacitance measurement
  }

  delayMicroseconds(100);
}

// ===== TEMPORARY OTA ACCESS POINT =====
void otaLedTask(void *parameter) {
  (void)parameter;
  for (;;) {
    digitalWrite(LED_PIN, LOW);
    vTaskDelay(pdMS_TO_TICKS(OTA_LED_INTERVAL_MS));
    digitalWrite(LED_PIN, HIGH);
    vTaskDelay(pdMS_TO_TICKS(OTA_LED_INTERVAL_MS));
  }
}

void setupOtaAccessPoint() {
  char ssid[32];
  snprintf(ssid, sizeof(ssid), "Sump_OTA_Update(%02X%02X%02X%02X%02X%02X)",
           static_cast<unsigned int>(deviceMac[0]), static_cast<unsigned int>(deviceMac[1]),
           static_cast<unsigned int>(deviceMac[2]), static_cast<unsigned int>(deviceMac[3]),
           static_cast<unsigned int>(deviceMac[4]), static_cast<unsigned int>(deviceMac[5]));

  if (!WiFi.softAP(ssid, nullptr, ESPNOW_CHANNEL)) {
    Serial.println("Failed to start OTA access point");
    if (!WiFi.enableAP(false)) {
      Serial.println("Failed to disable OTA access point");
    }
    return;
  }
  if (xTaskCreate(otaLedTask, "ota-led", 2048, nullptr, 1,
                  &otaLedTaskHandle) != pdPASS) {
    Serial.println("Failed to start OTA LED task");
    if (!WiFi.enableAP(false)) {
      Serial.println("Failed to disable OTA access point");
    }
    return;
  }

  ArduinoOTA.setMdnsEnabled(false);
  ArduinoOTA.onStart([]() { Serial.println("OTA update started"); });
  ArduinoOTA.onEnd([]() { Serial.println("OTA update complete; restarting"); });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("OTA update failed: %u\n", static_cast<unsigned int>(error));
  });
  ArduinoOTA.begin();
  otaAccessPointActive = true;
  Serial.printf("Open OTA access point: %s\n", ssid);
  Serial.print("OTA IP address: ");
  Serial.println(WiFi.softAPIP());
  Serial.println("WARNING: OTA access and updates are unauthenticated");
}

void updateOtaAccessPoint() {
  if (!otaAccessPointActive) {
    return;
  }
  if (millis() < OTA_WINDOW_MS) {
    ArduinoOTA.handle();
    // ArduinoOTA accepts a request on one call and starts the transfer on the next.
    ArduinoOTA.handle();
    return;
  }
  if (lastOtaStopAttempt != 0 && millis() - lastOtaStopAttempt < 1000) {
    return;
  }
  lastOtaStopAttempt = millis();
  if (!WiFi.enableAP(false)) {
    Serial.println("Failed to stop OTA access point; retrying");
    return;
  }
  ArduinoOTA.end();
  otaAccessPointActive = false;
  vTaskDelete(otaLedTaskHandle);
  otaLedTaskHandle = nullptr;
  digitalWrite(LED_PIN, HIGH);
  Serial.println("OTA access point stopped");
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
    median = -1;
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

void updateWaterMedian() {
  if (rawValues.size() == 0) {
    return;
  }
  
  median = getMedian(rawValues);
}

int getMedian(const std::vector<int> &values) {
  std::vector<int> temp = values;
  std::sort(temp.begin(), temp.end());
  return temp[temp.size() / 2];
}

// ===== CURRENT MEASUREMENT =====
bool updateCurrentMeasurement() {
  const uint32_t now = micros();
  const uint32_t elapsed = now - currentWindow.startUs;
  if (elapsed < CURRENT_WINDOW_US) {
    if (elapsed < currentWindow.nextSampleUs) {
      return false;
    }
    const int sample = analogRead(CURRENT_SENSOR_PIN);
    currentWindow.sum += sample;
    currentWindow.sumSquares += static_cast<double>(sample) * sample;
    ++currentWindow.sampleCount;
    currentWindow.nextSampleUs += CURRENT_SAMPLE_INTERVAL_US;
    if (currentWindow.nextSampleUs <= elapsed) {
      currentWindow.nextSampleUs = elapsed + CURRENT_SAMPLE_INTERVAL_US;
    }
    return false;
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
  return true;
}

void updateDhtMeasurement() {
  const float measuredHumidity = dht.readHumidity();
  const float measuredTemperature = dht.readTemperature(true);
  lastDhtReadTime = millis();

  if (isnan(measuredHumidity) || isnan(measuredTemperature)) {
    temperatureF = NAN;
    humidity = NAN;
    if (!dhtFailureReported) {
      Serial.println("DHT11 read failed; temperature and humidity unavailable");
      dhtFailureReported = true;
    }
    return;
  }

  temperatureF = measuredTemperature;
  humidity = measuredHumidity;
  dhtFailureReported = false;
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

bool formatMessage(char *message, size_t size) {
  int length = snprintf(message, size, "%s, 0, %" PRIu32 ", %d, %.1f, %.1f, %.1f",
                        deviceMacText, nextMessageNumber, median,
                        static_cast<double>(currentMeasured),
                        static_cast<double>(isnan(temperatureF) ? -999.0f : temperatureF),
                        static_cast<double>(isnan(humidity) ? -1.0f : humidity));
  if (length <= 0 || static_cast<size_t>(length) >= size ||
      length > ESP_NOW_MAX_DATA_LEN) {
    Serial.println("Cannot format message: invalid or too long");
    return false;
  }
  return true;
}

void printMeasurements() {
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
  if (isnan(temperatureF) || isnan(humidity)) {
    Serial.println("Temperature and humidity: unavailable");
  } else {
    Serial.printf("Temperature: %.1f F, Humidity: %.1f %%\n",
                  temperatureF, humidity);
  }
  char message[ESP_NOW_MAX_DATA_LEN + 1];
  if (formatMessage(message, sizeof(message))) {
    Serial.print("Next broadcast preview: ");
    Serial.println(message);
  }
}

void broadcastData() {
  char message[ESP_NOW_MAX_DATA_LEN + 1];
  if (!formatMessage(message, sizeof(message))) {
    return;
  }
  
  // Broadcast to all devices (0xFF:0xFF:0xFF:0xFF:0xFF:0xFF)
  uint8_t broadcastAddr[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  
  esp_err_t result = esp_now_send(
      broadcastAddr, reinterpret_cast<const uint8_t *>(message), strlen(message));
  
  if (result != ESP_OK) {
    Serial.print("Send failed with error code: ");
    Serial.println(esp_err_to_name(result));
  } else {
    nextMessageNumber = nextMessageNumber == UINT32_MAX ? 1 : nextMessageNumber + 1;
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
