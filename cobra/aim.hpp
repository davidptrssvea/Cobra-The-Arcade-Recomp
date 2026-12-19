#pragma once
#include <atomic>
#include "rate.hpp"
#include "meter.hpp"
#include <cstdlib>
// The launcher sets the environment after process startup. Read it once,
// then share live visibility between the menu, desktop and emulated game.
inline std::atomic<bool>& cbrSightHidden() {
    static std::atomic<bool> hidden{[] {
        const char* p = std::getenv("CBR_HIDE_SIGHT");
        return p && p[0]=='1' && !p[1];
    }()};
    return hidden;
}
