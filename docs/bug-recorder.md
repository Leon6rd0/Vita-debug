# Recording a game issue on Linux ARM64

Use a gamepad that exposes both stick clicks to SDL. Steam Input should pass both buttons through on the same controller.

1. Start a game and press **L3 + R3** together. A red dot and **REC LOG** show elapsed time while the renderer can present frames.
2. Release both buttons. Reproduce the issue and note the time on the overlay.
3. Press both again. A green confirmation shows the filename. A normal game exit also closes the report. An orange warning indicates a write error.
4. Open **Open → Open Bug Reports** in the desktop toolbar. Each capture has its own file beside the normal log, in `bug-reports/`. This is usually `~/.cache/Vita3K/bug-reports/`. The folder respects `XDG_CACHE_HOME` and portable mode.

The recorder keeps up to 15 seconds of recent messages at INFO or above in memory, subject to normal log filtering, a 512 KiB limit and a 2048-line limit. Pressing the shortcut starts a file and captures emitted TRACE through CRITICAL messages before duplicate filtering. Separate debug options such as shader dumps remain unchanged. Verbose logging can affect performance and consume disk space. Review paths and game output for private information before sharing. There is no automatic upload.

## Reading an interrupted capture

The writer flushes about every 200 ms and wakes early for errors. A file without an END marker may still be open, interrupted or incomplete. The newest messages can be lost. A full process hang can also stop the writer. Start recording before a known freeze.

The writer samples roughly once a second. Check `paused` first. If `vblank` grows while `last_guest_flip_vblank` stops, check guest frame submission. A rising `pending_surface_wait_us` means the Vulkan transfer callback is waiting on a fence. Completed waits are counted in `surface_wait_us`. A high `draws_without_pipeline` count can accompany asynchronous compilation or a pipeline failure. Render updates include UI redraws. A `lines dropped` entry indicates that the 4 MiB writer queue overflowed.

## Comparing transfer paths

The bulk copy experiment is off by default. Run the same scene with and without `VITA3K_BULK_TRANSFER=1` in the process environment. For Steam, the opt-in launch option is `VITA3K_BULK_TRANSFER=1 %command%`. Restart after changing it. Keep the driver, game version, cache state, power profile and settings constant.

The experiment copies contiguous pixel rows or complete, aligned 32×32 tile rows in the existing CPU callback. It requires a flat address space, matching layouts and formats, non-overlapping ranges and no color key. It keeps the existing synchronization and falls back to the pixel loop otherwise. Check `bulk_copies` and `scalar_copies` before attributing any change to this path. Verify image correctness and compare frame times separately with detailed logging off.
