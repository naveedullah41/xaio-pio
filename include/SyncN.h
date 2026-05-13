/********************************************************/
/*             Author   :   naveed                      */
/*             Date     :   02/04/2026                  */
/*             Version  :   V02                         */
/********************************************************/ 


#ifndef SYNCN_H
#define SYNCN_H

#include <WiFi.h>
#include <ESP_SSLClient.h>
#include <WiFiClient.h>
#include <EthernetClient.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include "provisioning.h"

const char* mqtt_server = "b65e11ec7e594a62acd48ad27ee4488f.s1.eu.hivemq.cloud";   // e.g. "abcd123456.s1.eu.hivemq.cloud"
const int   mqtt_port   = 8883;                 // secure TLS port
const char* mqtt_user   = "SyncN_MQTT_IOT"; // leave "" if anonymous
const char* mqtt_pass   = "wiwxaf-9ryjva-wohkaH"; // leave "" if anonymous

const char* willMsg       = "offline";
const char* birthMsg      = "online";

const char ca_cert[] PROGMEM = R"EOF(
-----BEGIN CERTIFICATE-----
MIIGJjCCBQ6gAwIBAgIQCiOos0cjLg1q+tMbrp6HKjANBgkqhkiG9w0BAQsFADA8
MQswCQYDVQQGEwJVUzEPMA0GA1UEChMGQW1hem9uMRwwGgYDVQQDExNBbWF6b24g
UlNBIDIwNDggTTAzMB4XDTI0MTIyMzAwMDAwMFoXDTI2MDEyMTIzNTk1OVowPDE6
MDgGA1UEAxMxZnJvbnRlbmQtYWxiLmNvbnNvbGUucG9ydGFsLmV1YzEuYXdzLmhp
dmVtcS5jbG91ZDCCASIwDQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEBAJH4MkUg
lawUR40zXcAFP4TUfs76M6hUDtStLulCxKN0b81eCCDIuvaC50iKO6ZxWV0jPCYb
L/eFW1f057wfluUb8VTiCFJoJHDOehuffP6TnoB08bTTMjcaXdvN25oZ8qTGgzdF
Lq9Czzqj7ucv1HuDnBD3HBFPxKQMsyiagdT27xgEfFTmBRm9MQYawjauM7R2ynrT
5RY6kb9rgXZRCmoBaWXSzC8CtUj8M0NP5RlRaN7Q368idEZTAgfHLmzgz+MCyr84
EVQXLNIUamx5YIUsNPXCw1dSiOsKfQqtjEHEgaPI1cM/kGfgpXhrOqJeddW6hlP+
nIwBIRQSR2Rqj0kCAwEAAaOCAyIwggMeMB8GA1UdIwQYMBaAFFXZGF/SHMwB4Vi0
vqvZVUIB1y4CMB0GA1UdDgQWBBRv0ACR7w2x7k3ebsKB8xu2I1fVnjBSBgNVHREE
SzBJgjFmcm9udGVuZC1hbGIuY29uc29sZS5wb3J0YWwuZXVjMS5hd3MuaGl2ZW1x
LmNsb3VkghRjb25zb2xlLmhpdmVtcS5jbG91ZDATBgNVHSAEDDAKMAgGBmeBDAEC
ATAOBgNVHQ8BAf8EBAMCBaAwHQYDVR0lBBYwFAYIKwYBBQUHAwEGCCsGAQUFBwMC
MDsGA1UdHwQ0MDIwMKAuoCyGKmh0dHA6Ly9jcmwucjJtMDMuYW1hem9udHJ1c3Qu
Y29tL3IybTAzLmNybDB1BggrBgEFBQcBAQRpMGcwLQYIKwYBBQUHMAGGIWh0dHA6
Ly9vY3NwLnIybTAzLmFtYXpvbnRydXN0LmNvbTA2BggrBgEFBQcwAoYqaHR0cDov
L2NydC5yMm0wMy5hbWF6b250cnVzdC5jb20vcjJtMDMuY2VyMAwGA1UdEwEB/wQC
MAAwggGABgorBgEEAdZ5AgQCBIIBcASCAWwBagB2AA5XlLzzrqk+MxssmQez95Df
m8I9cTIl3SGpJaxhxU4hAAABk/OyeLoAAAQDAEcwRQIhAOLJYoY64yHgGnQ1toXj
qqTL2gkywE8TQ2jgMSS3qUNEAiBQOkWuWt2xZEi/EOnRS6DOnPBIeZwYYNCLSxYM
B6w5FgB3AGQRxGykEuyniRyiAi4AvKtPKAfUHjUnq+r+1QPJfc3wAAABk/OyePAA
AAQDAEgwRgIhAKfRXJzYrbYPw6/LUEFdLdICauHFmfk17DEz2nVMo82MAiEAtlou
pT7WWJwZ4jtyy1eW3vUgU8xmkZtRQQjI/p+Vrq8AdwBJnJtp3h187Pw23s2HZKa4
W68Kh4AZ0VVS++nrKd34wwAAAZPzsnkFAAAEAwBIMEYCIQDhg/JLg5GEveFKgjqD
wYZX9hkBN78z3Etmvu5gzpuPCgIhAL3NCYt0Yg5Bzg0ahNKXSZD/OLGnWloLRUn3
GbPKbm6PMA0GCSqGSIb3DQEBCwUAA4IBAQBP+iCqEKAS+77fwixlL5HniOudmq8L
DHGKmV2Mo78uPNObhv66YuwGggGxL0wpqjjLa+XzIYxUhnfSPqslBrTUjPGut/jn
jPbuaaEMrYX+cI1gC/mPwkODjeqkrncHac+J4bsSUcCtP3OvWMvnwKLZxe0UN9Tu
jJyLKz9op6kHv4wxUlYJOQjqbOqQsYQ0671ZXagQCvcajQcPNx/yPhZm2GXaMKXM
lSDdY8eQAynspLk0WefVZpFuO5b3brsYGqr+c8Wrg43VLzYw62UVrWrVPWGFPj77
aVDisJzA/KKd3FcWbIPMaefKm5rX2hKvQaJYr/1JYr/K+Rko7F07Xr0E
-----END CERTIFICATE-----
)EOF";

#define SET_BIT(VAR,BIT)     VAR |= (1 <<  (BIT))
#define CLR_BIT(VAR,BIT)     VAR &= ~(1 << (BIT))
#define GET_BIT(VAR,BIT)     ((VAR >> BIT) &   1)
#define TOG_BIT(VAR,BIT)     VAR ^= (1 <<  (BIT))
// Runtime W5500 SPI pins and PCF default addresses — set by detectBoardVariant()
// Defined in main.cpp; macro aliases below keep all existing code unchanged.
extern uint8_t g_w5500_clk_pin;
extern uint8_t g_w5500_mosi_pin;
extern uint8_t g_w5500_miso_pin;
extern uint8_t g_w5500_cs_pin;
extern uint8_t g_w5500_rst_pin;
extern uint8_t g_w5500_int_pin;
extern uint8_t g_default_relay_addr;
extern uint8_t g_default_input_addr;
extern uint8_t g_rs485_tx_pin;
extern uint8_t g_rs485_rx_pin;
#define W5500_CLK_PIN  g_w5500_clk_pin
#define W5500_MOSI_PIN g_w5500_mosi_pin
#define W5500_MISO_PIN g_w5500_miso_pin
#define W5500_CS_PIN   g_w5500_cs_pin
#define W5500_RST_PIN  g_w5500_rst_pin
#define W5500_INT_PIN  g_w5500_int_pin
#define DEFAULT_PCF8575_RELAY_ADDRESS g_default_relay_addr
#define DEFAULT_PCF8575_INPUT_ADDRESS g_default_input_addr
#define RS485_TX_PIN   g_rs485_tx_pin
#define RS485_RX_PIN   g_rs485_rx_pin

inline void getSubTopic(uint8_t channel, char* buffer, size_t buflen) {
  const char* widgetId = getChannelWidgetId(channel);
  if (widgetId[0] == '\0') {
    buffer[0] = '\0';
    return;
  }
  snprintf(buffer, buflen, "device/%s/mqtt-toggle", widgetId);
}
inline void getPubTopic(uint8_t channel, char* buffer, size_t buflen) {
  const char* widgetId = getChannelWidgetId(channel);
  if (widgetId[0] == '\0') {
    buffer[0] = '\0';
    return;
  }
  snprintf(buffer, buflen, "devices/%s/mqtt-toggle", widgetId);
}

extern char lwt_topic[64];
extern char lwt_identity[64];
extern char ver_info_topic[80];
inline void updateLwtTopics() {
  snprintf(lwt_topic, sizeof(lwt_topic), "device/%s/status", deviceConfig.token);
  snprintf(lwt_identity, sizeof(lwt_identity), "device/%s/identity", deviceConfig.token);
  snprintf(ver_info_topic, sizeof(ver_info_topic), "device/%s/ver_info", deviceConfig.token);

}


#endif
