#pragma once
#include <cstdint>
#include <vector>

namespace j2me_audio {
inline constexpr int SavedPrefetched = 300;
struct SavedEvent { uint64_t at = 0; uint32_t order = 0, tempo = 0; uint8_t status = 0, a = 0, b = 0; };
struct SavedPlayer {
    int handle = 0, state = SavedPrefetched, volume = 100, loops = 1, remaining = 1;
    uint64_t frame = 0; bool midi = false; uint32_t pcmRate = 0; int pcmChannels = 0;
    std::vector<int16_t> pcm; std::vector<SavedEvent> events;
};
} // namespace j2me_audio
