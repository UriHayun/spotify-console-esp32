#include "display.hpp"
#include "bidi.hpp"
#include "fonts/binaryttf.h"
#include "net.hpp"
#include "spotify.hpp"

#include <HTTPClient.h>
// clang-format off
#include <TFT_eSPI.h>
#include <OpenFontRender.h>
// clang-format on
#include <TJpg_Decoder.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using Spotify::TrackInfo;

namespace {

TFT_eSPI tft;

OpenFontRender font_render;
bool is_font_loaded = false;

constexpr std::chrono::seconds ALBUM_COVER_DOWNLOAD_TIMEOUT_SECS{5};

struct Rectangle {
    // Coordinates on display
    const int x;
    const int y;

    // Size
    const int w;
    const int h;

    constexpr Rectangle padded(int padding_pct) const {
        const int padding = (std::min(w, h) * padding_pct) / 100;
        return {x + padding, y + padding, w - 2 * padding, h - 2 * padding};
    }
};

// TJpg_Decoder calls this for each decoded block
bool draw_jpg_block(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *bmp) {
    if (y >= tft.height()) {
        return false;
    }
    tft.pushImage(x, y, w, h, bmp);
    return true;
}

// Formats seconds as "m:ss"
std::string format_mins_secs(unsigned long total_secs) {
    const unsigned long mins = total_secs / 60;
    const unsigned long secs = total_secs % 60;

    if (secs < 10) {
        return std::to_string(mins) + ":0" + std::to_string(secs);
    }

    return std::to_string(mins) + ':' + std::to_string(secs);
}

// Shortens text (track metadata) to fit inside the screen - appends "..." until it fits in
// max_width pixels using OpenFontRender's text measurement
String fit_text(String text, std::int16_t max_width) {
    if (font_render.getTextWidth("%s", text.c_str()) <= max_width) {
        return text;
    }

    while (
        text.length() > 0 && font_render.getTextWidth("%s", (text + "...").c_str()) > max_width) {
        std::size_t last = text.length() - 1;

        // Move backwards over UTF-8 continuation bytes
        while (last > 0 && (static_cast<uint8_t>(text[last]) & 0xC0) == 0x80) {
            last--;
        }

        text.remove(last);
    }

    return text + "...";
}

struct RenderCache {
    String title, artists, album_cover_url;
    unsigned long progress_secs = std::numeric_limits<unsigned long>::max(),
                  duration_secs = std::numeric_limits<unsigned long>::max();
    bool idle_shown = false;
    std::optional<bool> is_playing_shown = std::nullopt;
};

RenderCache render_cache;

void invalidate_caches() {
    render_cache.title = "";
    render_cache.artists = "";
    render_cache.album_cover_url = "";
    render_cache.progress_secs = std::numeric_limits<unsigned long>::max();
    render_cache.duration_secs = std::numeric_limits<unsigned long>::max();
    render_cache.is_playing_shown.reset();
}

}  // namespace

namespace Display::Render {

namespace {

void progress_bar(unsigned long progress_ms, unsigned long duration_ms) {
    // Avoid division by 0 (undefined behavior)
    // Intentionally not "duration_ms <= 0", because duration_ms is unsigned long
    if (duration_ms == 0) {
        return;
    }

    constexpr Rectangle outline{10, 120, 300, 20};
    constexpr Rectangle progress_bar_padded = outline.padded(10);  // Padding in %

    // Draw rectangled-shaped outline
    tft.drawRect(outline.x, outline.y, outline.w, outline.h, TFT_NAVY);

    const int filled_w = std::clamp<int>(
        static_cast<int>(static_cast<float>(progress_ms) / duration_ms * progress_bar_padded.w),
        0,
        progress_bar_padded.w);

    // Fill up progress bar progress out of duration
    tft.fillRect(progress_bar_padded.x,
        progress_bar_padded.y,
        filled_w,
        progress_bar_padded.h,
        TFT_DARKCYAN);

    // Clear out remaining progress bar space (if any)
    // to prevent flashing of unstyled content (FOUC)
    tft.fillRect(progress_bar_padded.x + filled_w,
        progress_bar_padded.y,
        progress_bar_padded.w - filled_w,
        progress_bar_padded.h,
        TFT_BLACK);
}

void time_label(unsigned long progress_ms, unsigned long duration_ms) {
    constexpr Rectangle label_area{10, 146, 270, 16};

    auto &cache = render_cache;

    const unsigned long progress_secs = progress_ms / 1000;
    const unsigned long duration_secs = duration_ms / 1000;

    // Redraw only when the displayed text would change
    if (progress_secs == cache.progress_secs && duration_secs == cache.duration_secs) {
        return;
    }

    const std::string label_txt =
        format_mins_secs(progress_secs) + '/' + format_mins_secs(duration_secs);

    // Clear the whole area: the text width changes
    tft.fillRect(label_area.x, label_area.y, label_area.w, label_area.h, TFT_BLACK);

    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.setTextSize(2);
    tft.setCursor(label_area.x, label_area.y);
    tft.print(label_txt.c_str());

    cache.progress_secs = progress_secs;
    cache.duration_secs = duration_secs;
}

void album_cover(const String &url) {
    constexpr Rectangle outline{10, 10, 66, 66};
    constexpr Rectangle img{outline.x + 1, outline.y + 1, outline.w - 2, outline.h - 2};

    tft.drawRect(outline.x, outline.y, outline.w, outline.h, TFT_DARKGREY);

    auto &cache = render_cache;

    if (url.isEmpty()) {
        tft.fillRect(img.x, img.y, img.w, img.h, TFT_BLACK);
        cache.album_cover_url = "";
        return;
    }

    if (url == cache.album_cover_url) {
        return;
    }

    WiFiClientSecure client;
    Net::configure_tls(client);

    HTTPClient http;
    if (!http.begin(client, url)) {
        return;
    }

    if (http.GET() != HTTP_CODE_OK) {
        tft.fillRect(img.x, img.y, img.w, img.h, TFT_BLACK);
        cache.album_cover_url = "";
        http.end();
        return;
    }

    const int len = http.getSize();
    if (len <= 0) {
        tft.fillRect(img.x, img.y, img.w, img.h, TFT_BLACK);
        cache.album_cover_url = "";
        http.end();
        return;
    }

    std::vector<uint8_t> jpg_buff(static_cast<std::size_t>(len));
    WiFiClient *stream = http.getStreamPtr();

    std::size_t bytes_read = 0;

    const auto start_time_ms = std::chrono::steady_clock::now();

    while (http.connected() && bytes_read < jpg_buff.size() &&
           std::chrono::steady_clock::now() - start_time_ms < ALBUM_COVER_DOWNLOAD_TIMEOUT_SECS) {
        const int avail = stream->available();
        if (avail <= 0) {
            delay(1);
            continue;
        }

        const std::size_t to_read =
            std::min(static_cast<std::size_t>(avail), jpg_buff.size() - bytes_read);
        bytes_read += stream->readBytes(jpg_buff.data() + bytes_read, to_read);
        delay(1);
    }

    http.end();

    if (bytes_read != jpg_buff.size()) {
        tft.fillRect(img.x, img.y, img.w, img.h, TFT_BLACK);
        cache.album_cover_url = "";
        return;
    }

    TJpgDec.drawJpg(img.x, img.y, jpg_buff.data(), jpg_buff.size());
    cache.album_cover_url = url;
}

constexpr int ICON_X = 298, ICON_Y = 154, ICON_R = 8;  // (290-306, 146-162)
constexpr int GLYPH_H = ICON_R / 2;

void state_outline() {
    tft.drawCircle(ICON_X, ICON_Y, ICON_R, TFT_WHITE);
    tft.fillCircle(ICON_X, ICON_Y, ICON_R - 1, TFT_BLACK);
}

void sideways_v(int x_base, int x_tip) {
    tft.drawLine(x_base, ICON_Y - GLYPH_H, x_tip, ICON_Y, TFT_WHITE);
    tft.drawLine(x_tip, ICON_Y, x_base, ICON_Y + GLYPH_H, TFT_WHITE);
}

void idle() {
    if (render_cache.idle_shown) {
        return;
    }

    constexpr Rectangle label_position{160, 85, 0, 0};  // Screen center (320x170)

    tft.fillScreen(TFT_NAVY);

    tft.setTextColor(TFT_WHITE, TFT_NAVY);
    tft.setTextSize(2);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("Nothing's playing", label_position.x, label_position.y);

    // Restore default for the other functions
    tft.setTextDatum(TL_DATUM);

    invalidate_caches();
    render_cache.idle_shown = true;
}

void metadata(const String &title, const String &artists) {
    constexpr Rectangle rect_area{86, 10, 224, 66};

    auto &cache = render_cache;

    if (!is_font_loaded) {
        return;
    }

    if (title == cache.title && artists == cache.artists) {
        return;
    }

    // Clear previous text inside this Rect only when song changes -
    // prevent flashing of unstyled content (FOUC)
    tft.fillRect(rect_area.x, rect_area.y, rect_area.w, rect_area.h, TFT_BLACK);

    // Draw track metadata
    font_render.setFontSize(16);
    font_render.setFontColor(TFT_WHITE, TFT_BLACK);
    font_render.drawString(
        Bidi::str_to_visual(fit_text(title, rect_area.w)).c_str(), rect_area.x, rect_area.y + 6);

    // Artist names
    font_render.setFontSize(12);
    font_render.setFontColor(TFT_LIGHTGREY, TFT_BLACK);
    font_render.drawString(
        Bidi::str_to_visual(fit_text(artists, rect_area.w)).c_str(), rect_area.x, rect_area.y + 34);

    cache.title = title;
    cache.artists = artists;
}

void all(const TrackInfo &track_info) {
    auto &cache = render_cache;

    // Wipe out non-playing display before rendering the track
    if (cache.idle_shown) {
        tft.fillScreen(TFT_BLACK);
        cache.idle_shown = false;
    }

    Render::metadata(track_info.title, track_info.artists);
    Render::album_cover(track_info.album_cover_url);
    Render::progress_bar(track_info.progress_ms, track_info.duration_ms);
    Render::time_label(track_info.progress_ms, track_info.duration_ms);

    if (!cache.is_playing_shown) {
        Render::state_outline();
    }
    if (cache.is_playing_shown != track_info.is_playing) {
        Render::update_state(track_info.is_playing);
    }
}

}  // namespace

void update_state(bool is_playing) {
    tft.fillCircle(ICON_X, ICON_Y, ICON_R - 1, TFT_BLACK);

    if (is_playing) {  // (||)
        tft.fillRect(ICON_X - 3, ICON_Y - GLYPH_H, 2, GLYPH_H * 2 + 1, TFT_WHITE);
        tft.fillRect(ICON_X + 1, ICON_Y - GLYPH_H, 2, GLYPH_H * 2 + 1, TFT_WHITE);
    } else {  // (<>)
        sideways_v(ICON_X - 1, ICON_X - 1 - GLYPH_H);
        sideways_v(ICON_X + 1, ICON_X + 1 + GLYPH_H);
    }

    render_cache.is_playing_shown = is_playing;
}

}  // namespace Display::Render

namespace Display {

void init() {
    tft.begin();
    tft.setRotation(1);  // Landscape (320x170)
    TJpgDec.setSwapBytes(true);
    TJpgDec.setCallback(draw_jpg_block);
    tft.fillScreen(TFT_BLACK);

    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(2);
    tft.setCursor(10, 10);

    if (font_render.loadFont(binaryttf, sizeof(binaryttf)) == 0) {
        font_render.setDrawer(tft);
        is_font_loaded = true;
    } else {
        Serial.println("OpenFontRender initialization failed");
    }

    tft.println("Initializing display...");
}

void render(const TrackInfo &track_info) {
    if (!track_info.success || track_info.title.isEmpty()) {
        Render::idle();
        return;
    }

    Render::all(track_info);
}

}  // namespace Display
