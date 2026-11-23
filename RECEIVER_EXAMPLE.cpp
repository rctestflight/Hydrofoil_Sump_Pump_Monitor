// ============================================================================
// EXAMPLE: ESP-NOW Receiver for Sump Pump Monitor Broadcasts
// ============================================================================
//
// This example shows how to receive broadcasts from the Sump Pump Monitor
// on a different ESP32 device. The receiver will display water level and
// current readings as they arrive.
//
// Upload this to any other ESP32 board to receive the broadcasts.
// ============================================================================

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <math.h>

const uint8_t ESPNOW_CHANNEL = 1;  // Must match the sender

// Parsed from the sender's comma-separated text.
struct BroadcastMessage {
  char deviceName[32];
  int waterLevel;
  float current;
};

// Timing for display updates
unsigned long lastDisplayUpdate = 0;
const unsigned long DISPLAY_UPDATE_INTERVAL = 1000;  // Update display every 1 second

// Latest received values
BroadcastMessage latestMessage = {};
bool dataReceived = false;
portMUX_TYPE messageLock = portMUX_INITIALIZER_UNLOCKED;
void displayData();
void drawWaterBar(int level);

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
  int consumed = 0;
  if (sscanf(text, "%31[^,], %d, %f%n", parsed.deviceName,
             &parsed.waterLevel, &parsed.current, &consumed) != 3 ||
      consumed != data_len || !isfinite(parsed.current) ||
      parsed.waterLevel < -1 || parsed.waterLevel > 100 ||
      (parsed.current < 0.0f && parsed.current != -1.0f)) {
    Serial.println("ERROR: Invalid measurement text");
    return;
  }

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
  Serial.println("Waiting for broadcasts from \"Sump 1\" device...\n");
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
  Serial.printf("│ Device: %-23s│\n", message.deviceName);
  Serial.println("├─────────────────────────────────┤");
  if (message.waterLevel < 0) {
    Serial.println("│ Water Level: unavailable        │");
  } else {
    Serial.printf("│ Water Level: %3d%% ", message.waterLevel);
    drawWaterBar(message.waterLevel);
    Serial.println("│");
  }
  if (message.current < 0.0f) {
    Serial.println("│ Current: unavailable            │");
  } else {
    Serial.printf("│ Current Draw: %.2f A            │\n", message.current);
  }
  Serial.println("└─────────────────────────────────┘");
}

void drawWaterBar(int level) {
  int filled = (level + 5) / 10;  // 0-10 chars
  Serial.print("[");
  for (int i = 0; i < filled; i++) Serial.print("█");
  for (int i = filled; i < 10; i++) Serial.print("░");
  Serial.print("]");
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
  
  Serial.printf("\nDevice: %s\n", latestMessage.deviceName);
  Serial.printf("MAC: %02X:%02X:%02X:%02X:%02X:%02X\n", 
    latestMessage.deviceName[0], latestMessage.deviceName[1],
    latestMessage.deviceName[2], latestMessage.deviceName[3],
    latestMessage.deviceName[4], latestMessage.deviceName[5]);
  
  Serial.println("\n━━━ MEASUREMENTS ━━━");
  
  Serial.print("\nWater Level: ");
  Serial.printf("%3d%%  ", latestMessage.waterLevel);
  drawWaterBar(latestMessage.waterLevel);
  
  // Status indicators
  Serial.print("\n  Status: ");
  if (latestMessage.waterLevel > 90) {
    Serial.println("⚠️  TANK NEARLY FULL");
  } else if (latestMessage.waterLevel > 70) {
    Serial.println("✓ High");
  } else if (latestMessage.waterLevel > 30) {
    Serial.println("✓ Normal");
  } else {
    Serial.println("⚠️  Low");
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
    "%lu, %s, %d%%, %.2f A\n",
    timestamp, msg.deviceName, msg.waterLevel, msg.current);
  
  // Write to file or SD card here
  // File file = SPIFFS.open("/sump_log.csv", "a");
  // file.print(logEntry);
  // file.close();
}
*/

// ===== OPTIONAL: ALERT SYSTEM =====
/*
void checkAlerts(const BroadcastMessage &msg) {
  // Tank too full (might overflow)
  if (msg.waterLevel >= 95) {
    Serial.println("🚨 ALERT: Tank at critical level!");
  }
  
  // Tank too low (pump dry-running risk)
  if (msg.waterLevel <= 5 && msg.waterLevel > 0) {
    Serial.println("🚨 ALERT: Tank critically low!");
  }
  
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
  // String payload = "{\"device\":\"" + String(msg.deviceName) + 
  //                  "\",\"level\":" + msg.waterLevel + 
  //                  ",\"current\":" + msg.current + "}";
  // http.POST(url, payload);
}

// MQTT integration
void publishToMQTT(const BroadcastMessage &msg) {
  // Example using PubSubClient
  // client.publish("home/sump/water_level", String(msg.waterLevel).c_str());
  // client.publish("home/sump/current", String(msg.current).c_str());
}

// Home Assistant integration
void publishToHomeAssistant(const BroadcastMessage &msg) {
  // Auto-discovery and publishing to Home Assistant MQTT topics
  // Topic format: homeassistant/sensor/{device}/{property}/state
}
*/
