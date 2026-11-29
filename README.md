# Asset streaming runtime

A C++20 asynchronous file reader with bounded admission, payload reservations, cancellation, generation fencing and SHA-256 verification. The trace inspector shows actual local executions against **12 original Khronos assets, totaling 19,582,771 bytes**, alongside separately labeled failure fixtures.

![Actual runtime trace and payload reservations](docs/media/runtime-timeline.png)

[Watch the recorded inspector walkthrough](docs/media/inspector-walkthrough.mp4) · [Read the experiment](evidence/experiment.json) · [Inspect the independent verification](evidence/verification.json)

## What the runtime enforces

- **Admission stays bounded.** Queued, reading and untaken ready requests count against the outstanding-job limit. Nonblocking submission reports rejection; timed submission wakes when capacity returns or shutdown begins.
- **Reservations follow ownership.** Workers reserve the complete expected payload before allocating. Ready results and caller-held immutable leases retain their reservations until the final owner releases them. A worker never waits for memory while holding another request's reservation.
- **Obsolete results cannot publish.** Invalidation increments the asset generation and fences queued, reading and ready requests. An already acquired old lease remains valid immutable data, but is no longer current.
- **Cancellation has a publication boundary.** Cancellation is observed between real file-read chunks and at publication. Failed, cancelled and stale payloads never become consumable.
- **Files must match their manifest.** Expected length and SHA-256 are checked before publication. Tests include missing files, same-size corruption, truncation before and during reads, and valid empty files.
- **Diagnostics cannot grow indefinitely.** Trace and completion history use bounded rings with explicit eviction counts. Tickets and client leases have independent lifetimes.

The implementation reads and verifies bytes. It does not render glTF, decode textures, upload GPU resources or implement a complete game engine.

## Observe the project

The committed evidence is viewable without compiling the runtime:

```sh
python scripts/serve_inspector.py
```

Open `http://127.0.0.1:8443`. Timeline selection, request inspection, recorded playback, a memory curve, source-file filters and validation tables all use the committed JSON. Playback moves through recorded timestamps; it does not connect to a running C++ process.

| View | Evidence |
| --- | --- |
| [Lease pressure](docs/media/lease-pressure.png) | A caller retains the full 4 MiB budget; the next read starts only after release. |
| [Generation fence](docs/media/generation-fence.png) | The old request becomes stale; generation two is consumed. |
| [Bounded trace](docs/media/bounded-trace.png) | The inspector explicitly labels the retained tail after older events were evicted. |
| [Source assets](docs/media/source-assets.png) | Original CC0 textures and exact file checksums, with pinned upstream links. |
| [Validation](docs/media/validation.png) | Measured runs, controlled failures and measurement boundaries. |
| [Mobile inspector](docs/media/mobile-timeline.png) | The same evidence at a 390 px viewport. |

## Build and reproduce

Requires a C++20 compiler, CMake 3.20+, and Python 3.10+. Libraries and source assets are vendored; the C++ build and experiments require no network connection.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/asset_lab experiment
python scripts/verify_evidence.py
```

For Windows with the Visual Studio generator:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
./build/Release/asset_lab.exe experiment
python scripts/verify_evidence.py
```

The experiment replaces `evidence/experiment.json` with measurements from the current machine. The independent verifier then updates `evidence/verification.json`. Generated fault files go into a new ignored `.runtime/fault-run-*` directory; original source assets remain unchanged.

[The runbook](docs/runbook.md) covers the verified portable Windows toolchain, browser capture, sanitizer builds, resource limits and troubleshooting.

## Validation

The recorded native Windows run used Clang 23.1.6 on an AMD Ryzen 5 7600X, with 12 hardware threads. Archive checksums were matched to the official release asset digests before toolchain extraction; [the environment record](evidence/environment.json) preserves the exact versions and hashes.

| Check | Recorded result |
| --- | --- |
| C++ invariant suite | 29 cases passed, including concurrent admission and deterministic lifecycle gates |
| Executed experiment | 12 runs; 42 assertions passed |
| Independent Python verifier | Rehashed all original assets and vendored files; replayed reservation ledgers from complete traces |
| Evidence-tampering tests | 8 cases passed; forged receipts, accounting, fingerprints, throughput and pass flags are rejected |
| Browser interactions | 16 checks passed in Edge, including mobile layout and no uncaught JavaScript errors |

CI is configured to run GCC with AddressSanitizer/UndefinedBehaviorSanitizer on Ubuntu 24.04, MSVC on Windows 2022, actual file-read experiments and browser interaction checks. The committed local results are Windows/Clang evidence; a configured workflow is not itself proof of a successful CI run. Check the repository's Actions results for remote execution status.

**Measurements are scoped.** The six real-asset runs use one and three workers, three repetitions each, in fixed order. OS caches were not flushed. Time includes hashing and completion draining, so the reported validated MiB/s is not raw disk bandwidth or an unbiased concurrency speedup result. The buffer cap covers payload reservations, not process RSS, allocator overhead or OS page cache. [Failure analysis and limits](docs/failure-analysis.md) explain the remaining boundaries.

## Job alignment

This project was scoped from the live [SkyBox Labs Intermediate Software Engineer (Networking/Core Systems) | Minecraft posting](https://jobs.lever.co/skyboxlabs/293a4892-92bb-4351-a836-cfc902037c67), verified on November 29, 2026. The Burnaby hybrid role asks for 3–5+ years and is a **stretch technical reference**. The project demonstrates the filesystem, concurrency and resource-management portion of that role; it does not establish professional experience or employer affiliation.

[Job mapping and interview guide](docs/interview-guide.md) · [Recorded job source](docs/job-source.json) · [Architecture and ownership decisions](docs/architecture.md)

## Data and licences

BoomBox and WaterBottle are Microsoft 2017 assets published as CC0 through [Khronos glTF Sample Assets](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea). All 12 original files are pinned by source URL, size and SHA-256 in [the asset manifest](data/asset-manifest.json). Other Khronos models can have different licences; this repository includes only the two verified CC0 models. Generated failure fixtures are not presented as public source data.

Original project code is MIT licensed. nlohmann/json and PicoSHA2 retain their separate MIT notices in `third_party/`. [Data provenance and third-party notices](data/README.md) identify each source and licence.
