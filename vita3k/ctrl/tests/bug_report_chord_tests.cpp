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

#include <ctrl/bug_report_chord.h>

#include <cstdio>

int main() {
    constexpr uint32_t both = SCE_CTRL_L3 | SCE_CTRL_R3;
    BugReportChord pad, keyboard;
    int failures = 0;
    auto check = [&](bool pass, const char *name) {
        if (!pass) {
            std::fprintf(stderr, "FAILED: %s\n", name);
            ++failures;
        }
    };

    check(!pad.poll(0), "idle");
    check(!pad.poll(SCE_CTRL_L3) && !keyboard.poll(SCE_CTRL_R3), "no cross-device chord");
    check(pad.filter(SCE_CTRL_L3) == SCE_CTRL_L3, "ordinary L3");
    check(keyboard.filter(SCE_CTRL_R3) == SCE_CTRL_R3, "ordinary R3");
    check(pad.filter(both | SCE_CTRL_START) == SCE_CTRL_START, "guest read before host poll");
    check(pad.poll(both | SCE_CTRL_START), "start even with another button held");
    for (int i = 0; i < 180; i++)
        check(!pad.poll(both), "held chord");
    check(!pad.poll(SCE_CTRL_R3), "partial release");
    check(pad.filter(SCE_CTRL_R3 | SCE_CTRL_CROSS) == SCE_CTRL_CROSS, "suppress chord release");
    check(!pad.poll(both), "one stick pressed again");
    check(!pad.poll(SCE_CTRL_CROSS), "release both sticks");
    check(!pad.poll(SCE_CTRL_R3) && pad.poll(both), "stop with R3 pressed first");
    check(keyboard.poll(both), "independent keyboard latch");
    pad = {};
    check(pad.poll(both), "new session");

    return failures == 0 ? 0 : 1;
}
