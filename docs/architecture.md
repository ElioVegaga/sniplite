# Architecture

## Ownership

The C ABI in [snip_core.h](../include/snip_core.h) is the host-facing entry point. The native host owns its event loop and implements [snip_platform.h](../include/snip_platform.h). Only the UI thread calls the core. Host callbacks must finish using borrowed memory before returning or explicitly copy the required data.

- `src/core/overlay.zig` owns one capture session. Selection, rotation, annotation edits, keyboard and pointer input follow the same state transitions on both hosts.
- `toolbar.zig` and `prefs_ui.zig` produce the rectangles used for drawing and hit testing. Menu entries share a control with the closed field. A second press on the active field dismisses it. Preferences own the ripple animation.
- `annotation.zig` owns the edit history. The preview uses the bounds of active marks. An empty selection needs no annotation backing store. A lens or spotlight can require the entire selection. Exports render from the source and the document, excluding control handles.
- `pin.zig`, `rotation.zig`, `stitcher.zig` and `gif_enc.zig` handle image transforms, rotation, scrolling capture and GIF output. `cpu.zig` selects native or scalar pixel kernels.
- Native code controls global shortcuts, windows, permissions, system dialogs, clipboard formats, recording devices and OCR. Windows uses DXGI, GDI and Windows Graphics Capture with a dirty-region compositor. macOS uses ScreenCaptureKit and Core Animation layers. Rendering and capture costs differ between the hosts.

The selection OCR panel uses the same revision check expected of other integrations. It keeps one read in flight. Moving the selection while recognition runs invalidates that result and requests the latest region when the worker finishes. Esc dismisses the attached panel. A detached result from a scrolling capture has its own lifetime.

## Color

SDR is the default. The host supplies BGRA pixels for the editor and optionally a linear RGBA16F source with its own stride. HDR capture retains that source until export or cancellation. The HDR encoder samples the original crop and rotation, composites the annotation layer, then writes an RGB16 PNG with full-range BT.2020 primaries and PQ transfer (cICP 9, 16, 0, 1). The SDR preview is never relabeled as HDR.

Clipboard consumers may select the SDR image even when an HDR PNG is present. An unavailable HDR source or a combined desktop spanning displays falls back to SDR. A failed HDR encoding is an error. The encoder does not silently tag an 8-bit fallback as HDR. The color picker, pinned window bitmap, scrolling output and video remain SDR. Their source pixels have different lifetimes from a single still capture.

## Local integrations

The in-process API provides a seam for future OCR, translation, model and MCP adapters. This build starts no model service, listener or network transport. An adapter must supply its own explicit user activation, permission checks, data policy, cancellation and worker lifetime.

1. Subscribe on the UI thread with `snip_core_subscribe(1, mask)`. The default mask is zero. There is one subscription per core. Replacing it clears the queue. A host with multiple consumers should fan out events outside the core.
2. Poll with `snip_core_poll`. The 64-entry ring holds metadata. Consecutive moves and scrolling frame notices coalesce. New events replace the oldest on overflow. A sequence gap means the consumer should re-read current state. This stream is unsuitable for replaying every input. It carries no pixels or committed text. Key codes, screen coordinates and modifiers can still be sensitive.
3. During a settled edit, record the session, current selection and nonzero `snip_core_revision(session)`. Request a snapshot with `snip_core_snapshot`. The caller provides a tightly packed BGRA destination and capacity in pixels. The call rejects stale sessions, changed bounds, short buffers and transient editing states. Copy only on demand. Keep at most one expensive request pending per consumer.
4. Process the owned snapshot off the UI thread. On the UI thread discard a result if the session ended, the revision changed or the editor became busy. Apply a toolbar action through `snip_core_invoke` so that local input and adapter commands use the same implementation. Never re-enter the core from a capture callback. Discard all outstanding work on host shutdown.
5. For a one-shot result use `snip_core_capture_to`. Full desktop and explicit rectangles are mutually exclusive. Supplying neither opens interactive selection. A rejected request returns false without a callback. Accepted direct captures may complete before the function returns. A null pixel pointer signals cancellation. Consume or copy BGRA and optional PNG bytes inside the callback. Regions are display-local for a single display and desktop-relative for a combined capture with index -1.

The Windows command client uses the same capture sink. Its message format contains a fixed list of commands. It does not load third-party code. Output files are created beside the destination and moved into place without replacing an existing image.

## Settings

`ini.zig` edits the existing `[sniplite]` section in `sniplite.ini`. The host resolves the file and handles encoding and replacement. On Windows the directory marker and writer mutex match 1.x. Reading a file does not rewrite it. Before saving, the core reads it again and merges only fields that differ from the last successful save. Unknown keys and other sections survive. A preview file can seed a missing configuration but never overrides an existing one.

The build packs the shared and host-specific eight-language tables together. Update the corresponding `labels.tsv` when adding messages. The generated catalog must keep its language order in sync with `config.Language`.

## Updates

The core compares the numeric components of a release tag with `config.version`. A missing patch component is zero. The hosts check `MrTangLuyao/sniplite/releases/latest` on request or once a day if enabled. Installation always requires a click.

Publish a stable tag matching the app version with a leading `v`. Mark it as latest only once all assets are available. Both 2.x hosts require the release asset size and SHA-256 from GitHub. Keep the four filenames stable.

| File | Consumer |
| --- | --- |
| `sniplite_win_setup_amd64.exe` | Installed Windows copies. The 1.x updater requests this exact name and passes the original directory. The installer validates the installation and updates the CLI and uninstaller while preserving any optional OCR-2 folder. |
| `sniplite.exe` | Standard Windows portable |
| `sniplite-ocr.exe` | Portable with embedded OCR-2. An extracted copy updates the plain executable and keeps the external models |
| `sniplite-macOS-arm64.dmg` | Apple Silicon. The updater checks bundle identity, version and signature before swapping the bundles on the same volume. |

Before a stable release, exercise an installed 1.x build with its original updater and then update the resulting installation again. Confirm executable hashes, launch and uninstall entries, configuration, CLI and offline OCR. Verify both portable editions independently. Keep simulated successor versions out of distribution.

## Building

Use Zig 0.17.1. Run `zig build` for the size-optimized executable in `zig-out/bin`, or `zig build -Doptimize=debug` for debugging. The language compiler runs on the build host. Ordinary builds need no OCR downloads or installer tools.

Run `zig build package` locally on each target system. Packaging enforces executable size limits of 544 KiB on Windows and 528 KiB on macOS.

- Windows builds target x86-64 with the baseline CPU and GNU ABI. Packaging requires NSIS 3. Set `-Dmakensis=path` if the compiler is outside PATH and the default NSIS folder. The first run downloads the pinned OCR-2 archive for the bundled portable edition with the system `curl.exe`, verifies its SHA-256 digest and caches them under `zig-out`. The installer and both portable executables land in `zig-out/packages`.
- macOS builds require the Xcode command line tools. Packaging on Apple Silicon also needs a Finder session for the disk image. The signed app and DMG land in `zig-out`.
