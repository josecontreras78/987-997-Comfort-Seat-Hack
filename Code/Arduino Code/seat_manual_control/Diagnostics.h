#pragma once
#include <cstdio>
#include <cstring>

// Bench build. Define SEAT_DIAGNOSTICS=0 for a build without USB commands.
#ifndef SEAT_DIAGNOSTICS
#define SEAT_DIAGNOSTICS 1
#endif

struct Metrics {
  uint32_t attempted, queued, rejected, successAlerts, received;
  uint32_t busOff, recoveryAttempts, recovered, maxLateMs;
};

static Metrics metrics = {};
static bool txEnabled = true;
static const char *initError = nullptr;

#if SEAT_DIAGNOSTICS
class Diagnostics {
  char line[32] = {};
  size_t used = 0;
  bool invalid = false;
  char output[512] = {};
  size_t sent = 0, length = 0;
  uint32_t previous = 0;
  uint64_t uptime = 0;
  twai_status_info_t baseline = {};

  template<typename... Args>
  void reply(const char *format, Args... args) {
    int n = snprintf(output, sizeof(output), format, args...);
    if (n < 0 || size_t(n) >= sizeof(output)) {
      strcpy(output, "ERR output overflow\n");
    }
    sent = 0;
    length = strlen(output);
  }

  static const char *nameOf(const twai_status_info_t &s) {
    switch (s.state) {
      case TWAI_STATE_RUNNING: return "RUNNING";
      case TWAI_STATE_STOPPED: return "STOPPED";
      case TWAI_STATE_BUS_OFF: return "BUS_OFF";
      case TWAI_STATE_RECOVERING: return "RECOVERING";
      default: return "UNKNOWN";
    }
  }

  void reply(const char *message) {
    reply("%s", message);
  }

  void command() {
    if (invalid) {
      reply("ERR invalid line\n");
    } else if (!strcmp(line, "help")) {
      reply("help status can stats uptime version config resetstats health\n");
    } else if (!strcmp(line, "version")) {
      reply("seat-control 0.2.0-dev built %s %s\n", __DATE__, __TIME__);
    } else if (!strcmp(line, "uptime")) {
      reply("uptime_ms=%llu\n", (unsigned long long)uptime);
    } else if (!strcmp(line, "config")) {
      reply("mode=SEAT_CONTROL bitrate=100000 tx_gpio=%d rx_gpio=%d "
            "0x165_ms=%lu 0x325_ms=%lu\n", int(TX_GPIO_NUM), int(RX_GPIO_NUM),
            (unsigned long)txItems[0].period_ms, (unsigned long)txItems[1].period_ms);
    } else if (!strcmp(line, "can") || !strcmp(line, "health") ||
               !strcmp(line, "status") || !strcmp(line, "stats") ||
               !strcmp(line, "resetstats")) {
      inspect();
    } else {
      reply("ERR unknown command; try help\n");
    }
  }

  void inspect() {
    twai_status_info_t s = {};
    if (initError) {
      reply("INIT_FAILED %s\n", initError);
      return;
    }
    if (twai_get_status_info(&s) != ESP_OK) {
      reply("ERR status unavailable\n");
      return;
    }
    const char *stateName = nameOf(s);
    if (!strcmp(line, "resetstats")) {
      baseline = s;
      metrics = {};
      reply("OK statistics reset\n");
    } else if (!strcmp(line, "stats")) {
      reply("tx_attempted=%u tx_queued=%u enqueue_failed=%u tx_success_alerts=%u "
            "tx_failed=%u rx_received=%u rx_missed=%u rx_overrun=%u bus_errors=%u "
            "bus_off=%u recovery_attempts=%u recovered=%u max_late_ms=%u\n",
            metrics.attempted, metrics.queued, metrics.rejected, metrics.successAlerts,
            unsigned(s.tx_failed_count - baseline.tx_failed_count), metrics.received,
            unsigned(s.rx_missed_count - baseline.rx_missed_count),
            unsigned(s.rx_overrun_count - baseline.rx_overrun_count),
            unsigned(s.bus_error_count - baseline.bus_error_count),
            metrics.busOff, metrics.recoveryAttempts, metrics.recovered, metrics.maxLateMs);
    } else if (!strcmp(line, "can")) {
      reply("state=%s tec=%u rec=%u tx_pending=%u rx_pending=%u bus_errors_total=%u\n",
            stateName, unsigned(s.tx_error_counter), unsigned(s.rx_error_counter),
            unsigned(s.msgs_to_tx), unsigned(s.msgs_to_rx), unsigned(s.bus_error_count));
    } else {
      const char *health = "FAULT";
      if (txEnabled && s.state == TWAI_STATE_RUNNING) {
        health = (s.tx_error_counter || s.rx_error_counter) ? "WARN" : "OK";
      }
      reply("controller=%s state=%s scheduler=%s uptime_ms=%llu heap_bytes=%u mode=SEAT_CONTROL\n",
            health, stateName, txEnabled ? "ACTIVE" : "PAUSED",
            (unsigned long long)uptime, unsigned(ESP.getFreeHeap()));
    }
  }

public:
  void begin() {
    Serial.begin(115200);
    Serial.setTxTimeoutMs(0);
  }

  // Only this class writes Serial. Never request more than the advertised space.
  void poll() {
    uint32_t now = millis();
    uptime += uint32_t(now - previous);
    previous = now;
    if (!Serial) {
      used = length = sent = 0;
      invalid = false;
      return;
    }
    for (int i = 0; i < 32 && sent == length && Serial.available() > 0; ++i) {
      int c = Serial.read();
      if (c < 0) {
        break;
      }
      if (c == '\r' || c == '\n') {
        if (used || invalid) {
          line[used] = 0;
          command();
          used = 0;
          invalid = false;
        }
      } else if (c < 32 || c > 126 || used >= sizeof(line) - 1) {
        invalid = true;
      } else {
        line[used++] = char(c);
      }
    }
    if (sent < length) {
      int space = Serial.availableForWrite();
      if (space > 0) {
        size_t chunk = space > 64 ? 64 : size_t(space);
        if (chunk > length - sent) {
          chunk = length - sent;
        }
        sent += Serial.write((const uint8_t *)output + sent, chunk);
      }
    }
  }

  void summarize(uint32_t errors) {
    if (Serial && sent == length && !used && !invalid) {
      reply("[TWAI] TX enqueue errors: %u\n", errors);
    }
  }
};
static Diagnostics diagnostics;
#endif
