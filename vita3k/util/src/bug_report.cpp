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
#include <util/safe_time.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

namespace bug_report {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr size_t history_limit = 512 * 1024;
constexpr size_t pending_limit = 4 * 1024 * 1024;

std::string timestamp(bool filename = false) {
    const auto now = std::chrono::system_clock::now();
    const auto seconds = std::chrono::floor<std::chrono::seconds>(now);
    const auto time = std::chrono::system_clock::to_time_t(seconds);
    std::tm local{};
    SAFE_LOCALTIME(&time, &local);
    char date[32]{};
    std::strftime(date, sizeof(date), filename ? "%Y%m%d-%H%M%S" : "%Y-%m-%d %H:%M:%S", &local);
    return fmt::format("{}{}{:03}", date, filename ? '-' : '.', (now - seconds) / 1ms);
}

struct Line {
    Clock::time_point time;
    std::string text;
};

struct Recorder {
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<bool> in_game{ false };
    std::atomic<bool> active{ false };
    std::filesystem::path directory;
    std::string title_id;
    std::string details;

    std::deque<Line> history;
    size_t history_bytes = 0;
    std::string pending;
    size_t dropped = 0;
    bool urgent = false;
    bool stopping = false;
    bool tearing_down = false;
    Clock::time_point start;
    Clock::time_point hide_at;
    Status notice;
    std::thread writer;

    std::atomic<uint64_t> vblank{ 0 };
    std::atomic<uint64_t> last_frame{ 0 };
    std::atomic<uint64_t> frames{ 0 };
    std::atomic<bool> paused{ false };
    std::atomic<uint64_t> skipped_draws{ 0 };
    std::atomic<uint64_t> bulk_copies{ 0 };
    std::atomic<uint64_t> scalar_copies{ 0 };
    std::atomic<int64_t> surface_wait_start_us{ 0 };
    std::atomic<int64_t> surface_wait_total_us{ 0 };
    std::atomic<int64_t> last_render_us{ 0 };
    std::atomic<int64_t> max_gap_us{ 0 };

    ~Recorder() {
        stop(true);
    }

    void trim(Clock::time_point now) {
        while (!history.empty() && (history_bytes > history_limit || history.size() > 2048 || now - history.front().time > 15s)) {
            history_bytes -= history.front().text.size();
            history.pop_front();
        }
    }

    uint64_t seconds() const {
        return (Clock::now() - start) / 1s;
    }

    void show(State state) {
        notice.state = state;
        hide_at = Clock::now() + 5s;
    }

    // Exclusive create: two sessions, even from different processes, must never overwrite each other.
    FILE *open_file() {
        std::error_code ec;
        std::filesystem::create_directories(directory, ec);
        if (ec)
            return nullptr;
        const auto base = title_id + "-" + timestamp(true);
        for (unsigned suffix = 0; suffix < 100; ++suffix) {
            auto name = suffix ? fmt::format("{}-{}.log", base, suffix) : base + ".log";
            auto *file = FOPEN((directory / name).c_str(), "wbx");
            if (file) {
                notice.filename = std::move(name);
                return file;
            }
            if (errno != EEXIST)
                return nullptr;
        }
        return nullptr;
    }

    // No renderer, guest thread or log producer needs to wait for disk writes.
    // Keep recording progress even if the guest stops producing frames or logs.
    void write_loop(FILE *file) {
        auto last_tick = start;
        uint64_t previous_frames = 0;
        std::string batch;
        bool ok = true;
        for (;;) {
            std::unique_lock lock(mutex);
            wake.wait_for(lock, 200ms, [&] { return urgent || stopping || pending.size() >= 64 * 1024; });
            batch.clear();
            batch.swap(pending);
            urgent = false;
            const bool finish = stopping;
            const auto lost = std::exchange(dropped, 0);
            lock.unlock();

            if (lost)
                batch += fmt::format("[recorder] {} lines dropped (writer queue full)\n", lost);
            const auto now = Clock::now();
            if (now - last_tick >= 1s || finish) {
                const auto count = frames.load();
                const auto waiting = surface_wait_start_us.load();
                const auto wait_us = waiting ? std::max<int64_t>(0, now.time_since_epoch() / 1us - waiting) : 0;
                batch += fmt::format("[{}] +{}ms vblank={} last_guest_flip_vblank={} render_updates={} interval_ms={} max_render_gap_us={} draws_without_pipeline={} surface_wait_us={} pending_surface_wait_us={} bulk_copies={} scalar_copies={} paused={}\n",
                    timestamp(), (now - start) / 1ms, vblank.load(), last_frame.load(), count - previous_frames,
                    (now - last_tick) / 1ms, max_gap_us.exchange(0), skipped_draws.exchange(0),
                    surface_wait_total_us.exchange(0), wait_us, bulk_copies.exchange(0), scalar_copies.exchange(0), paused.load());
                last_tick = now;
                previous_frames = count;
            }
            if (finish)
                batch += fmt::format("=== END {} | elapsed={}ms ===\n", timestamp(), (now - start) / 1ms);
            if (!batch.empty() && (std::fwrite(batch.data(), 1, batch.size(), file) != batch.size() || std::fflush(file) != 0)) {
                ok = false;
                break;
            }
            if (finish)
                break;
        }

        if (std::fclose(file) != 0)
            ok = false;
        std::lock_guard lock(mutex);
        active = false;
        // The logging registry can already be gone during static destruction.
        if (!tearing_down)
            logging::set_report_active(false);
        notice.elapsed_seconds = seconds();
        show(ok ? State::saved : State::error);
    }

    // Called by the display thread or after that thread has joined.
    void stop(bool shutdown = false) {
        if (!writer.joinable())
            return;
        {
            std::lock_guard lock(mutex);
            stopping = true;
            tearing_down = shutdown;
        }
        wake.notify_one();
        writer.join();
    }
};

Recorder recorder;

} // namespace

void begin_session(const std::filesystem::path &directory, std::string title_id, std::string details) {
    end_session();
    if (title_id.empty())
        title_id = "unknown";
    title_id.resize(std::min<size_t>(title_id.size(), 24));
    for (auto &c : title_id) {
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') && c != '-')
            c = '_';
    }
    std::lock_guard lock(recorder.mutex);
    recorder.directory = directory / "bug-reports";
    recorder.title_id = std::move(title_id);
    recorder.details = std::move(details);
    recorder.vblank = recorder.last_frame = 0;
    recorder.paused = false;
    recorder.in_game = true;
}

void end_session() {
    recorder.in_game = false;
    recorder.stop();
    std::lock_guard lock(recorder.mutex);
    recorder.history.clear();
    recorder.history_bytes = 0;
    recorder.pending.clear();
    recorder.notice = {};
}

void toggle() {
    auto &r = recorder;
    if (!r.in_game)
        return;
    const bool was_active = r.active;
    r.stop(); // Also reap a writer that stopped because of a disk error.
    if (was_active)
        return;

    std::lock_guard lock(r.mutex);
    r.notice = {};
    auto *file = r.open_file();
    if (!file) {
        r.show(State::error);
        return;
    }
    r.start = Clock::now();
    r.trim(r.start);
    r.pending = fmt::format("=== Vita-debug | {} | {} ===\n{}\n"
                            "=== CONTEXT | up to 15 s before L3+R3 | info and above ===\n",
        r.title_id, timestamp(), r.details);
    for (const auto &line : r.history)
        r.pending += line.text;
    r.history.clear();
    r.history_bytes = 0;
    r.pending += fmt::format("=== REC {} | trace through critical | missing END means interrupted ===\n", timestamp());
    r.stopping = false;
    r.urgent = true;
    r.dropped = 0;
    r.frames = 0;
    r.last_render_us = 0;
    r.max_gap_us = 0;
    r.skipped_draws = 0;
    r.bulk_copies = 0;
    r.scalar_copies = 0;
    r.surface_wait_total_us = 0;
    try {
        r.writer = std::thread(&Recorder::write_loop, &r, file);
    } catch (const std::system_error &) {
        std::fclose(file);
        r.show(State::error);
        return;
    }
    r.active = true;
    logging::set_report_active(true);
}

bool wants_log(bool info_or_above) {
    return recorder.active.load(std::memory_order_relaxed)
        || (info_or_above && recorder.in_game.load(std::memory_order_relaxed));
}

void append(std::string_view line, bool urgent, bool info_or_above) {
    auto &r = recorder;
    std::lock_guard lock(r.mutex);
    if (r.active) {
        if (r.stopping)
            return;
        if (r.pending.size() >= pending_limit || line.size() > pending_limit - r.pending.size()) {
            ++r.dropped;
            return;
        }
        r.pending.append(line);
        if (urgent || r.pending.size() >= 64 * 1024) {
            r.urgent = true;
            r.wake.notify_one();
        }
    } else if (info_or_above && r.in_game && line.size() <= history_limit) {
        const auto now = Clock::now();
        r.history.push_back({ now, std::string(line) });
        r.history_bytes += line.size();
        r.trim(now);
    }
}

void sample_display(uint64_t vblank, uint64_t last_frame_vblank, bool paused) {
    recorder.vblank.store(vblank, std::memory_order_relaxed);
    recorder.last_frame.store(last_frame_vblank, std::memory_order_relaxed);
    recorder.paused.store(paused, std::memory_order_relaxed);
}

void frame_rendered() {
    if (!recorder.active.load(std::memory_order_relaxed))
        return;
    const int64_t now = Clock::now().time_since_epoch() / 1us;
    const auto previous = recorder.last_render_us.exchange(now);
    if (previous != 0) {
        auto max_gap = recorder.max_gap_us.load();
        while (max_gap < now - previous && !recorder.max_gap_us.compare_exchange_weak(max_gap, now - previous)) {
        }
    }
    recorder.frames.fetch_add(1, std::memory_order_relaxed);
}

void draw_without_pipeline() {
    if (recorder.active.load(std::memory_order_relaxed))
        recorder.skipped_draws.fetch_add(1, std::memory_order_relaxed);
}

void transfer_copy(bool bulk) {
    if (recorder.active.load(std::memory_order_relaxed))
        (bulk ? recorder.bulk_copies : recorder.scalar_copies).fetch_add(1, std::memory_order_relaxed);
}

// These waits run serially on the Vulkan request thread. Track the start even
// when idle so a capture started during a stall can see an outstanding fence.
void begin_surface_wait() {
    recorder.surface_wait_start_us = Clock::now().time_since_epoch() / 1us;
}

void end_surface_wait() {
    const auto since = recorder.surface_wait_start_us.exchange(0);
    if (since && recorder.active.load(std::memory_order_relaxed))
        recorder.surface_wait_total_us += Clock::now().time_since_epoch() / 1us - since;
}

Status status() {
    std::lock_guard lock(recorder.mutex);
    if (recorder.active)
        return { State::recording, recorder.seconds(), {} };
    return Clock::now() < recorder.hide_at ? recorder.notice : Status{};
}

} // namespace bug_report
