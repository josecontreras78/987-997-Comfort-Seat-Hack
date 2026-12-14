/* =======================================================================
  Arduino Nano ESP32-S3 — Minimal TWAI (CAN) periodic TX with Recovery
  - Bitrate: 100 kbit/s
  - Pins:    D9 → GPIO18 (RX),  D10 → GPIO21 (TX)
  - Frames:
      ID 0x165  DLC=1  data: 02                   period: 60.0 s  offset: 0 ms
      ID 0x325  DLC=8  data: 00 00 00 00 00 00 00 00  period: 100 ms  offset: 100 ms
  ======================================================================= */
#include <Arduino.h>
#include "driver/twai.h"
#include "esp_wifi.h"
#include "esp_bt.h"
#include "WiFi.h"
/* ---- Pins (Nano ESP32-S3 board mapping) ----------------------------- */
#define RX_GPIO_NUM GPIO_NUM_18   // D9
#define TX_GPIO_NUM GPIO_NUM_21   // D10
/* ---- Optional: shut down Wi-Fi/Bluetooth to reduce interference ----- */
static void disableWiFiAndBT() {
  WiFi.disconnect(true); WiFi.mode(WIFI_OFF);
  esp_wifi_stop();       esp_wifi_deinit();
  if (esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED) {
    esp_bt_controller_disable();
  }
  if (esp_bt_controller_get_status() != ESP_BT_CONTROLLER_STATUS_IDLE) {
    esp_bt_controller_deinit();
  }
  btStop();
}
/* ---- Frame schedule -------------------------------------------------- */
struct TxItem {
  twai_message_t msg;
  uint32_t       period_ms;
  uint32_t       next_due_ms;   // absolute (millis) time of next send
};
/* Two frames mirroring your RasPi setup */
TxItem txItems[2];
static void prepareFrames() {
  // ID 0x165, "02", every 60.0s, offset 0 ms
  memset(&txItems[0].msg, 0, sizeof(twai_message_t));
  txItems[0].msg.identifier        = 0x165;
  txItems[0].msg.data_length_code  = 1;
  txItems[0].msg.data[0]           = 0x02;
  txItems[0].period_ms             = 60000UL;
  // ID 0x325, 8x00, every 100ms, offset 100 ms
  memset(&txItems[1].msg, 0, sizeof(twai_message_t));
  txItems[1].msg.identifier        = 0x325;
  txItems[1].msg.data_length_code  = 8;
  for (int i = 0; i < 8; ++i) txItems[1].msg.data[i] = 0x00;
  txItems[1].period_ms             = 100UL;
}
#include "Diagnostics.h"
static bool recoveringBus = false;
/* ---- TWAI helpers ---------------------------------------------------- */
static bool startTWAI() {
  twai_general_config_t g =
      TWAI_GENERAL_CONFIG_DEFAULT(TX_GPIO_NUM, RX_GPIO_NUM, TWAI_MODE_NORMAL);
#if SEAT_DIAGNOSTICS
  g.alerts_enabled = TWAI_ALERT_TX_SUCCESS;
#endif
  twai_timing_config_t  t = TWAI_TIMING_CONFIG_100KBITS();
  twai_filter_config_t  f = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  if (twai_driver_install(&g, &t, &f) != ESP_OK) {
    initError = "install";
    return false;
  }
  if (twai_start() != ESP_OK) {
    initError = "start";
    twai_driver_uninstall();
    return false;
  }
  return true;
}
// Recovery is asynchronous. The driver transitions BUS_OFF -> RECOVERING
// -> STOPPED. Restart only after STOPPED, keeping the installed driver.
static bool checkBus() {
  twai_status_info_t status = {};
  if (twai_get_status_info(&status) != ESP_OK) {
    return false;
  }
  switch (status.state) {
    case TWAI_STATE_RUNNING:
      return true;
    case TWAI_STATE_BUS_OFF:
      if (!recoveringBus) {
        ++metrics.busOff;
        recoveringBus = true;
      }
      ++metrics.recoveryAttempts;
      twai_initiate_recovery();
      return false;
    case TWAI_STATE_RECOVERING:
      return false;
    case TWAI_STATE_STOPPED:
      if (twai_start() != ESP_OK) {
        return false;
      }
      if (recoveringBus) {
        ++metrics.recovered;
        recoveringBus = false;
      }
      return true;
    default:
      return false;
  }
}
/* ============================ setup ================================== */
void setup() {
#if SEAT_DIAGNOSTICS
  diagnostics.begin();
#endif
  delay(50);
  prepareFrames();
  disableWiFiAndBT();
  if (!startTWAI()) {
    return;
  }
  const uint32_t now = millis();
  // Apply initial offsets: item0 = 0 ms, item1 = 100 ms
  txItems[0].next_due_ms = now + 0UL;
  txItems[1].next_due_ms = now + 100UL;
}
/* ============================ loop =================================== */
void loop() {
  const uint32_t now = millis();
  if (initError) {
#if SEAT_DIAGNOSTICS
    diagnostics.poll();
#endif
    delay(1);
    return;
  }

  static uint32_t lastCheck = 0;
  static uint32_t enqueueErrors = 0;
  if (now - lastCheck >= 1000UL) {
    lastCheck = now;
    if (enqueueErrors) {
#if SEAT_DIAGNOSTICS
      diagnostics.summarize(enqueueErrors);
#endif
      enqueueErrors = 0;
    }
    txEnabled = checkBus();
  }

  // Attempt sends when due
  for (int i = 0; txEnabled && i < 2; ++i) {
    // handle signed wrap-safe comparison
    if ((int32_t)(now - txItems[i].next_due_ms) >= 0) {
      ++metrics.attempted;
      const uint32_t late = millis() - txItems[i].next_due_ms;
      if (late > metrics.maxLateMs) {
        metrics.maxLateMs = late;
      }
      if (twai_transmit(&txItems[i].msg, pdMS_TO_TICKS(10)) == ESP_OK) {
        ++metrics.queued;
        // Keep exact cadence: advance by integer multiples of period if we're behind
        do {
          txItems[i].next_due_ms += txItems[i].period_ms;
        } while ((int32_t)(now - txItems[i].next_due_ms) >= 0);
      } else {
        ++metrics.rejected;
        // Count failed queue submissions, not on-wire delivery failures.
        // Check immediately on the first error, then only at the health tick.
        if (++enqueueErrors == 1) {
          txEnabled = checkBus();
        }
        txItems[i].next_due_ms = now + 5;
        if (!txEnabled) {
          break;
        }
      }
    }
  }
#if SEAT_DIAGNOSTICS
  // Service diagnostics after scheduled work, even while TX is suspended.
  uint32_t alerts = 0;
  if (twai_read_alerts(&alerts, 0) == ESP_OK && (alerts & TWAI_ALERT_TX_SUCCESS)) {
    ++metrics.successAlerts;
  }
  twai_message_t rx = {};
  for (int i = 0; i < 8; ++i) {
    if (twai_receive(&rx, 0) != ESP_OK) {
      break;
    }
    ++metrics.received;
  }
  diagnostics.poll();
#endif
  delay(1);
}
