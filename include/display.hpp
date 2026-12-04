#pragma once

#include <spotify.hpp>

namespace Display {

void init();
void render(const Spotify::TrackInfo &track_info);

}  // namespace Display

namespace Display::Render {

void update_state(bool is_playing);

} // namespace Display::Render
