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

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace bug_report {

enum class State {
    idle,
    recording,
    saved,
    error
};

struct Status {
    State state = State::idle;
    uint64_t elapsed_seconds = 0;
    std::string filename;
};

// Only keep recent context while a title is running.
void begin_session(const std::filesystem::path &directory, std::string title_id, std::string details);
void end_session();
void toggle();
Status status();

bool wants_log(bool info_or_above);
void append(std::string_view line, bool urgent, bool info_or_above);
void sample_display(uint64_t vblank, uint64_t last_frame_vblank, bool paused);
void frame_rendered();
void draw_without_pipeline();
void transfer_copy(bool bulk);
void begin_surface_wait();
void end_surface_wait();

} // namespace bug_report
