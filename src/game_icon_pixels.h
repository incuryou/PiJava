#pragma once
#include <array>
#include <cstdint>
#include <memory>
namespace game_icons {
constexpr int side=40;
// Immutable RGBA thumbnail, byte order identical to the host CPU framebuffer.
// Transparent padding contains no background, so selection colors show through.
struct Icon { std::array<uint32_t,side*side> pixels{}; };
using Ptr=std::shared_ptr<const Icon>;
}
