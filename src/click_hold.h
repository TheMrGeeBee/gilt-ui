#pragma once

#include <string>
#include <utility>

namespace giltui {

// A click in the Esc menu acts when the mouse button is released, as in the game's own menu. If "Continue" closed
// the menu while the button is still down, the game would take that button for an attack.
class ClickHold {
public:
    static constexpr int kUpFrames = 2; // the game gets a frame of its own to see the release

    bool held() const { return held_; }
    void cancel() { held_ = false; }

    // The mouse button went down on a menu button. A later click replaces an earlier one.
    void click(int index, std::string path) {
        held_ = true;
        index_ = index;
        path_ = std::move(path);
        up_frames_ = 0;
    }

    int index() const { return index_; }
    const std::string& path() const { return path_; }

    // At every painted frame; `down`: the mouse button is down now. True once: the click is to act now.
    bool frame(bool down) {
        if (!held_) return false;
        up_frames_ = down ? 0 : up_frames_ + 1;
        if (up_frames_ < kUpFrames) return false;
        held_ = false;
        return true;
    }

private:
    bool held_ = false;
    int index_ = -1;
    int up_frames_ = 0;
    std::string path_;
};

} // namespace giltui
