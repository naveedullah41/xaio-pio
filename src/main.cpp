#include <cstddef>
#include <Preferences.h>
#include <ArduinoJson.h>
#include "esp_system.h"
/*****************************************************************************************************
**  FILENAME      : main.cpp
**  VERSION       : 1.0
**  DATE          : 2026-05-14
**  PLATFORM      : XIAO ESP32C6 (SEEED MR60FDA2 mmWave Fall Detection Kit)
**  AUTHOR        : Naveed
**  DESCRIPTION   : Sensor device — mmWave presence / fall detection + ambient light.
**                  Publishes sensor state to HiveMQ Cloud (TLS, port 8883) on state change.
**                  Topic  : device/<sensor_id>/sensor-data
**                  OTA    : device/<auth_token>/ota  (MQTT-triggered HTTPS update)
**                  LED    : BLUE = absent | GREEN = present
*****************************************************************************************************/

#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include <hp_BH1750.h>
#include "Seeed_Arduino_mmWave.h"
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiServer.h>
#include <PubSubClient.h>
#include <WiFiClientSecure.h>
#include <HTTPUpdate.h>
#include <esp_ota_ops.h>

#ifdef ESP32
#  include <HardwareSerial.h>
HardwareSerial mmwaveSerial(0);
#else
#  define mmwaveSerial Serial1
#endif

/*****************************************************************************************************
**                          HARDWARE & CREDENTIALS
*****************************************************************************************************/

// Debug flag
#define DEBUG_LOG  true  // Master switch — set false to disable ALL serial output

// Forward declarations needed before DBG macros (defined in TELNET LOG section below)
static void tlog(const char* msg);
static void tlogf(const char* fmt, ...);

// Conditional logging macros — mirrors to both Serial and any connected Telnet client
#if DEBUG_LOG
  #define DBG_PRINT(msg)   tlog(msg)
  #define DBG_PRINTLN(msg) tlogf("%s\n", msg)
  #define DBG_PRINTF(...)  tlogf(__VA_ARGS__)
#else
  #define DBG_PRINT(...)   ((void)0)
  #define DBG_PRINTLN(...) ((void)0)
  #define DBG_PRINTF(...)  ((void)0)
#endif

/****** WiFi credentials ******/
const char* WIFI_SSID = "LAVUI_4G1";
const char* WIFI_PASS = "Lavui@112";

/****** HiveMQ Cloud broker — TLS port 8883, no CA pinning (setInsecure) ******/
const char* MQTT_BROKER = "b65e11ec7e594a62acd48ad27ee4488f.s1.eu.hivemq.cloud";
const int   MQTT_PORT   = 8883;
const char* MQTT_USER   = "SyncN_MQTT_IOT";
const char* MQTT_PASS   = "wiwxaf-9ryjva-wohkaH";

/****** Device credentials ******/
const char* AUTH_TOKEN = "e6ac2326-5660-4d23-92fb-68107142496e";
const char* SENSOR_ID  = "6a0448837a7f06ff5b02721b";
#define FIRMWARE_VERSION  "1.0"
#define DEVICE_TYPE       "Controller"

// Runtime topics — built in setup()
char MQTT_TOPIC[80];          // device/<sensor_id>/sensor-data
char OTA_COMMAND_TOPIC[80];   // device/<auth_token>/ota
char OTA_VER_TOPIC[80];       // device/<auth_token>/version

/****** Timing ******/
const unsigned long PRINT_INTERVAL      = 60000UL;  // Periodic tuning summary every 60 s
const unsigned long RECONNECT_DELAY     =  5000UL;  // MQTT reconnect retry gap
const unsigned long PRESENCE_TIMEOUT_MS = 60000UL;  // Absence confirmed after 60 s of no radar hit

/*****************************************************************************************************
**                          HARDWARE INSTANCES
*****************************************************************************************************/
hp_BH1750         BH1750;
SEEED_MR60FDA2    mmWave;
Adafruit_NeoPixel pixels(1, D1, NEO_GRB + NEO_KHZ800);

// Transport: native ESP32 TLS client -> PubSubClient
class MqttSecureClient : public WiFiClientSecure {
 public:
  void setBufferSizes(int, int) {}
};

WiFiClient       wifiClient;
MqttSecureClient mqttSecureClient;
PubSubClient     mqttClient(mqttSecureClient);
#define sslClient mqttSecureClient

// Telnet log server — mirrors Serial output to any connected client on port 23
WiFiServer telnetServer(23);
WiFiClient telnetClient;

/*****************************************************************************************************
**                          SHARED STATE
*****************************************************************************************************/
uint32_t sensitivity = 18;
float    height = 3.2f, threshold = 1.0f;
float    rect_XL, rect_XR, rect_ZF, rect_ZB;

typedef enum { ABSENT, PRESENT } PRESENCE_STATE;
PRESENCE_STATE status     = ABSENT;
PRESENCE_STATE lastStatus = ABSENT;

float         lux                  = 100.0f;
unsigned long lastPresenceMs       = 0;
unsigned long lastPrint            = 0;
unsigned long lastReconnectAttempt = 0;
bool          raw_human = false, raw_fall = false;
bool          raw_human_valid = false, raw_fall_valid = false;

/*****************************************************************************************************
**                          OTA / NVS CONFIG
*****************************************************************************************************/
/****** NVS OTA config — single struct, one flash read/write ******/
struct NVSConfig {
  char oldOTA[16];
  char latestOTA[16];
  char otaUrl[256];
  char otaType[32];
};
NVSConfig cfg;

/****** OTA ack state — set by checkOTA(), published after first MQTT connect ******/
enum OtaAckKind : uint8_t { OTA_ACK_NONE = 0, OTA_ACK_SUCCESS, OTA_ACK_FAILURE };
OtaAckKind otaAckPending     = OTA_ACK_NONE;
char       otaAckVersion[16] = {0};
char       otaAckType[32]    = {0};
char       otaAckError[64]   = {0};

/*****************************************************************************************************
**                          TELNET LOG SERVER
*****************************************************************************************************/
static void tlog(const char* msg) {
  Serial.print(msg);
  if (telnetClient && telnetClient.connected()) {
    telnetClient.print(msg);
  }
}

static void tlogf(const char* fmt, ...) {
  char buf[256];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  tlog(buf);
}

static void buildMqttClientId(char* clientId, size_t len) {
  const uint64_t chipId = ESP.getEfuseMac();
  const uint16_t upper  = (uint16_t)(chipId >> 32);
  const uint32_t lower  = (uint32_t)chipId;
  snprintf(clientId, len, "xiao-%04X%08lX", upper, (unsigned long)lower);
}

static void logMqttTlsError(const char* prefix) {
  char tlsBuf[128] = {0};
  int tlsErr = mqttSecureClient.lastError(tlsBuf, sizeof(tlsBuf));
  if (tlsErr != 0) {
    DBG_PRINTF("%s tls=%d (%s)\n", prefix, tlsErr, tlsBuf);
  }
}

/*****************************************************************************************************
**                          NVS HELPERS
*****************************************************************************************************/
static const char* normalizedVersion(const char* v) {
  if (!v) return "";
  while (*v == ' ' || *v == '\t') v++;
  if (*v == 'v' || *v == 'V') v++;
  return v;
}

static bool versionEquals(const char* a, const char* b) {
  return strcmp(normalizedVersion(a), normalizedVersion(b)) == 0;
}

static void loadNVSConfig() {
  Preferences prefs;
  prefs.begin("fw", true);
  size_t len = prefs.getBytes("cfg", &cfg, sizeof(cfg));
  prefs.end();
  if (len != sizeof(cfg)) {
    memset(&cfg, 0, sizeof(cfg));
    strlcpy(cfg.oldOTA,    FIRMWARE_VERSION, sizeof(cfg.oldOTA));
    strlcpy(cfg.latestOTA, FIRMWARE_VERSION, sizeof(cfg.latestOTA));
    DBG_PRINTF("[CFG] First boot — seeded version '%s'\n", FIRMWARE_VERSION);
  } else {
    DBG_PRINTF("[CFG] Loaded: oldOTA='%s' latestOTA='%s' url='%.60s'\n",
               cfg.oldOTA, cfg.latestOTA, cfg.otaUrl);
  }
}

static void saveNVSConfig() {
  Preferences prefs;
  prefs.begin("fw", false);
  prefs.putBytes("cfg", &cfg, sizeof(cfg));
  prefs.end();
}

static bool canPerformHttpOta() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  const esp_partition_t* target  = esp_ota_get_next_update_partition(NULL);
  if (!running || !target) return false;
  return running->address != target->address;
}

/*****************************************************************************************************
**                          HTTPS OTA — runs in setup() before hardware init; may restart
*****************************************************************************************************/
static void checkOTA() {
  DBG_PRINTF("[FW] boot: oldOTA='%s' latestOTA='%s' url='%.60s'\n",
             cfg.oldOTA, cfg.latestOTA, cfg.otaUrl);

  // Confirm successful OTA boot: latestOTA was bumped, url cleared → promote oldOTA
  if (!versionEquals(cfg.oldOTA, cfg.latestOTA) && strlen(cfg.otaUrl) == 0) {
    DBG_PRINTF("[FW] OTA boot confirmed: '%s' (was '%s')\n", cfg.latestOTA, cfg.oldOTA);
    strlcpy(otaAckVersion, cfg.latestOTA, sizeof(otaAckVersion));
    strlcpy(otaAckType,    cfg.otaType,   sizeof(otaAckType));
    otaAckPending = OTA_ACK_SUCCESS;
    strlcpy(cfg.oldOTA, cfg.latestOTA, sizeof(cfg.oldOTA));
    cfg.otaType[0] = '\0';
    saveNVSConfig();
    return;
  }

  if (strlen(cfg.otaUrl) == 0) return;

  DBG_PRINTF("[FW] OTA pending: '%s' -> '%s'\n", cfg.oldOTA, cfg.latestOTA);

  // Type check
  if (strlen(cfg.otaType) > 0 && strcmp(cfg.otaType, DEVICE_TYPE) != 0) {
    DBG_PRINTF("[FW] OTA rejected: type='%s' != device='%s'\n", cfg.otaType, DEVICE_TYPE);
    strlcpy(cfg.latestOTA, cfg.oldOTA, sizeof(cfg.latestOTA));
    cfg.otaUrl[0] = '\0'; cfg.otaType[0] = '\0';
    saveNVSConfig();
    return;
  }

  // Partition safety check
  if (!canPerformHttpOta()) {
    DBG_PRINTLN("[FW] OTA: no safe target partition, clearing");
    strlcpy(cfg.latestOTA, cfg.oldOTA, sizeof(cfg.latestOTA));
    cfg.otaUrl[0] = '\0'; cfg.otaType[0] = '\0';
    saveNVSConfig();
    ESP.restart();
  }

  // Connect WiFi for the download
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(false);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long wstart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wstart < 15000UL) delay(100);
  if (WiFi.status() != WL_CONNECTED) {
    DBG_PRINTLN("[FW] WiFi failed — rebooting in 5 s");
    delay(5000);
    ESP.restart();
  }
  DBG_PRINTF("[FW] WiFi: %s\n", WiFi.localIP().toString().c_str());

  // Perform HTTPS download
  WiFiClientSecure otaClient;
  otaClient.setInsecure();
  httpUpdate.rebootOnUpdate(false);
  httpUpdate.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  DBG_PRINTF("[FW] Downloading: %s\n", cfg.otaUrl);

  t_httpUpdate_return ret = httpUpdate.update(otaClient, cfg.otaUrl);

  if (ret == HTTP_UPDATE_OK) {
    cfg.otaUrl[0] = '\0';
    saveNVSConfig();
    DBG_PRINTLN("[FW] Download OK — rebooting into new firmware");
    ESP.restart();
  } else {
    DBG_PRINTF("[FW] OTA failed: %s\n", httpUpdate.getLastErrorString().c_str());
    strlcpy(otaAckVersion, cfg.latestOTA,                           sizeof(otaAckVersion));
    strlcpy(otaAckType,    cfg.otaType,                             sizeof(otaAckType));
    strlcpy(otaAckError,   httpUpdate.getLastErrorString().c_str(), sizeof(otaAckError));
    otaAckPending = OTA_ACK_FAILURE;
    strlcpy(cfg.latestOTA, cfg.oldOTA, sizeof(cfg.latestOTA));
    cfg.otaUrl[0] = '\0'; cfg.otaType[0] = '\0';
    saveNVSConfig();
    delay(5000);
    ESP.restart();
  }
  while (true) delay(1000);  // unreachable — safety net
}

/*****************************************************************************************************
**                          MQTT CALLBACK
*****************************************************************************************************/
static void mqttCallback(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, OTA_COMMAND_TOPIC) != 0) return;

  char payloadBuf[512];
  if (length >= sizeof(payloadBuf)) {
    DBG_PRINTLN("[OTA] Payload too large");
    return;
  }
  memcpy(payloadBuf, payload, length);
  payloadBuf[length] = '\0';

  JsonDocument doc;
  if (deserializeJson(doc, payloadBuf)) {
    DBG_PRINTLN("[OTA] JSON parse error");
    return;
  }

  const char* ver  = doc["version"] | "";
  const char* url  = doc["url"]     | "";
  const char* type = doc["type"]    | "";

  if (strlen(url) == 0)                                    { DBG_PRINTLN("[OTA] Missing url — ignored"); return; }
  if (versionEquals(ver, cfg.latestOTA))                  { DBG_PRINTF("[OTA] Already on '%s' — ignored\n", ver); return; }
  if (strlen(type) > 0 && strcmp(type, DEVICE_TYPE) != 0) { DBG_PRINTF("[OTA] Wrong type '%s' — ignored\n", type); return; }

  strlcpy(cfg.latestOTA, ver,  sizeof(cfg.latestOTA));
  strlcpy(cfg.otaUrl,    url,  sizeof(cfg.otaUrl));
  strlcpy(cfg.otaType,   type, sizeof(cfg.otaType));
  saveNVSConfig();
  DBG_PRINTF("[OTA] Queued version '%s' — restarting\n", ver);
  delay(100);
  ESP.restart();
}

/*****************************************************************************************************
**                          WiFi HELPERS
*****************************************************************************************************/
static void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  DBG_PRINTF("[WiFi] Connecting to %s ", WIFI_SSID);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);   // keep radio awake — prevents TCP drops from modem sleep
  WiFi.disconnect(false); // reset internal STA state machine — prevents ESP_ERR_WIFI_STATE on retry
  delay(100);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 15000UL) {
    delay(500);
    DBG_PRINT(".");
  }
  DBG_PRINTLN("");
  if (WiFi.status() == WL_CONNECTED) {
    DBG_PRINTF("[WiFi] Connected — IP: %s\n", WiFi.localIP().toString().c_str());
    DBG_PRINTF("[WiFi] RSSI: %d dBm\n", WiFi.RSSI());
    static bool telnetStarted = false;
    if (!telnetStarted) {
      telnetServer.begin();
      telnetServer.setNoDelay(true);
      telnetStarted = true;
      DBG_PRINTF("[Telnet] Server started on port 23 — connect to %s\n",
                 WiFi.localIP().toString().c_str());
    }
  } else {
    DBG_PRINTLN("[WiFi] Connection failed — will retry");
  }
}

/*****************************************************************************************************
**                          MQTT HELPERS
*****************************************************************************************************/
static void connectMQTT() {
  if (mqttClient.connected()) return;
  unsigned long now = millis();
  if (now - lastReconnectAttempt < RECONNECT_DELAY) return;
  lastReconnectAttempt = now;

  // Clean up any stale TLS/TCP session before attempting a new connection.
  mqttSecureClient.stop();

  // Apply ALL timeouts unconditionally on EVERY reconnect attempt — matches reference mqttTxTask.
  // wifiClient.setTimeout MUST be set on the underlying client: without it the WiFiClient
  // default (~3 s) can expire mid-TLS-write over a stressed 4G connection, writing a partial
  // MQTT frame which causes HiveMQ to close the session immediately (state=-3).
  mqttSecureClient.setInsecure();
  mqttSecureClient.setTimeout(15);
  mqttSecureClient.setHandshakeTimeout(15);
  wifiClient.setTimeout(5000);      // CRITICAL — underlying stream timeout, was missing
  mqttClient.setSocketTimeout(15);  // 15 s for WiFi (reference uses 15, NOT 30)
  mqttClient.setKeepAlive(60);

  char clientId[32];
  buildMqttClientId(clientId, sizeof(clientId));

  DBG_PRINTF("[MQTT] Connecting to %s:%d as %s ...\n", MQTT_BROKER, MQTT_PORT, clientId);

  char lwtTopic[80];
  snprintf(lwtTopic, sizeof(lwtTopic), "device/%s/status", AUTH_TOKEN);

  bool ok = mqttClient.connect(clientId, MQTT_USER, MQTT_PASS,
                               lwtTopic, 1, true, "{\"status\":\"offline\"}", true);
  if (ok) {
    DBG_PRINTLN("[MQTT] Connected");

    // Wait 500 ms after CONNACK BEFORE subscribe — matches reference mqttTxTask (vTaskDelay 500ms).
    // HiveMQ sends a TLS Session Ticket record immediately after CONNACK.
    // Subscribing too quickly causes the broker to receive a garbled/partial frame
    // and close the session (state=-3). 500 ms lets the ticket be fully consumed.
    delay(500);

    // Publish birth message (retained) — reference does this before subscriptions
    bool birthOk = mqttClient.publish(lwtTopic, "{\"status\":\"online\"}", true);
    bool subOk   = mqttClient.subscribe(OTA_COMMAND_TOPIC);

    if (birthOk) {
      DBG_PRINTF("[MQTT] Birth published -> %s\n", lwtTopic);
    } else {
      DBG_PRINTF("[MQTT] Birth publish failed - state=%d\n", mqttClient.state());
      logMqttTlsError("[MQTT] Birth publish error");
    }

    if (subOk) {
      DBG_PRINTF("[MQTT] Subscribed to OTA: %s\n", OTA_COMMAND_TOPIC);
    } else {
      DBG_PRINTF("[MQTT] Subscribe failed - state=%d topic=%s\n",
                 mqttClient.state(), OTA_COMMAND_TOPIC);
      logMqttTlsError("[MQTT] Subscribe error");
    }

    if (!birthOk || !subOk) {
      DBG_PRINTLN("[MQTT] Post-connect setup failed - closing session");
      mqttSecureClient.stop();
      return;
    }


    // Publish pending OTA ack from checkOTA()
    if (otaAckPending != OTA_ACK_NONE) {
      JsonDocument ackDoc;
      ackDoc["version"] = otaAckVersion;
      ackDoc["type"]    = otaAckType;
      ackDoc["status"]  = (otaAckPending == OTA_ACK_SUCCESS) ? "ok" : "failed";
      if (otaAckPending == OTA_ACK_FAILURE) ackDoc["error"] = otaAckError;
      char ackBuf[256];
      serializeJson(ackDoc, ackBuf);
      if (mqttClient.publish(OTA_VER_TOPIC, ackBuf)) {
        DBG_PRINTF("[OTA-ACK] Published -> %s\n", ackBuf);
        otaAckPending = OTA_ACK_NONE;
      } else {
        DBG_PRINTLN("[OTA-ACK] Publish failed — will retry on next connect");
      }
    }
  } else {
    DBG_PRINTF("[MQTT] Failed — state=%d, retry in %lus\n",
               mqttClient.state(), RECONNECT_DELAY / 1000);
    logMqttTlsError("[MQTT] Connect error");
  }
}

static void publishSensorData() {
  if (!mqttClient.connected()) return;

  JsonDocument doc;
  doc["widget_id"]           = SENSOR_ID;
  doc["attributes"]["state"] = (status == PRESENT) ? "presence" : "absence";
  char buf[256];
  serializeJson(doc, buf);

  if (mqttClient.publish(MQTT_TOPIC, buf)) {
    DBG_PRINTF("[MQTT] Published -> %s : %s\n", MQTT_TOPIC, buf);
  } else {
    DBG_PRINTF("[MQTT] Publish failed - state=%d\n", mqttClient.state());
    logMqttTlsError("[MQTT] Publish error");
  }
}

/*****************************************************************************************************
**                          SETUP
*****************************************************************************************************/
void setup() {
  Serial.begin(115200);

  loadNVSConfig();

  // Build all runtime topics
  snprintf(MQTT_TOPIC,        sizeof(MQTT_TOPIC),        "device/%s/sensor-data", SENSOR_ID);
  snprintf(OTA_COMMAND_TOPIC, sizeof(OTA_COMMAND_TOPIC), "device/%s/ota",         AUTH_TOKEN);
  snprintf(OTA_VER_TOPIC,     sizeof(OTA_VER_TOPIC),     "device/%s/version",     AUTH_TOKEN);
  DBG_PRINTF("[INIT] Topic: %s\n", MQTT_TOPIC);
  DBG_PRINTF("[INIT] OTA  : %s\n", OTA_COMMAND_TOPIC);

  // Check for pending OTA before initialising hardware — may restart device
  checkOTA();

  mmWave.begin(&mmwaveSerial);

  /* RGB LED */
  pixels.begin();
  pixels.clear();
  pixels.setBrightness(8);
  pixels.setPixelColor(0, pixels.Color(125, 125, 125));  // white-ish on boot
  pixels.show();

  /* BH1750 ambient light sensor */
  BH1750.begin(BH1750_TO_GROUND);
  BH1750.calibrateTiming();
  BH1750.start(BH1750_QUALITY_HIGH2, 254);

  /* mmWave radar */
  mmWave.setUserLog(0);

  if (mmWave.setInstallationHeight(height)) {
    DBG_PRINTF("[INIT] setInstallationHeight: %.2f\n", height);
  } else {
    DBG_PRINTLN("[INIT] setInstallationHeight failed");
  }
  if (mmWave.setThreshold(threshold)) {
    DBG_PRINTF("[INIT] setThreshold: %.2f\n", threshold);
  } else {
    DBG_PRINTLN("[INIT] setThreshold failed");
  }
  if (mmWave.setSensitivity(sensitivity)) {
    DBG_PRINTF("[INIT] setSensitivity: %d\n", sensitivity);
  } else {
    DBG_PRINTLN("[INIT] setSensitivity failed");
  }
  if (mmWave.getRadarParameters(height, threshold, sensitivity,
                                rect_XL, rect_XR, rect_ZF, rect_ZB)) {
    DBG_PRINTF("[INIT] Radar params — h:%.2f thr:%.2f sens:%d\n",
               height, threshold, sensitivity);
  }

  /* WiFi & MQTT — TLS to HiveMQ Cloud (port 8883) */
  connectWiFi();
  mqttSecureClient.setInsecure();
  mqttSecureClient.setTimeout(15);
  mqttSecureClient.setHandshakeTimeout(15);
  sslClient.setInsecure();               // No CA pinning — HiveMQ Cloud uses a trusted public CA
  sslClient.setBufferSizes(4096, 1024);
  // Note: sslClient.setTimeout, wifiClient.setTimeout, setSocketTimeout, setKeepAlive
  // are all set unconditionally inside connectMQTT() on every reconnect — matches reference.
  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  mqttClient.setBufferSize(2048);
  connectMQTT();
}

/*****************************************************************************************************
**                          LOOP
*****************************************************************************************************/
void loop() {
  /* maintain WiFi */
  if (WiFi.status() != WL_CONNECTED) connectWiFi();

  /* accept new Telnet client, drop old one if a new one arrives */
  if (telnetServer.hasClient()) {
    WiFiClient newClient = telnetServer.accept();
    if (newClient) {
      if (telnetClient && telnetClient.connected()) telnetClient.stop();
      telnetClient = newClient;
      DBG_PRINTLN("[Telnet] Client connected");
    }
  }
  /* clean up disconnected client */
  if (telnetClient && !telnetClient.connected()) {
    telnetClient.stop();
  }

  /* maintain MQTT — only when WiFi is up; prevents sslClient.stop() corrupting SSL state */
  if (WiFi.status() == WL_CONNECTED) {
    static bool mqttWasConnected = false;
    if (mqttClient.connected()) {
      mqttWasConnected = true;
    } else {
      if (mqttWasConnected) {
        DBG_PRINTF("[MQTT] Disconnected — state=%d\n", mqttClient.state());
        DBG_PRINTF("[MQTT] WiFi=%d RSSI=%d\n", WiFi.status(), WiFi.RSSI());
        logMqttTlsError("[MQTT] Disconnect detail");
        mqttWasConnected = false;
      }
      connectMQTT();
    }
    mqttClient.loop();
  }

  /* update mmWave status — 10 ms timeout to avoid starving the MQTT/TLS layer */
  if (mmWave.update(10)) {
    raw_human_valid = mmWave.getHuman(raw_human);
    raw_fall_valid  = mmWave.getFall(raw_fall);
    if (raw_human_valid) {
      if (raw_human) {
        lastPresenceMs = millis();
        status = PRESENT;
      } else if (status == PRESENT && (millis() - lastPresenceMs > PRESENCE_TIMEOUT_MS)) {
        status = ABSENT;
      }
    }
  }

  // Presence timeout: no 'human=1' for PRESENCE_TIMEOUT_MS → force ABSENT
  if (status == PRESENT && (millis() - lastPresenceMs > PRESENCE_TIMEOUT_MS)) {
    status = ABSENT;
    DBG_PRINTF("[TIMEOUT] Presence timeout: forcing ABSENT after %lu ms\n", PRESENCE_TIMEOUT_MS);
  }

  /* update LED and publish on state change */
  if (status != lastStatus) {
    pixels.setPixelColor(0, status == PRESENT
      ? pixels.Color(0, 255, 0)   // GREEN = present
      : pixels.Color(0, 0, 255)); // BLUE  = absent
    pixels.show();
    DBG_PRINTF("[STATE] Changed -> %s\n", status == PRESENT ? "presence" : "absence");
    publishSensorData();
    lastStatus = status;
  }

  /* update lux */
  if (BH1750.hasValue()) {
    lux = BH1750.getLux();
    BH1750.start(BH1750_QUALITY_HIGH2, 254);
  }

  /* periodic tuning summary every 60 s */
  unsigned long now = millis();
  if (now - lastPrint >= PRINT_INTERVAL) {
    lastPrint = now;
    DBG_PRINTF("[RAW]  human=%d(v%d) fall=%d(v%d)\n",
               (int)raw_human, (int)raw_human_valid,
               (int)raw_fall,  (int)raw_fall_valid);
    DBG_PRINTF("[TUNE] state=%-8s lux=%.1f\n",
               status == PRESENT ? "presence" : "absence", lux);
    DBG_PRINTF("[TUNE] height=%.2f  threshold=%.2f  sensitivity=%u\n",
               height, threshold, (unsigned)sensitivity);
    DBG_PRINTF("[TUNE] zone XL=%.2f XR=%.2f ZF=%.2f ZB=%.2f\n",
               rect_XL, rect_XR, rect_ZF, rect_ZB);
  }
}
