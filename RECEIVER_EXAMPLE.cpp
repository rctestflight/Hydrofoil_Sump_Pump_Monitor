// ============================================================================
// EXAMPLE: ESP-NOW Receiver for Sump Pump Monitor Broadcasts
// ============================================================================
//
// This example shows how to receive broadcasts from the Sump Pump Monitor
// on a different ESP32 device. The receiver displays the sensor readings.
//
// Upload this to any other ESP32 board to receive the broadcasts.
// ============================================================================

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>

const uint8_t ESPNOW_CHANNEL = 1;  // Must match the sender

// Parsed from the sender's comma-separated text.
struct BroadcastMessage {
  char deviceMac[18];
  uint32_t hopNumber;
  uint32_t messageNumber;
  int waterRaw;
  float current;
  float temperatureF;
  float humidity;
};

// Timing for display updates
unsigned long lastDisplayUpdate = 0;
const unsigned long DISPLAY_UPDATE_INTERVAL = 1000;  // Update display every 1 second

// Latest received values
BroadcastMessage latestMessage = {};
bool dataReceived = false;
portMUX_TYPE messageLock = portMUX_INITIALIZER_UNLOCKED;
void displayData();

// ===== RECEIVER CALLBACK =====
void onRecv(const uint8_t *mac_addr, const uint8_t *data, int data_len) {
  if (data_len <= 0 || data_len > ESP_NOW_MAX_DATA_LEN ||
      memchr(data, '\0', data_len) != nullptr) {
    Serial.println("ERROR: Invalid text message length or embedded NUL");
    return;
  }

  char text[ESP_NOW_MAX_DATA_LEN + 1];
  memcpy(text, data, data_len);
  text[data_len] = '\0';
  BroadcastMessage parsed = {};
  char hopText[11] = {};
  char numberText[11] = {};
  int consumed = 0;
  if (sscanf(text, "%17[^,], %10[0-9], %10[0-9], %d, %f, %f, %f%n",
             parsed.deviceMac, hopText, numberText, &parsed.waterRaw,
             &parsed.current, &parsed.temperatureF, &parsed.humidity, &consumed) != 7 ||
      consumed != data_len || !isfinite(parsed.current) ||
      !isfinite(parsed.temperatureF) || !isfinite(parsed.humidity) ||
      parsed.waterRaw < -1 ||
      (parsed.current < 0.0f && parsed.current != -1.0f) ||
      (parsed.humidity != -1.0f &&
       (parsed.humidity < 0.0f || parsed.humidity > 100.0f))) {
    Serial.println("ERROR: Invalid measurement text");
    return;
  }
  if (strlen(parsed.deviceMac) != 17) {
    Serial.println("ERROR: Invalid device MAC address");
    return;
  }
  for (int i = 0; i < 17; ++i) {
    if ((i % 3 == 2 && parsed.deviceMac[i] != ':') ||
        (i % 3 != 2 && !isxdigit(static_cast<unsigned char>(parsed.deviceMac[i])))) {
      Serial.println("ERROR: Invalid device MAC address");
      return;
    }
  }
  errno = 0;
  unsigned long hop = strtoul(hopText, nullptr, 10);
  if (errno == ERANGE || hop > UINT32_MAX) {
    Serial.println("ERROR: Invalid hop number");
    return;
  }
  parsed.hopNumber = static_cast<uint32_t>(hop);
  errno = 0;
  unsigned long number = strtoul(numberText, nullptr, 10);
  if (errno == ERANGE || number == 0 || number > UINT32_MAX) {
    Serial.println("ERROR: Invalid message number");
    return;
  }
  parsed.messageNumber = static_cast<uint32_t>(number);

  portENTER_CRITICAL(&messageLock);
  latestMessage = parsed;
  dataReceived = true;
  portEXIT_CRITICAL(&messageLock);
    
    // Print immediately when received
    Serial.println("\n━━━ NEW BROADCAST RECEIVED ━━━");
    Serial.print("MAC: ");
    for (int i = 0; i < 6; i++) {
      Serial.printf("%02X", mac_addr[i]);
      if (i < 5) Serial.print(":");
    }
    Serial.println();
}

// ===== SETUP =====
void setup() {
  Serial.begin(115200);
  delay(1000);
  
  Serial.println("\n\n╔════════════════════════════════════════╗");
  Serial.println("║   Sump Pump Monitor - ESP-NOW Receiver ║");
  Serial.println("╚════════════════════════════════════════╝\n");
  
  // Initialize WiFi in station mode
  if (!WiFi.mode(WIFI_STA)) {
    Serial.println("ERROR: Failed to start WiFi station mode");
    return;
  }
  WiFi.disconnect();

  esp_err_t channelResult = esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (channelResult != ESP_OK) {
    Serial.printf("ERROR: Failed to set ESP-NOW channel: %s\n", esp_err_to_name(channelResult));
    return;
  }
  Serial.printf("Listening on ESP-NOW channel %u\n", ESPNOW_CHANNEL);
  
  Serial.print("Receiver MAC: ");
  Serial.println(WiFi.macAddress());
  
  // Initialize ESP-NOW
  if (esp_now_init() != ESP_OK) {
    Serial.println("ERROR: ESP-NOW initialization failed!");
    return;
  }
  
  // Register receive callback
  if (esp_now_register_recv_cb(onRecv) != ESP_OK) {
    Serial.println("ERROR: Failed to register receive callback");
    return;
  }
  
  Serial.println("\n✓ ESP-NOW initialized and listening for broadcasts...\n");
  Serial.println("Waiting for sump monitor broadcasts...\n");
}

// ===== MAIN LOOP =====
void loop() {
  unsigned long currentTime = millis();
  
  // Update display periodically
  if (currentTime - lastDisplayUpdate >= DISPLAY_UPDATE_INTERVAL) {
    lastDisplayUpdate = currentTime;
    
    portENTER_CRITICAL(&messageLock);
    bool hasData = dataReceived;
    portEXIT_CRITICAL(&messageLock);
    if (hasData) {
      displayData();
    } else {
      Serial.print(".");  // Waiting indicator
    }
  }
  
  delay(10);
}

// ===== DISPLAY FUNCTIONS =====
void displayData() {
  portENTER_CRITICAL(&messageLock);
  BroadcastMessage message = latestMessage;
  portEXIT_CRITICAL(&messageLock);
  Serial.println("\n┌─────────────────────────────────┐");
  Serial.printf("│ MAC: %-26s│\n", message.deviceMac);
  Serial.printf("│ Hops: %-25" PRIu32 "│\n", message.hopNumber);
  Serial.printf("│ Message: %-22" PRIu32 "│\n", message.messageNumber);
  Serial.println("├─────────────────────────────────┤");
  if (message.waterRaw < 0) {
    Serial.println("│ Water raw: unavailable          │");
  } else {
    Serial.printf("│ Water raw: %d timer ticks\n", message.waterRaw);
  }
  if (message.current < 0.0f) {
    Serial.println("│ Current: unavailable            │");
  } else {
    Serial.printf("│ Current Draw: %.2f A            │\n", message.current);
  }
  if (message.temperatureF == -999.0f) {
    Serial.println("│ Temperature: unavailable        │");
  } else {
    Serial.printf("│ Temperature: %.1f F             │\n", message.temperatureF);
  }
  if (message.humidity == -1.0f) {
    Serial.println("│ Humidity: unavailable           │");
  } else {
    Serial.printf("│ Humidity: %.1f %%               │\n", message.humidity);
  }
  Serial.println("└─────────────────────────────────┘");
}

// ===== OPTIONAL: ADVANCED DISPLAY WITH STATUS =====
/*
void displayDataAdvanced() {
  static unsigned long lastReceiveTime = 0;
  unsigned long currentTime = millis();
  unsigned long timeSinceReceive = currentTime - lastReceiveTime;
  
  Serial.print("\033[2J");  // Clear screen (ANSI)
  Serial.print("\033[H");   // Home cursor
  
  Serial.println("╔═══════════════════════════════════════╗");
  Serial.println("║      Sump Pump Monitor Status         ║");
  Serial.println("╚═══════════════════════════════════════╝");
  
  Serial.printf("\nMAC: %s\n", latestMessage.deviceMac);
  Serial.printf("Hops: %" PRIu32 "\n", latestMessage.hopNumber);
  Serial.printf("Message: %" PRIu32 "\n", latestMessage.messageNumber);
  
  Serial.println("\n━━━ MEASUREMENTS ━━━");
  
  if (latestMessage.waterRaw < 0) {
    Serial.println("\nWater raw: unavailable");
  } else {
    Serial.printf("\nWater raw: %d timer ticks\n", latestMessage.waterRaw);
  }
  
  Serial.printf("\nCurrent Draw: %.2f A\n", latestMessage.current);
  Serial.print("  Status: ");
  if (latestMessage.current > 5.0) {
    Serial.println("⚡ PUMP RUNNING (High Load)");
  } else if (latestMessage.current > 1.0) {
    Serial.println("⚡ PUMP RUNNING");
  } else {
    Serial.println("✓ Idle");
  }
  
  Serial.printf("\nLast Update: %lu ms ago\n", timeSinceReceive);
  if (timeSinceReceive > 15000) {
    Serial.println("⚠️  NO RECENT DATA - Check sender!");
  }
  
  Serial.println("\n━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n");
  
  lastReceiveTime = currentTime;
}
*/

// ===== OPTIONAL: LOGGING TO FILE =====
/*
void logDataToFile(const BroadcastMessage &msg) {
  // For use with SPIFFS or SD card
  // Format: timestamp, device, water level, current
  
  unsigned long timestamp = millis() / 1000;  // seconds since boot
  
  char logEntry[128];
  snprintf(logEntry, sizeof(logEntry), 
    "%lu, %s, %d, %.2f A\n",
    timestamp, msg.deviceMac, msg.waterRaw, msg.current);
  
  // Write to file or SD card here
  // File file = SPIFFS.open("/sump_log.csv", "a");
  // file.print(logEntry);
  // file.close();
}
*/

// ===== OPTIONAL: ALERT SYSTEM =====
/*
void checkAlerts(const BroadcastMessage &msg) {
  // High current draw (possible failure)
  if (msg.current > 8.0) {
    Serial.println("🚨 ALERT: High current draw detected!");
  }
  
  // No data recently (communication issue)
  static unsigned long lastDataTime = 0;
  if (millis() - lastDataTime > 20000) {
    Serial.println("🚨 ALERT: No data received for 20 seconds!");
  } else {
    lastDataTime = millis();
  }
}
*/

// ===== OPTIONAL: INTEGRATION WITH OTHER SYSTEMS =====
/*
// Send data to cloud/server
void sendToCloud(const BroadcastMessage &msg) {
  // Example using HTTP POST
  // HTTPClient http;
  // String url = "http://your-server.com/api/sump";
  // String payload = "{\"device\":\"" + String(msg.deviceMac) +
  //                  "\",\"level\":" + msg.waterRaw +
  //                  ",\"current\":" + msg.current + "}";
  // http.POST(url, payload);
}

// MQTT integration
void publishToMQTT(const BroadcastMessage &msg) {
  // Example using PubSubClient
  // client.publish("home/sump/water_level", String(msg.waterRaw).c_str());
  // client.publish("home/sump/current", String(msg.current).c_str());
}

// Home Assistant integration
void publishToHomeAssistant(const BroadcastMessage &msg) {
  // Auto-discovery and publishing to Home Assistant MQTT topics
  // Topic format: homeassistant/sensor/{device}/{property}/state
}
*/
