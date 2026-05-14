/*****************************************************************************************************
**  FILENAME      : config.h
**  VERSION       : 1.0
**  DATE          : 2026-03-02
**  DESCRIPTION   : Central configuration file for all constants, credentials, and settings
**                  Keep all configuration in one place for easy modification
*****************************************************************************************************/

#ifndef CONFIG_H
#define CONFIG_H

/*****************************************************************************************************
**                          DEBUG OPTIONS
*****************************************************************************************************/
// #define DEBUG_STACK_USAGE  // Enable to print stack usage every 30s (disable in production)
// #define DEBUG_VERBOSE      // Uncomment for extra debug output

/*****************************************************************************************************
**                          PIN DEFINITIONS
*****************************************************************************************************/
// Board variants — detected at runtime via I2C + W5500 SPI probe, saved to NVS
enum BoardType : uint8_t {
  BOARD_UNKNOWN = 0,
  BOARD_B4      = 1,  // B4/B4M:    PCF8574 @0x24 only,   SDA=8,  SCL=18, W5500 SPI-A (CLK=1)
  BOARD_B8_B16  = 2,  // B8/B8M/B16: PCF8575 @0x22+@0x24, SDA=8,  SCL=18, W5500 SPI-A (CLK=1)
  BOARD_B16M    = 3,  // B16M:       PCF8575 @0x25+@0x24, SDA=38, SCL=39, W5500 SPI-B (CLK=42)
  BOARD_F4_F8   = 4,  // F4/F8:     PCF @0x24 only,       SDA=8,  SCL=18, W5500 SPI-B (CLK=42)
  BOARD_F16     = 5,  // F16:        PCF8575 @0x25+@0x24, SDA=8,  SCL=18, W5500 SPI-B (CLK=42)
};

// Runtime I2C and W5500 pin configuration — set by detectBoardVariant() before hardware init
// Defined in main.cpp; used everywhere via the macros below.
extern uint8_t g_sda_pin;
extern uint8_t g_scl_pin;
#define SDA_PIN g_sda_pin
#define SCL_PIN g_scl_pin

#define GPIO_PIN_48 48
#define GPIO_PIN_47 47
#define GPIO_PIN_21 21
#define GPIO_PIN_15 15
#define GPIO_PIN_14 14
#define GPIO_PIN_13 13
#define GPIO_PIN_12 12
#define GPIO_PIN_40 40

#define OLED_ADDRESS 0x3C

/*****************************************************************************************************
**                          TEMPERATURE & HUMIDITY SENSOR CONFIGURATION
*****************************************************************************************************/
#define HUMIDITY_PIN GPIO_PIN_13
#define TEMP_PIN GPIO_PIN_14

static const float HUM_DIVIDER_RATIO = 1.0f;
static const float TEMP_DIVIDER_RATIO = 1.0f;
static const float TEMP_MIN_C = -40.0f;
static const float TEMP_MAX_C = 80.0f;
static const float V_MIN = 0.0f;
static const float V_MAX = 5.0f;

static const bool USE_2POINT_TEMP_CAL = false;
static const float CAL_T1_C = 21.0f;
static const float CAL_V1 = 2.50f;
static const float CAL_T2_C = 50.0f;
static const float CAL_V2 = 3.75f;

static const int SENSOR_SAMPLES = 24;
static const unsigned long SENSOR_SAMPLE_INTERVAL_MS = 2;
static const unsigned long SENSOR_READ_PERIOD_MS = 300000UL; // 5 minutes

/*****************************************************************************************************
**                          SENSOR & TELEMETRY CONFIGURATION
*****************************************************************************************************/
static const char DEFAULT_BOOTSTRAP_TOKEN[] = "979669c5-0e2f-4cf2-84b9-6f2140e4acea";

/*****************************************************************************************************
**                          NETWORK CONFIGURATION
*****************************************************************************************************/
// WiFi credentials
const char* ssid = "LAVUI_4G1";
const char* password = "Lavui@112";

// Ethernet MAC address (must be unique on your LAN)
byte mac[] = {0x02, 0x7C, 0x16, 0xAC, 0xB3, 0xEB};


// Channel count (runtime, set from NVS)
extern uint8_t ChCount;

// Firmware version — bump this before publishing a new .bin to trigger devices to update
#define FIRMWARE_VERSION    "3.0"
#define DEVICE_TYPE   "Controller"   // must match "type" field in OTA payload

// MQTT topic the device listens on for OTA commands.
// Publish:  {"version":"3.1","url":"https://example.com/firmware_3.1.bin"}
// Device will ignore the message if version == FIRMWARE_VERSION (already up to date).

// OTA topic is dynamic, built from token at runtime
extern char OTA_COMMAND_TOPIC[80];
extern char PROVISIONING_TOPIC[96];

// Background ArduinoOTA service for PlatformIO uploads.
// Keep this disabled when versioned HTTP OTA is the only desired update path.
#define ENABLE_ARDUINO_OTA_SERVICE 0
/*****************************************************************************************************
**  NVS CONFIG — single source of truth for all persisted values
**  Load once at boot via loadNVSConfig(), then read/write via the cfg struct.
**  Never call Preferences directly outside of loadNVSConfig() and saveNVSConfig().
*****************************************************************************************************/

// --- Device Provisioning (token, widget IDs) ---
#define MAX_WIDGETS 16
#define WIDGET_ID_LENGTH 33
#define DEVICE_WIDGET_SLOT_COUNT 8

enum ProvisionedDeviceSlot : uint8_t {
  DEVICE_WIDGET_DOOR_SENSOR = 0,
  DEVICE_WIDGET_MOTION_SENSOR,
  DEVICE_WIDGET_SMOKE_SENSOR,
  DEVICE_WIDGET_GAS_SENSOR,
  DEVICE_WIDGET_SENSOR,
  DEVICE_WIDGET_WATER_PUMP,
  DEVICE_WIDGET_GARAGE_OPENER,
  DEVICE_WIDGET_DOOR_LOCK
};

struct DeviceConfig {
  char token[65];
  char channelWidgetIds[MAX_WIDGETS][WIDGET_ID_LENGTH];
  char deviceWidgetIds[DEVICE_WIDGET_SLOT_COUNT][WIDGET_ID_LENGTH];
};
extern DeviceConfig deviceConfig;
extern const char* const DEVICE_WIDGET_KEYS[DEVICE_WIDGET_SLOT_COUNT];

// --- OTA/NVS config (unchanged) ---
struct NVSConfig {
  char oldOTA    [16];
  char latestOTA [16];
  char otaUrl    [256];
  char otaType   [32];
};
extern NVSConfig cfg;

// --- NVS helpers ---
void saveDeviceConfigToNVS();
void loadDeviceConfigFromNVS();
void resetDeviceConfigToDefaults();
void clearProvisionedWidgetIds();
void clearProvisionedDeviceIds();
bool hasTokenConfigured();
bool hasChannelWidgetId(uint8_t channel);
uint8_t countProvisionedChannelWidgetIds();
bool hasAnyProvisionedWidgetIds();
const char* getChannelWidgetId(uint8_t channel);
const char* getDeviceWidgetId(ProvisionedDeviceSlot slot);
void updateOtaTopic();
void updateProvisioningTopic();
/*****************************************************************************************************
**                          FREERTOS TIMING CONSTANTS (OPTIMIZED)
*****************************************************************************************************/
// Input/Button timing
const unsigned long DEBOUNCE_MS = 30UL;              // Button debounce delay
const unsigned long INPUT_POLL_INTERVAL_MS = 5;     // Poll buttons every 5ms (like ref code)

// Network timing
const unsigned long NETWORK_CHECK_INTERVAL = 5000UL;      // Check network status every 5s (when connected)
const unsigned long NETWORK_DISCOVERY_SLEEP = 30000UL;    // Sleep 30s when no network
const unsigned long NETWORK_SCAN_TIMEOUT_MS = 10000UL;    // WiFi scan timeout 10s

// MQTT timing
const unsigned long MQTT_RECONNECT_INTERVAL = 3000UL;     // Retry MQTT every 3s
const unsigned long PING_INTERVAL = 20000UL;              // Keep-alive ping every 20s

// Display timing
const unsigned long DISPLAY_UPDATE_INTERVAL = 2000UL;     // Update display every 2s

// WiFi connection attempt timing
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 10000UL;    // Wait max 10s for WiFi connection

/*****************************************************************************************************
**                          HARDWARE INITIALIZATION TIMINGS (OPTIMIZED)
*****************************************************************************************************/
// W5500 Ethernet reset timing
const unsigned long W5500_RESET_LOW_MS = 100UL;     // Hold reset LOW for 100ms (optimized from 200ms)
const unsigned long W5500_RESET_HIGH_MS = 200UL;    // Hold reset HIGH for 200ms (optimized from 300ms)
const unsigned long W5500_INIT_DELAY_MS = 300UL;    // Wait after init (optimized from 500ms)

/*****************************************************************************************************
**                          TASK STACK SIZES (FreeRTOS)
**                          Note: TLS/SSL operations require larger stacks for cipher buffers
*****************************************************************************************************/
const unsigned short BUTTON_TASK_STACK = 3072;      // Button handler
const unsigned short MQTT_TASK_STACK = 8192;        // MQTT client (TLS + JSON parsing needs large stack)
const unsigned short NETWORK_TASK_STACK = 6144;     // Network discovery (WiFi scan + DHCP)
const unsigned short PING_TASK_STACK = 3072;        // Ping sender (MQTT publish)
const unsigned short SENSOR_TASK_STACK = 3072;      // Sensor reading
const unsigned short DISPLAY_TASK_STACK = 2048;     // Display update
const unsigned short OTA_TASK_STACK = 8192;         // OTA updates (HTTPS OTA needs TLS + download buffers)

/*****************************************************************************************************
**                          TASK PRIORITIES (FreeRTOS)
*****************************************************************************************************/
const unsigned char BUTTON_PRIORITY = 22;           // Highest - always responsive
const unsigned char MQTT_PRIORITY = 18;             // Network I/O critical
const unsigned char PING_PRIORITY = 17;             // Keep-alive
const unsigned char NETWORK_PRIORITY = 14;          // Network discovery
const unsigned char SENSOR_PRIORITY = 13;           // Continuous sampling
const unsigned char DISPLAY_PRIORITY = 12;          // Visual feedback
const unsigned char OTA_PRIORITY = 11;              // Firmware updates (lowest app priority)

/*****************************************************************************************************
**                          QUEUE/SEMAPHORE SIZES
*****************************************************************************************************/
const unsigned char STATE_CHANGE_QUEUE_SIZE = 10;   // Button events queue
const unsigned char SENSOR_DATA_QUEUE_SIZE = 5;     // Sensor readings queue

#endif // CONFIG_H
