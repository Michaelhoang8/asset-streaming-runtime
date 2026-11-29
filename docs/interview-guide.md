# Job mapping and interview discussion

## Referenced role

[SkyBox Labs — Intermediate Software Engineer (Networking/Core Systems) | Minecraft](https://jobs.lever.co/skyboxlabs/293a4892-92bb-4351-a836-cfc902037c67) was live with an application link when verified on November 29, 2026. It is a Burnaby hybrid role requiring Canadian residence/work eligibility and 3–5+ years of experience. Treat it as a stretch technical reference, not as a promise of remote eligibility or a claim that this project supplies those years of experience.

| Relevant responsibility | Concrete repository evidence |
| --- | --- |
| Modern C++ core systems | C++20 library, ownership-aware immutable leases, fixed worker pool and explicit lifecycle states |
| Filesystem and asynchronous work | Actual chunked reads of pinned licensed files with a caller-facing asynchronous API |
| Concurrency and resource management | Bounded admission, atomic reservations under one mutex, cancellation, generation checks and shutdown tests |
| Performance investigation | Real trace timestamps, measured file-read runs, reservation visualization and clear cache/hardware limitations |
| Cross-platform quality | CMake, standard-library runtime, Linux sanitizer and Windows MSVC CI configuration |

The project does not cover multiplayer transport, WebRTC, console APIs, rendering, production Minecraft integration or shipped-game experience.

## A conversational explanation

“I wanted to work on the part of a game engine that loads resources without blocking the caller. I built a small C++ runtime that takes file requests, schedules them across workers, checks their hashes and hands back immutable buffers. The interesting part is memory ownership: a file still uses memory after a worker finishes if the application is holding its result. I made those client-held buffers count against the same budget, then tested cancellation, obsolete requests and shutdown under memory pressure. The inspector shows the real execution trace, so I can point to exactly when a request waited and when memory was released.”

Use that explanation only after reading the code and reproducing the tests. Describe this as a portfolio implementation, and be transparent about assistance when discussing how it was produced. Do not imply employer experience or business impact that was not measured.

## Technical follow-ups

**What was the hardest correctness issue?**

The final buffer destructor must return a memory reservation and notify workers. If the last shared owner were destroyed while already holding the state mutex, the destructor would try to lock it again and deadlock. Cancellation and shutdown move buffers out of locked structures and destroy them after unlocking. A separate accounting object survives long enough for leases that outlive the runtime.

**Can the budget still cause a deadlock?**

The workers avoid reserving partial allocations and waiting for more. However, client code can pin all memory and then wait forever for another large file. The API cannot reclaim a live immutable lease from its owner. The caller needs to drain any ready result and release buffers it no longer needs; the experiment demonstrates that backpressure explicitly.

**How do you stop an old load from replacing a new one?**

Every request carries an asset generation. Invalidation advances the generation and marks older work stale. Publication and take both check generation under the state mutex. Already acquired old leases remain readable immutable values; the caller can check whether their ticket is current. The catalogue itself is immutable, so actual content replacement needs a new manifest/runtime.

**Why SHA-256 rather than just checking the file length?**

Length catches truncation and growth, but a file can change without changing its size. The corruption experiment alters a generated file's content while preserving its length. It passes the size check and fails SHA-256 before any result becomes consumable.

**Where did the real assets come from?**

The original BoomBox and WaterBottle glTF models, buffers and textures were downloaded from a pinned commit of Khronos glTF Sample Assets. Their model metadata identifies Microsoft 2017 and CC0. The repo contains the original 12 files, each with a source URL, byte count and SHA-256. The failure tests generate their own files separately; no synthetic fixture is presented as a downloaded model.

**Did three workers make it faster?**

The captured table shows the observed durations, but the test order was fixed and OS caches were not flushed. The number also includes hashing and completion polling. I would not use it to claim a general speedup or raw disk throughput. A stronger comparison would randomize ordering, control cache state and report distributions over more repetitions.

**What would you change before a real engine integration?**

Separate file reading, decompression, decoding and GPU upload into explicit stages with distinct budgets and deadlines. Design a completion queue for the main thread instead of polling ticket snapshots. Add a catalogue update protocol, platform-specific I/O cancellation where supported, workload traces from the actual game and stress testing with sanitizers on each supported platform. Those are next steps, not implemented features.

## Resume wording

- Built a C++20 asynchronous asset-loading runtime with bounded work admission, payload reservations, immutable leases, cancellation and generation-safe result publication.
- Verified 12 original CC0 model/texture files with SHA-256 and exercised 29 lifecycle/concurrency test cases plus six controlled failure scenarios.
- Created a recorded trace inspector and independent Python verifier to examine scheduling, memory pressure, integrity failures and shutdown behavior, with cross-platform CMake/CI configuration.

Avoid claims of production deployment, shipped games, “zero allocation,” hard real-time scheduling, total-process memory limits, raw disk throughput or measured business impact.
