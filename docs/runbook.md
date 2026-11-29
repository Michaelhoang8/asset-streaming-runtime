# Runbook

## Quick inspection

From the repository root, run `python scripts/serve_inspector.py` and visit `http://127.0.0.1:8443`. The server binds loopback and serves only the inspector, public assets and evidence. Stop it with Ctrl+C. It does not expose build directories or provide mutation endpoints.

The committed screenshots and MP4 show the actual local inspector using recorded C++ execution. They are not screenshots of a game or a live production service.

## Compile and execute

See the root README for portable CMake and MSVC commands. The build uses only the standard library and two vendored MIT headers; no package manager or online service is needed.

The native Windows capture used portable archives downloaded from their official release pages and verified against the GitHub release asset SHA-256 fields before extraction:

- [LLVM-MinGW 20261117](https://github.com/mstorsjo/llvm-mingw/releases/tag/20261117), Clang 23.1.6, UCRT x86_64.
- [CMake 4.5.1](https://github.com/Kitware/CMake/releases/tag/v4.5.1), Windows x86_64.
- [Ninja 1.13.2](https://github.com/ninja-build/ninja/releases/tag/v1.13.2), Windows.

Exact download URLs, archive lengths and SHA-256 values are in `evidence/environment.json`. Archives and extracted tools are deliberately ignored. To use the same already-extracted local layout:

```powershell
$env:PATH = "$PWD/.runtime/llvm-mingw-20261117-ucrt-x86_64/bin;$PWD/.runtime;$env:PATH"
& .runtime/cmake-4.5.1-windows-x86_64/bin/cmake.exe -S . -B .runtime/build -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release
& .runtime/cmake-4.5.1-windows-x86_64/bin/cmake.exe --build .runtime/build --parallel 4
& .runtime/cmake-4.5.1-windows-x86_64/bin/ctest.exe --test-dir .runtime/build --output-on-failure
& .runtime/build/asset_lab.exe experiment
python scripts/verify_evidence.py
```

`asset_lab experiment --root PATH --out PATH` accepts an explicit repository root and evidence output directory. Output paths are relative to the current working directory. Each run generates fresh fault fixtures under the chosen root's `.runtime`; it never overwrites original source assets.

## Sanitizers

On Linux with GCC or Clang:

```sh
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DASSET_SANITIZERS=ON
cmake --build build-asan --parallel 2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-asan --output-on-failure
./build-asan/asset_lab experiment
python scripts/verify_evidence.py
```

`ASSET_THREAD_SANITIZER=ON` is an optional separate Linux build mode. Do not combine it with `ASSET_SANITIZERS`. TSAN availability depends on the platform/runtime; this repository does not claim an executed local TSAN result. Sanitizer timing is not comparable with the committed optimized Windows measurements.

## Browser checks and recording

```sh
python -m pip install -r requirements-browser.txt
python -m playwright install chromium
python scripts/capture_inspector.py --no-media
```

On Windows, the script defaults to installed Edge. `--channel chromium` selects Playwright Chromium; on Linux it defaults to the bundled Chromium. For screenshots and MP4 recording, install FFmpeg/ffprobe on PATH and omit `--no-media`.

The capture script launches its own loopback server on port 8443, exercises real controls, checks mobile overflow and JavaScript errors, records the browser, then terminates only the server it started. `--port 8444` uses a different port. It does not change evidence measurements; regenerate the C++ experiment and Python verification first when updating a capture.

## Operational decisions

| Symptom | Inspect | Action |
| --- | --- | --- |
| Queued files never start | `buffer_bytes`, caller-held leases, untaken ready results | Drain any ready result; release unused leases. Do not wait only for the oldest submitted ticket. |
| New request rejected | Snapshot reason, `max_outstanding`, expected size | Respect the outstanding bound or use a bounded `submit_for` timeout. An individual file must fit the payload budget. |
| Integrity failure | Expected length and digest, snapshot reason | Restore the exact pinned source or create a deliberately updated catalogue. Do not publish a failed payload. |
| Stale result | Ticket generation versus current generation | Discard it and submit for the current generation. Old client leases remain immutable but are no longer current. |
| Inspector cannot load JSON | HTTP status and serving path | Serve the repository rather than opening `index.html` with `file://`. Run the experiment and verifier if evidence is missing. |
| Trace tail looks incomplete | `trace_dropped` and the partial-history notice | Increase trace capacity for a new capture if full history is needed. Existing discarded events cannot be reconstructed. |
| Slow shutdown | Filesystem responsiveness and worker stage | Shutdown is cooperative; blocked reads and hashing must return. No forced thread termination is implemented. |

## Source and evidence integrity

`python scripts/verify_evidence.py` fails if original source bytes, vendored headers or the recorded source-manifest fingerprint disagree. It writes a report only after successful verification. Line-ending rules preserve original binary/text asset bytes and vendored licence/header bytes, while authored JSON is LF normalized.

`scripts/record_environment.py` is a local acquisition audit, not a build dependency. It requires the ignored downloaded toolchain archives and metadata, rechecks their hashes and records only OS/CPU fields without machine identifiers.
