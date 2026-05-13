#ifndef OTA_ROLLBACK_H
#define OTA_ROLLBACK_H

#include <Arduino.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>

// NVS-based OTA rollback manager.
// Does NOT require CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE in the bootloader.
// Uses a NVS "pending" flag set just before the OTA restart, and
// esp_ota_set_boot_partition() to switch slots on rollback.
class OtaRollbackManager {
 public:
  static const unsigned long DEFAULT_HEALTH_TIMEOUT_MS = 600000UL;
  static const uint8_t       MAX_PENDING_VERIFY_BOOTS  = 5;

  explicit OtaRollbackManager(unsigned long timeoutMs = DEFAULT_HEALTH_TIMEOUT_MS)
      : timeoutMs_(timeoutMs) {}

  // --- NVS helpers (all under "rollback" namespace) ---
  uint8_t loadBootCounter() {
    Preferences prefs;
    prefs.begin("rollback", false);
    uint8_t n = prefs.getUChar("count", 0);
    prefs.end();
    return n;
  }
  void saveBootCounter(uint8_t n) {
    Preferences prefs;
    prefs.begin("rollback", false);
    prefs.putUChar("count", n);
    prefs.end();
  }
  void clearBootCounter() {
    Preferences prefs;
    prefs.begin("rollback", false);
    prefs.remove("count");
    prefs.end();
  }
  void clearOtaPending() {
    Preferences prefs;
    prefs.begin("rollback", false);
    prefs.remove("pending");
    prefs.end();
  }

  // Call this in checkOTA() immediately before ESP.restart() after a successful
  // OTA download. Writes the NVS "pending" flag so the next boot activates the
  // health check. Works without CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE.
  void setOtaPending() {
    Preferences prefs;
    prefs.begin("rollback", false);
    prefs.putBool("pending", true);
    prefs.putUChar("count", 0);  // Reset boot counter for new OTA cycle
    prefs.end();
    Serial.println("[ROLLBACK] OTA pending flag set — health check will start on next boot");
  }

  // Called from setup() early — reads the NVS pending flag instead of relying
  // on the bootloader partition state (PENDING_VERIFY).
  void detectPendingVerify() {
    Preferences prefs;
    prefs.begin("rollback", false);
    bool pending = prefs.getBool("pending", false);
    prefs.end();

    if (pending) {
      pendingVerify_ = true;
      firmwareValid_ = false;
      healthStartMs_ = millis();

      bootCounter_ = loadBootCounter() + 1;
      saveBootCounter(bootCounter_);
      Serial.printf("[ROLLBACK] Post-OTA boot — attempt %u/%u, must prove healthy within %lus\n",
                    bootCounter_, MAX_PENDING_VERIFY_BOOTS, timeoutMs_ / 1000UL);

      if (bootCounter_ >= MAX_PENDING_VERIFY_BOOTS) {
        Serial.println("\n[ROLLBACK] ============================================");
        Serial.printf("[ROLLBACK] Boot loop — %u reboots without health pass\n", bootCounter_);
        Serial.println("[ROLLBACK] Reverting to previous firmware partition");
        Serial.println("[ROLLBACK] ============================================\n");
        clearBootCounter();
        clearOtaPending();
        delay(500);
        performRollback();
      }
    } else {
      Serial.println("[ROLLBACK] No pending OTA — no health check needed");
      if (loadBootCounter() != 0) {
        Serial.println("[ROLLBACK] Stale boot counter — clearing");
        clearBootCounter();
      }
    }
  }

  void onSetupComplete() {
    if (pendingVerify_ && !firmwareValid_) {
      healthStartMs_ = millis();  // Reset timer to after hardware init
    }
  }

  void onMqttConnected(bool ackPending) {
    if (pendingVerify_ && !ackPending && !firmwareValid_) {
      markFirmwareHealthy("mqtt-connected");
    }
  }

  void onAckPublished() {
    markFirmwareHealthy("ack-published");
  }

  void checkRollbackTimeout() {
    if (!pendingVerify_ || firmwareValid_) return;
    if (millis() - healthStartMs_ < timeoutMs_) return;

    Serial.println("\n[ROLLBACK] ============================================");
    Serial.printf("[ROLLBACK] Health check FAILED after %lus\n", timeoutMs_ / 1000UL);
    Serial.println("[ROLLBACK] Reverting to previous firmware partition");
    Serial.println("[ROLLBACK] ============================================\n");
    clearBootCounter();
    clearOtaPending();
    delay(500);
    performRollback();
  }

  bool isPendingVerify() const { return pendingVerify_; }
  bool isFirmwareValid() const { return firmwareValid_; }

 private:
  void markFirmwareHealthy(const char* reason) {
    if (!pendingVerify_ || firmwareValid_) return;
    firmwareValid_ = true;
    pendingVerify_ = false;
    clearBootCounter();
    clearOtaPending();
    // Best-effort: also call the hardware mark if bootloader supports it (no-op if not)
    esp_ota_mark_app_valid_cancel_rollback();
    Serial.printf("[ROLLBACK] Firmware confirmed healthy via %s after %lus\n",
                  reason, (millis() - healthStartMs_) / 1000UL);
  }

  // Switch otadata to the other OTA slot and restart.
  // Works without CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE.
  void performRollback() {
    const esp_partition_t* current = esp_ota_get_running_partition();
    if (current) {
      esp_partition_subtype_t rollbackSubtype =
          (current->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0)
          ? ESP_PARTITION_SUBTYPE_APP_OTA_1
          : ESP_PARTITION_SUBTYPE_APP_OTA_0;
      const esp_partition_t* rollbackPart = esp_partition_find_first(
          ESP_PARTITION_TYPE_APP, rollbackSubtype, NULL);
      if (rollbackPart) {
        Serial.printf("[ROLLBACK] Switching boot to %s @0x%08lx\n",
                      rollbackPart->label, (unsigned long)rollbackPart->address);
        esp_err_t err = esp_ota_set_boot_partition(rollbackPart);
        if (err != ESP_OK) {
          Serial.printf("[ROLLBACK] set_boot_partition error 0x%x — plain restart\n", err);
        }
      } else {
        Serial.println("[ROLLBACK] Rollback partition not found — plain restart");
      }
    } else {
      Serial.println("[ROLLBACK] Current partition unknown — plain restart");
    }
    ESP.restart();
  }

  unsigned long timeoutMs_ = DEFAULT_HEALTH_TIMEOUT_MS;
  bool pendingVerify_ = false;
  bool firmwareValid_ = false;
  unsigned long healthStartMs_ = 0;
  uint8_t bootCounter_ = 0;
};

#endif