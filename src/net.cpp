#include "net.hpp"

#include <WiFi.h>
#include <esp_sntp.h>

#include <atomic>
#include <chrono>
#include <thread>

namespace {

constexpr char NTP_SERVER[] = "pool.ntp.org";
constexpr std::chrono::milliseconds NTP_SYNC_TIMEOUT_MS{20'000};
std::atomic<bool> is_ntp_synced{false};

}  // namespace

namespace Net {

// Solves Unix Epoch default time problem by syncing the time with NTP,
// in order to validate TLS certificates for HTTPS requests (prevents 1970 clock default
// error)
bool sync_device_ntp() {
    using namespace std::chrono;
    using namespace std::chrono_literals;

    // Cannot resume if not connected to Wi-Fi
    if (WiFi.status() != WL_CONNECTED) {
        return false;
    }

    is_ntp_synced.store(false, std::memory_order_relaxed);
    esp_sntp_set_time_sync_notification_cb([](struct timeval *) {
        is_ntp_synced.store(true, std::memory_order_release);
        Serial.println("SNTP time synchronized via callback");
    });

    if (!esp_sntp_enabled()) {
        esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
        esp_sntp_setservername(0, NTP_SERVER);
        esp_sntp_init();
    } else {
        esp_sntp_restart();  // Already running - force a fresh request
    }

    const auto start = steady_clock::now();
    Serial.print("Waiting for NTP time sync: ");

    while (!is_ntp_synced.load(std::memory_order_acquire)) {
        if (steady_clock::now() - start >= NTP_SYNC_TIMEOUT_MS) {
            Serial.println();
            return false;
        }
        Serial.print('.');
        std::this_thread::sleep_for(500ms);
    }

    return true;
}

bool configure_tls(WiFiClientSecure &client) {
    if (WiFi.status() != WL_CONNECTED) {
        return false;  // No point in configuring TLS with no network
    }

    // client.setCACert(ROOT_CA);
    client.setInsecure();

    client.setHandshakeTimeout(10);
    client.setTimeout(10);

    return true;
}

}  // namespace Net
