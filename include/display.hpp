#pragma once

#include <spotify.hpp>

namespace Display {

void init();
void render(const Spotify::TrackInfo &track_info);

}  // namespace Display
