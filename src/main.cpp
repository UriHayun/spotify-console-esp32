#include "buttons.hpp"
#include "display.hpp"
#include "net.hpp"
#include "spotify.hpp"
#include "wifi.hpp"

#include <Arduino.h>
#include <WiFi.h>

#include <cstdint>

namespace {

Spotify::TrackInfo curr_track_info;

// Speed at which data is sent over a serial communication cable (bps)
constexpr unsigned long MONITOR_BAUD_RATE_BPS = 115'200;

std::uint32_t refetch_at_ms = 0;
constexpr unsigned long SERIAL_WAIT_TIMEOUT_MS = 3000, SPOTIFY_REFETCH_DELAY_MS = 400;

}  // namespace

void setup() {
    Serial.begin(MONITOR_BAUD_RATE_BPS);

    const std::uint32_t wait_start_ms = millis();
    while (!Serial && millis() - wait_start_ms < SERIAL_WAIT_TIMEOUT_MS) {
        delay(10);
    }

    Serial.println("System initialized. Start Spotify visualizer...");

    Display::init();
    Wifi::init();
    Buttons::init();

    // Sync clock via NTP so TLS certificate validation succeeds
    // (prevent 1970 Unix Epoch default time problem)
    if (Net::sync_device_ntp()) {
        Serial.println("Time synchronized successfully!");
    } else {
        Serial.println("NTP time sync failed. TLS certificate validation might fail");
    }

    // Explicitly cache current track info for loop()
    curr_track_info = Spotify::fetch_curr_track_info();

    Display::render(curr_track_info);
}

void loop() {
    // Continuously update currently playing track if connected to WiFi
    if (WiFi.status() == WL_CONNECTED) {
        const bool local_is_playing = curr_track_info.is_playing;
        Spotify::update_curr_track_info(curr_track_info);

        if (refetch_at_ms != 0) {
            curr_track_info.is_playing = local_is_playing;
        }
        Display::render(curr_track_info);
    }

    switch (Buttons::poll_action()) {
    case Buttons::Action::PrevTapped:
        if (Spotify::skip_prev())
            refetch_at_ms = millis() + SPOTIFY_REFETCH_DELAY_MS;

        break;

    case Buttons::Action::NextTapped:
        if (Spotify::skip_next())
            refetch_at_ms = millis() + SPOTIFY_REFETCH_DELAY_MS;

        break;

    case Buttons::Action::PlayPauseRequested: {
        if (!curr_track_info.success || curr_track_info.title.isEmpty()) {
            break;
        }

        if (curr_track_info.is_playing ? Spotify::pause_playback() : Spotify::play_playback()) {
            curr_track_info.is_playing = !curr_track_info.is_playing;

            // Flip icon immediately instead of waiting for next Spotify poll
            Display::Render::update_state(curr_track_info.is_playing);

            refetch_at_ms = millis() + SPOTIFY_REFETCH_DELAY_MS;
        }

        break;
    }

    case Buttons::Action::None:
        break;
    }

    if (refetch_at_ms != 0 && static_cast<std::int32_t>(millis() - refetch_at_ms) >= 0) {
        refetch_at_ms = 0;

        const Spotify::TrackInfo fresh = Spotify::fetch_curr_track_info();
        if (fresh.success) {
            curr_track_info = fresh;
        }
    }

    delay(10);
}
