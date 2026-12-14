// Compile the production sketch with a simulated clock, serial port and TWAI driver.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>

#define CHECK(expr) do { \
  if (!(expr)) { \
    std::fprintf(stderr, "%s:%d failed: %s\n", __FILE__, __LINE__, #expr); \
    std::exit(1); \
  } \
} while (false)

uint32_t nowMs;
uint32_t millis() { return nowMs; }
void delay(unsigned long ms) { nowMs += ms; }
struct {
  std::string input, output;
  int space = 64;
  bool connected = true;
  operator bool() const { return connected; }
  void begin(int baud) { CHECK(baud == 115200); }
  void setTxTimeoutMs(int ms) { CHECK(ms == 0); }
  int available() { return input.size(); }
  int read() {
    int c = input.at(0);
    input.erase(0, 1);
    return c;
  }
  int availableForWrite() { return space; }
  size_t write(const uint8_t *data, size_t n) {
    CHECK(connected && n > 0 && n <= 64 && n <= size_t(space));
    n = n > 23 ? 23 : n; // Simulate partial writes.
    output.append((const char *)data, n);
    return n;
  }
} Serial;
struct { unsigned getFreeHeap() { return 12345; } } ESP;
enum { WIFI_OFF, ESP_BT_CONTROLLER_STATUS_IDLE, ESP_BT_CONTROLLER_STATUS_ENABLED };
struct {
  void disconnect(bool) {}
  void mode(int) {}
} WiFi;
void esp_wifi_stop() {}
void esp_wifi_deinit() {}
int esp_bt_controller_get_status() { return ESP_BT_CONTROLLER_STATUS_IDLE; }
void esp_bt_controller_disable() {}
void esp_bt_controller_deinit() {}
void btStop() {}

enum { ESP_OK = 0, GPIO_NUM_18 = 18, GPIO_NUM_21 = 21, TWAI_MODE_NORMAL };
enum State { TWAI_STATE_STOPPED, TWAI_STATE_RUNNING, TWAI_STATE_BUS_OFF, TWAI_STATE_RECOVERING };
struct twai_status_info_t { State state;
  uint32_t tx_error_counter, rx_error_counter, msgs_to_tx, msgs_to_rx;
  uint32_t tx_failed_count, rx_missed_count, rx_overrun_count, bus_error_count; };
struct twai_message_t {
  uint32_t flags, identifier;
  uint8_t data_length_code, data[8];
};
struct twai_general_config_t { int tx, rx, mode, alerts_enabled; };
#define TWAI_GENERAL_CONFIG_DEFAULT(tx, rx, mode) {tx, rx, mode, 0}
using twai_timing_config_t = int;
using twai_filter_config_t = int;
#define TWAI_TIMING_CONFIG_100KBITS() 100000
#define TWAI_FILTER_CONFIG_ACCEPT_ALL() 0
#define pdMS_TO_TICKS(ms) (ms)

twai_status_info_t counters = {};
enum { TWAI_ALERT_TX_SUCCESS = 2 };
unsigned pending, alerts;
int twai_read_alerts(uint32_t *a, int timeout) {
  CHECK(!timeout);
  *a = alerts;
  alerts = 0;
  return ESP_OK;
}
int twai_receive(twai_message_t *, int timeout) {
  CHECK(!timeout);
  if (!pending) {
    return 1;
  }
  --pending;
  return ESP_OK;
}
State state = TWAI_STATE_STOPPED;
int installs, starts, uninstalls, checks, recoveries;
bool failInstall, failStart, failStatus, failRecovery, failTx;
std::vector<twai_message_t> attempts;
int twai_driver_install(twai_general_config_t* g, twai_timing_config_t* t, twai_filter_config_t*) {
  CHECK(g->tx == 21 && g->rx == 18 && g->mode == TWAI_MODE_NORMAL && *t == 100000);
  ++installs;
  return failInstall;
}
int twai_driver_uninstall() {
  ++uninstalls;
  return ESP_OK;
}
int twai_start() {
  CHECK(state == TWAI_STATE_STOPPED);
  ++starts;
  if (!failStart) {
    state = TWAI_STATE_RUNNING;
  }
  return failStart;
}
int twai_get_status_info(twai_status_info_t* s) {
  ++checks;
  if (!failStatus) {
    *s = counters;
    s->state = state;
  }
  return failStatus;
}
int twai_initiate_recovery() {
  CHECK(state == TWAI_STATE_BUS_OFF);
  ++recoveries;
  if (!failRecovery) {
    state = TWAI_STATE_RECOVERING;
  }
  return failRecovery;
}
int twai_transmit(const twai_message_t* msg, int timeout) {
  CHECK(timeout == pdMS_TO_TICKS(10));
  attempts.push_back(*msg);
  return failTx || state != TWAI_STATE_RUNNING;
}

#include "../Code/Arduino Code/seat_manual_control/seat_manual_control.ino"

uint32_t epoch;
void boot() {
  setup();
  epoch = millis();
}
void tick(uint32_t elapsed) {
  nowMs = epoch + elapsed;
  loop();
}
void frames() {
  boot();
  tick(0);
  CHECK(attempts.size() == 1);
  const auto wake = attempts[0];
  CHECK(wake.identifier == 0x165 && wake.flags == 0);
  CHECK(wake.data_length_code == 1 && wake.data[0] == 2);
  tick(99);
  CHECK(attempts.size() == 1);
  tick(100);
  CHECK(attempts.size() == 2);
  const auto periodic = attempts[1];
  CHECK(periodic.identifier == 0x325 && periodic.flags == 0);
  CHECK(periodic.data_length_code == 8);
  for (auto byte : periodic.data) {
    CHECK(byte == 0);
  }
}
void cadence() {
  boot();
  for (uint32_t ms = 0; ms <= 60000; ++ms) {
    const auto before = attempts.size();
    tick(ms);
    const bool wake = ms % 60000 == 0;
    const bool periodic = ms > 0 && ms % 100 == 0;
    CHECK(attempts.size() == before + wake + periodic);
    if (wake) {
      CHECK(attempts[before].identifier == 0x165);
    }
    if (periodic) {
      CHECK(attempts.back().identifier == 0x325);
    }
  }
}
void rollover() {
  nowMs = UINT32_MAX - 120;
  cadence();
}
void late() {
  boot();
  tick(0);
  tick(457);
  tick(458);
  tick(499);
  CHECK(attempts.size() == 2);
  tick(500);
  CHECK(attempts.size() == 3);
}
void startupFailure() {
  boot();
  Serial.input = "status\n";
  tick(0);
  tick(2000);
  CHECK(installs == 1 && attempts.empty());
  CHECK(starts == !failInstall && uninstalls == !failInstall);
  CHECK(Serial.output == (failInstall ? "INIT_FAILED install\n" : "INIT_FAILED start\n"));
}
void statusFailure() {
  boot();
  failStatus = true;
  tick(1000);
  tick(1999);
  CHECK(attempts.empty() && starts == 1 && checks == 1);
  failStatus = false;
  tick(2000);
  CHECK(attempts.size() == 2 && recoveries == 0);
}
void busOff() {
  boot();
  state = TWAI_STATE_BUS_OFF;
  tick(100); // Both IDs due, first failure must suppress the second.
  CHECK(recoveries == 1 && attempts.size() == 1);
  tick(1000);
  tick(1999);
  CHECK(attempts.size() == 1 && starts == 1 && recoveries == 1);
  state = TWAI_STATE_STOPPED;
  tick(2000);
  CHECK(metrics.busOff == 1 && metrics.recovered == 1);
  CHECK(starts == 2 && attempts.size() == 3);
  CHECK(installs == 1 && uninstalls == 0);
}
void recoveryRetry() {
  boot();
  state = TWAI_STATE_BUS_OFF;
  failRecovery = true;
  tick(1000);
  tick(1999);
  CHECK(recoveries == 1 && attempts.empty());
  failRecovery = false;
  tick(2000);
  CHECK(metrics.busOff == 1 && metrics.recoveryAttempts == 2);
  CHECK(recoveries == 2 && state == TWAI_STATE_RECOVERING && attempts.empty());
}
void restartRetry() {
  boot();
  state = TWAI_STATE_STOPPED;
  failStart = true;
  tick(1000);
  tick(1999);
  CHECK(attempts.empty() && starts == 2);
  failStart = false;
  tick(2000);
  CHECK(starts == 3 && attempts.size() == 2);
}
void enqueueFailure() {
  boot();
  failTx = true;
  tick(0);
  tick(4);
  CHECK(attempts.size() == 1);
  tick(5);
  CHECK(attempts.size() == 2 && checks == 1 && Serial.output.empty());
  failTx = false;
  tick(10);
  CHECK(attempts.size() == 3 && attempts.back().identifier == 0x165);
  tick(1000);
  tick(2000);
  tick(2001);
  CHECK(Serial.output == "[TWAI] TX enqueue errors: 2\n" && recoveries == 0);
  CHECK(metrics.attempted == metrics.queued + 2 && metrics.rejected == 2);
}
void silentBusOff() {
  boot();
  state = TWAI_STATE_BUS_OFF;
  tick(1000);
  CHECK(attempts.empty() && recoveries == 1);
}
void ask(const std::string &request, const std::string &expected) {
  Serial.output.clear();
  Serial.input = request + "\r\n";
  for (int i = 0; i < 40; ++i) {
    loop();
  }
  CHECK(Serial.input.empty());
  CHECK(Serial.output.find(expected) != std::string::npos);
  CHECK(Serial.output.back() == '\n');
}
void commands() {
  boot();
  ask("help", "help status can stats uptime version config resetstats health");
  ask("status", "controller=OK state=RUNNING");
  ask("can", "tec=0 rec=0");
  ask("config", "bitrate=100000 tx_gpio=21 rx_gpio=18 0x165_ms=60000 0x325_ms=100");
  ask("version", "0.2.0-dev built");
  ask("uptime", "uptime_ms=250");
  counters.tx_error_counter = 3;
  ask("health", "controller=WARN");
  CHECK(attempts.size() == 3 && starts == 1 && recoveries == 0);
}
void statistics() {
  boot();
  pending = 10;
  tick(0);
  CHECK(pending == 2 && metrics.successAlerts == 0);
  alerts = TWAI_ALERT_TX_SUCCESS;
  counters.tx_failed_count = 4;
  counters.rx_missed_count = 5;
  counters.rx_overrun_count = 6;
  counters.bus_error_count = 7;
  tick(109);
  ask("stats", "tx_attempted=2 tx_queued=2 enqueue_failed=0 tx_success_alerts=1 "
      "tx_failed=4 rx_received=10 rx_missed=5 rx_overrun=6 bus_errors=7");
  CHECK(Serial.output.find("max_late_ms=9") != std::string::npos);
  ask("resetstats", "OK statistics reset");
  ++counters.rx_missed_count;
  ask("stats", "tx_failed=0 rx_received=0 rx_missed=1 rx_overrun=0 bus_errors=0");
  CHECK(attempts.size() == 3 && starts == 1);
}
void badInput() {
  boot();
  ask("send", "ERR unknown");
  ask(std::string(64, 'x') + "resetstats", "ERR invalid");
  ask(std::string("resetstats\0", 11), "ERR invalid");
  ask("health", "controller=OK");
  CHECK(metrics.attempted == 2);
}
void backpressure() {
  boot();
  Serial.space = 0;
  Serial.input = "stats\n" + std::string(5000, 'x');
  for (int i = 0; i <= 500; ++i) {
    tick(i);
  }
  CHECK(Serial.output.empty() && attempts.size() == 6);
  Serial.space = 1;
  for (int i = 501; i <= 1000; ++i) {
    tick(i);
  }
  CHECK(Serial.output.find("max_late_ms=0\n") != std::string::npos);
  CHECK(attempts.size() == 11);
}
void offline() {
  Serial.connected = false;
  cadence();
}
void consoleFault() {
  boot();
  state = TWAI_STATE_BUS_OFF;
  tick(1000);
  ask("status", "controller=FAULT state=RECOVERING");
  failStatus = true;
  ask("resetstats", "ERR status unavailable");
  CHECK(metrics.busOff == 1 && attempts.empty() && recoveries == 1);
}

int main(int argc, char** argv) {
  const struct { const char* name; void (*run)(); } cases[] = {
    {"commands", commands}, {"statistics", statistics}, {"bad_input", badInput},
    {"backpressure", backpressure}, {"offline", offline}, {"console_fault", consoleFault},
    {"frames", frames}, {"cadence", cadence}, {"rollover", rollover}, {"late", late},
    {"install_failure", [] { failInstall = true; startupFailure(); }},
    {"start_failure", [] { failStart = true; startupFailure(); }},
    {"status_failure", statusFailure}, {"bus_off", busOff},
    {"recovery_retry", recoveryRetry}, {"restart_retry", restartRetry},
    {"enqueue_failure", enqueueFailure}, {"silent_bus_off", silentBusOff}
  };
  CHECK(argc == 2);
  for (const auto& test : cases) {
    if (std::strcmp(argv[1], "--list") == 0) {
      std::puts(test.name);
      continue;
    }
    if (std::strcmp(argv[1], test.name) == 0) {
      test.run();
      return 0;
    }
  }
  return std::strcmp(argv[1], "--list") == 0 ? 0 : 2;
}
