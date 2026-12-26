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

#include <util/bug_report.h>
#include <util/log.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

namespace {
using namespace std::chrono_literals;
namespace files = std::filesystem;
using bug_report::State;

int failures = 0;
void check(bool condition, const char *description) {
    if (!condition) {
        std::fprintf(stderr, "FAILED: %s\n", description);
        ++failures;
    }
}

std::string read(const files::path &path) {
    std::ifstream input(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(input), {} };
}

} // namespace

int main() {
    const auto dir = files::temp_directory_path() / fmt::format("vita3k-log-{}", std::chrono::steady_clock::now().time_since_epoch().count());
    if (!files::create_directory(dir))
        return 1;
    Root root;
    root.set_log_path(dir.native());
    if (logging::init(root, false) != Success)
        return 1;

    bug_report::toggle();
    check(bug_report::status().state == State::idle, "no recording outside a game");
    logging::set_level(spdlog::level::info);
    bug_report::begin_session(dir, "../PCSE12345", "Test title");
    LOG_INFO("recent game context");
    LOG_TRACE("hidden before recording");
    const auto reports = dir / "bug-reports";
    check(!files::exists(reports), "pre-roll lives in memory");
    bug_report::toggle();
    check(bug_report::status().state == State::recording, "started");
    if (!files::is_directory(reports) || files::is_empty(reports))
        return 1;
    const auto first = files::directory_iterator(reports)->path();
    check(first.extension() == ".log", "report is a regular log");
    LOG_TRACE("trace marker");
    LOG_WARN("duplicate marker");
    LOG_WARN("duplicate marker");
    bug_report::sample_display(600, 540, false);
    bug_report::frame_rendered();
    bug_report::draw_without_pipeline();
    bug_report::transfer_copy(true);
    bug_report::transfer_copy(false);
    bug_report::begin_surface_wait();
    LOG_ERROR("last line before a simulated stall");
    for (int i = 0; i < 80 && !read(first).contains("vblank=600"); ++i)
        std::this_thread::sleep_for(25ms);
    const auto live = read(first);
    bug_report::end_surface_wait();
    check(live.contains("pending_surface_wait_us=") && !live.contains("pending_surface_wait_us=0 "), "outstanding readback wait");
    check(live.contains("Test title") && live.contains("recent game context"), "header and recent context");
    check(live.contains("trace marker") && !live.contains("hidden before recording"), "detailed logging only during capture");
    check(live.contains("duplicate marker") && live.find("duplicate marker") != live.rfind("duplicate marker"), "preserve repeats");
    check(live.contains("last line before a simulated stall") && !live.contains("=== END"), "flushed without stop");
    check(live.contains("last_guest_flip_vblank=540") && live.contains("draws_without_pipeline=1"), "heartbeat during stall");
    check(live.contains("bulk_copies=1 scalar_copies=1"), "distinguish bulk and scalar transfers");
    check(bug_report::status().elapsed_seconds >= 1, "elapsed time advances without frames");

    logging::set_level(spdlog::level::off);
    std::vector<std::thread> producers;
    for (int i = 0; i < 4; ++i) {
        producers.emplace_back([i] {
            for (int j = 0; j < 256; ++j)
                LOG_DEBUG("producer-{}-{:03}", i, j);
        });
    }
    for (auto &producer : producers)
        producer.join();
    bug_report::toggle();
    const auto saved = bug_report::status();
    check(saved.state == State::saved && saved.filename == first.filename().string(), "saved file notice");
    check(spdlog::get_level() == spdlog::level::off, "honor a log-level change made during capture");
    const auto finished = read(first);
    check(finished.contains("=== END"), "clean end marker");
    for (int i = 0; i < 4; ++i)
        check(finished.contains(fmt::format("producer-{}-255", i)), "stop drains concurrent producers");

    bug_report::toggle();
    LOG_TRACE("second recording");
    bug_report::end_session();
    check(bug_report::status().state == State::idle, "session closed");
    check(read(first) == finished, "new session never truncates a previous report");
    bool found_second = false;
    for (const auto &entry : files::directory_iterator(reports)) {
        if (entry.path() != first) {
            auto text = read(entry.path());
            found_second = text.contains("second recording") && text.contains("=== END") && !text.contains("trace marker");
        }
    }
    check(found_second, "game exit finalizes a distinct capture");

    bug_report::begin_session(first, "test", "unwritable");
    bug_report::toggle();
    check(bug_report::status().state == State::error && spdlog::get_level() == spdlog::level::off, "invalid destination reports failure");
    bug_report::end_session();
    bug_report::begin_session(dir, "shutdown", "late recorder shutdown");
    bug_report::toggle();
    spdlog::shutdown();
    bug_report::toggle();
    check(bug_report::status().state == State::saved, "stop after logger shutdown");
    bug_report::end_session();
    // The ordinary async file sink can remain open until process exit on Windows.
    std::error_code ec;
    files::remove_all(dir, ec);
    return failures == 0 ? 0 : 1;
}
