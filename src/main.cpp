/*****************************************************************************************************
**  FILENAME      : main.cpp
**  PLATFORM      : XIAO ESP32C6 (SEEED MR60FDA2 mmWave Fall Detection Kit)
**  DESCRIPTION   : Sensor device — mmWave presence / fall detection + ambient light.
**                  Publishes sensor state to HiveMQ MQTT broker every 10 seconds.
**                  Topic  : device/<sensor_id>/sensor-data
**                  LED    : BLUE = absent | GREEN = present | RED = fall detected
*****************************************************************************************************/
#include <Arduino.h>
#include <Adafruit_NeoPixel.h>
#include <hp_BH1750.h>
#include "Seeed_Arduino_mmWave.h"
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

#ifdef ESP32
#  include <HardwareSerial.h>
HardwareSerial mmwaveSerial(0);
#else
#  define mmwaveSerial Serial1
#endif

/****** WiFi credentials — update before flashing ******/
const char* WIFI_SSID = "LAVUI_4G";
const char* WIFI_PASS = "Lavui@112";

/****** HiveMQ public broker ******/
const char* MQTT_BROKER = "broker.hivemq.com";
const int   MQTT_PORT   = 1883;

/****** Device credentials ******/
const char* AUTH_TOKEN = "e6ac2326-5660-4d23-92fb-68107142496e";
const char* SENSOR_ID  = "6a0448837a7f06ff5b02721b";
// Built at runtime: device/<sensor_id>/sensor-data
char MQTT_TOPIC[80];

/****** Intervals ******/
const unsigned long PRINT_INTERVAL   = 10000;  // Serial print  every 10 s
const unsigned long PUBLISH_INTERVAL = 10000;  // MQTT publish  every 10 s
const unsigned long RECONNECT_DELAY  =  5000;  // Retry gap

/****** Instances ******/
hp_BH1750         BH1750;
SEEED_MR60FDA2    mmWave;
Adafruit_NeoPixel pixels = Adafruit_NeoPixel(1, D1, NEO_GRB + NEO_KHZ800);
WiFiClient        wifiClient;
PubSubClient      mqttClient(wifiClient);

/****** State ******/
uint32_t sensitivity = 15;
float    height = 2.8, threshold = 1.0;
float    rect_XL, rect_XR, rect_ZF, rect_ZB;

typedef enum { ABSENT, PRESENT } PRESENCE_STATE;
PRESENCE_STATE status     = ABSENT;
PRESENCE_STATE lastStatus = ABSENT;

float         lux         = 100.0f;
unsigned long lastPrint   = 0;
unsigned long lastPublish = 0;
unsigned long lastReconnectAttempt = 0;

/*****************************************************************************************************
**  WiFi helpers
*****************************************************************************************************/
static void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  Serial.printf("[WiFi] Connecting to %s ", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 15000UL) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[WiFi] Connected — IP: %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("[WiFi] Connection failed — will retry");
  }
}

/*****************************************************************************************************
**  MQTT helpers
*****************************************************************************************************/
static void connectMQTT() {
  if (mqttClient.connected()) return;
  unsigned long now = millis();
  if (now - lastReconnectAttempt < RECONNECT_DELAY) return;
  lastReconnectAttempt = now;

  // Unique client ID derived from chip MAC
  char clientId[32];
  snprintf(clientId, sizeof(clientId), "xiao-%08lX", (unsigned long)ESP.getEfuseMac());

  Serial.printf("[MQTT] Connecting to %s:%d as %s ...\n", MQTT_BROKER, MQTT_PORT, clientId);
  if (mqttClient.connect(clientId)) {
    Serial.println("[MQTT] Connected");
  } else {
    Serial.printf("[MQTT] Failed — state=%d, retry in %lus\n",
                  mqttClient.state(), RECONNECT_DELAY / 1000);
  }
}

static void publishSensorData() {
  if (!mqttClient.connected()) return;

  const char* stateStr = (status == PRESENT) ? "presence" : "absence";

  StaticJsonDocument<256> doc;
  doc["widget_id"]    = SENSOR_ID;
  JsonObject attr     = doc.createNestedObject("attributes");
  attr["state"]       = stateStr;

  char buf[256];
  serializeJson(doc, buf);

  if (mqttClient.publish(MQTT_TOPIC, buf)) {
    Serial.printf("[MQTT] Published → %s : %s\n", MQTT_TOPIC, buf);
  } else {
    Serial.println("[MQTT] Publish failed");
  }
}

/*****************************************************************************************************
**  Setup
*****************************************************************************************************/
void setup() {
  Serial.begin(115200);

  // Build MQTT topic once: device/<sensor_id>/sensor-data
  snprintf(MQTT_TOPIC, sizeof(MQTT_TOPIC), "device/%s/sensor-data", SENSOR_ID);
  Serial.printf("[INIT] Topic: %s\n", MQTT_TOPIC);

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
    Serial.printf("[INIT] setInstallationHeight: %.2f\n", height);
  } else {
    Serial.println("[INIT] setInstallationHeight failed");
  }
  if (mmWave.setThreshold(threshold)) {
    Serial.printf("[INIT] setThreshold: %.2f\n", threshold);
  } else {
    Serial.println("[INIT] setThreshold failed");
  }
  if (mmWave.setSensitivity(sensitivity)) {
    Serial.printf("[INIT] setSensitivity: %d\n", sensitivity);
  } else {
    Serial.println("[INIT] setSensitivity failed");
  }
  if (mmWave.getRadarParameters(height, threshold, sensitivity,
                                rect_XL, rect_XR, rect_ZF, rect_ZB)) {
    Serial.printf("[INIT] Radar params — h:%.2f thr:%.2f sens:%d\n",
                  height, threshold, sensitivity);
  }

  /* WiFi & MQTT */
  connectWiFi();
  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  mqttClient.setBufferSize(512);
  connectMQTT();
}

/*****************************************************************************************************
**  Loop
*****************************************************************************************************/
void loop() {
  /* maintain WiFi */
  if (WiFi.status() != WL_CONNECTED) connectWiFi();

  /* maintain MQTT */
  if (!mqttClient.connected()) connectMQTT();
  mqttClient.loop();

  /* update mmWave status — human presence only */
  if (mmWave.update(100)) {
    bool is_human = false;
    if (mmWave.getHuman(is_human)) {
      status = is_human ? PRESENT : ABSENT;
    }
  }

  /* update LED on state change */
  if (status != lastStatus) {
    if (status == PRESENT) {
      pixels.setPixelColor(0, pixels.Color(0, 255, 0));   // GREEN = present
    } else {
      pixels.setPixelColor(0, pixels.Color(0, 0, 255));   // BLUE  = absent
    }
    pixels.show();
    lastStatus = status;
  }

  /* update lux */
  if (BH1750.hasValue()) {
    lux = BH1750.getLux();
    BH1750.start(BH1750_QUALITY_HIGH2, 254);
  }

  unsigned long now = millis();

  /* Serial print every 10 s */
  if (now - lastPrint >= PRINT_INTERVAL) {
    lastPrint = now;
    Serial.printf("LUX: %.1f\t", lux);
    Serial.println(status == PRESENT ? "STATE: presence" : "STATE: absence");
  }

  /* MQTT publish every 10 s */
  if (now - lastPublish >= PUBLISH_INTERVAL) {
    lastPublish = now;
    publishSensorData();
  }
}
