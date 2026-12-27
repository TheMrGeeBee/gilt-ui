#pragma once
#include <cstddef>

// The game's own lockpicking / hacking bar (client.dll's CProgBar), which GiltUI has BLSE hide.
//
// BLSE hides a HUD part by switching it off and later switches it on again, also when the game has ended it in the
// meantime. The bar is then on without a state. Its Paint fills in a text only for some states, so it
// draws whatever lies on the stack, and the game's word wrap never ends on some of that: a black screen for good
// at the next level change.
namespace giltui {

constexpr std::size_t kOffProgAlpha = 0x178;   // float
constexpr std::size_t kOffProgActive = 0x17C;  // bytes: on, fading in, fading out
constexpr std::size_t kOffProgFlags = 0x1B4;   // byte, from the server
constexpr unsigned kProgOn = 0x01;             // the game keeps "on" equal to this
constexpr unsigned kProgTextStates = 0x04 | 0x20 | 0x80; // lock, explosive, zombies: Paint has a text for these only

inline bool progress_bar_may_paint(bool on, unsigned flags) {
    if ((flags & kProgTextStates) == 0) return false;
    return !on || (flags & kProgOn) != 0; // on, but ended by the game: switched on from outside
}

} // namespace giltui
