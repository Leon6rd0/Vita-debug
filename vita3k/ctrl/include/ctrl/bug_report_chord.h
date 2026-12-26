// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#pragma once

#include <ctrl/ctrl.h>

// One latch per input source, so two different pads cannot form a chord.
class BugReportChord {
    static constexpr uint32_t mask = SCE_CTRL_L3 | SCE_CTRL_R3;
    bool latched = false;

public:
    bool poll(uint32_t buttons) {
        if ((buttons & mask) == 0)
            latched = false;

        if (latched || (buttons & mask) != mask)
            return false;

        latched = true;
        return true;
    }

    // Guest reads may precede the next poll. Block the chord immediately,
    // then suppress its remaining button until both sticks are released.
    uint32_t filter(uint32_t buttons) const {
        return latched || (buttons & mask) == mask ? buttons & ~mask : buttons;
    }
};
