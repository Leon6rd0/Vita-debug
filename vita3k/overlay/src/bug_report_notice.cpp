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

#include <overlay/bug_report_notice.h>
#include <overlay/controls.h>
#include <overlay/display_manager.h>
#include <util/bug_report.h>

#include <fmt/format.h>

#include <algorithm>

namespace overlay {
namespace {

class bug_report_notice final : public overlay {
    bug_report::Status m_last{};
    bool m_at_bottom = false;
    compiled_resource m_contents;

public:
    void set_status(const bug_report::Status &status, bool at_bottom) {
        // Rebuild the text and geometry only on a timer tick or a state change.
        if (visible && m_last.state == status.state && m_last.elapsed_seconds == status.elapsed_seconds
            && m_last.filename == status.filename && m_at_bottom == at_bottom)
            return;

        m_last = status;
        m_at_bottom = at_bottom;
        const auto seconds = status.elapsed_seconds;
        const bool recording = status.state == bug_report::State::recording;
        const bool failed = status.state == bug_report::State::error;

        label title;
        title.set_font(default_font_name, 14, true);
        title.back_color = {};
        if (failed)
            title.set_text("Log write failed");
        else
            title.set_text(fmt::format("{}  {:02}:{:02}:{:02}", recording ? "REC LOG" : "Log saved",
                seconds / 3600, seconds / 60 % 60, seconds % 60));
        title.auto_resize();

        label path;
        if (!recording && !status.filename.empty()) {
            path.set_font(default_font_name, 12);
            path.back_color = {};
            path.set_text(fmt::format("bug-reports/{}", status.filename));
            path.auto_resize();
        }

        // Use the bottom edge when the FPS panel occupies the top center.
        constexpr int margin = 8;
        constexpr int dot_size = 12;
        constexpr int title_offset = dot_size + 8;
        const int row_width = title_offset + title.w;
        const int width = std::max<int>(row_width, path.w) + 24;
        const int height = title.h + 14 + (path.h ? path.h + 4 : 0);
        const int x = (virtual_width - width) / 2;
        const int y = at_bottom ? virtual_height - height - margin : margin;

        rounded_rect background;
        background.set_pos(x, y);
        background.set_size(width, height);
        background.back_color = { 0.035f, 0.04f, 0.06f, 0.90f };
        background.border_radius = 8;

        ellipse dot;
        dot.set_size(dot_size, dot_size);
        dot.set_pos((virtual_width - row_width) / 2, y + (title.h + 14 - dot_size) / 2);
        if (recording)
            dot.back_color = { 1.f, 0.16f, 0.20f, 1.f };
        else if (failed)
            dot.back_color = { 1.f, 0.65f, 0.12f, 1.f };
        else
            dot.back_color = { 0.24f, 0.92f, 0.54f, 1.f };

        title.set_pos(dot.x + title_offset, y + 3);
        m_contents = background.get_compiled();
        m_contents.add(dot.get_compiled());
        m_contents.add(title.get_compiled());
        if (path.h) {
            path.set_pos((virtual_width - path.w) / 2, title.y + title.h + 4);
            m_contents.add(path.get_compiled());
        }
        visible = true;
    }

    compiled_resource get_compiled() override {
        if (!visible)
            return {};
        return m_contents;
    }
};

} // namespace

void update_bug_report_notice(display_manager &manager, bool at_bottom) {
    const auto status = bug_report::status();
    auto notice = manager.get<bug_report_notice>();
    if (status.state == bug_report::State::idle) {
        if (notice && notice->visible)
            notice->visible = false;
        return;
    }

    if (!notice)
        notice = manager.create<bug_report_notice>();
    notice->set_status(status, at_bottom);
}

} // namespace overlay
