# Failure experiments and measurement limits

Every experiment executes local C++ code and real filesystem reads. The six original-asset runs use unmodified pinned Khronos files. The following six experiments generate separate fixture files in an ignored directory; their deterministic pauses are not performance measurements.

| Experiment | Injected condition | Checked boundary |
| --- | --- | --- |
| Retained lease pressure | Hold a 4 MiB caller lease for 40 ms under a 4 MiB payload budget | The next 4 MiB file remains queued without allocating, then starts after release. |
| Mid-read cancellation | Pause a 512 KiB file after one actual 64 KiB read | Exactly 65,536 bytes were read; cancellation wakes the worker and no partial payload becomes consumable. |
| Generation fence | Hold old-generation publication, then invalidate and submit again | Old ticket is stale; only generation two can be taken. |
| Integrity failures | Modify one generated file without changing its size; truncate another after manifest creation | SHA-256 failure and size failure remain distinct; neither payload is published. |
| Shutdown pressure | Retain a complete 1 MiB lease while another request waits for the entire budget | Shutdown cancels the queued request and joins workers without waiting for caller release. The lease remains valid and charged until released. |
| Bounded diagnostics | Perform 200 generated 1 KiB reads with 64 trace entries and 16 history entries | Old events are evicted and counted; the inspector labels the tail as partial. |

Each run additionally checks peak payload reservations never exceed the configured cap and ends with zero live reservations and outstanding jobs. The C++ test suite exercises additional boundaries that are not all represented as inspector captures: 32-thread admission, priority/FIFO/aging, empty and missing files, cancellation in queued/ready/publication states, truncation during a paused read, ticket ownership, lease lifetime, repeated shutdown and cancellation churn.

## Independent verification

`scripts/verify_evidence.py` uses Python's `hashlib`, independently of the C++ SHA implementation, to verify every public file and vendored dependency. It compares each real-read receipt to the source manifest and replays the reservation ledger: read-start adds expected bytes, buffer-release subtracts them, and every intervening recorded reservation must match that reconstructed balance. It checks trace ordering, paired release, reconstructed peak, final zero reservations and throughput arithmetic.

The verifier treats the bounded trace as a partial history. It verifies its capacity and eviction count rather than reconstructing events that were discarded. Passing these checks establishes evidence consistency; it is not a proof that every possible thread schedule is race free.

## Timing interpretation

The experiment records three one-worker runs followed by three three-worker runs. It does not flush OS caches or randomize ordering. Measurements include payload allocation, file reads, SHA-256, the caller's completion-draining loop and shutdown. A one-millisecond polling sleep when no completion is ready can affect wall time. The host may be running other work.

`validated_mib_per_second` is actual bytes read divided by complete run duration. It is not device throughput, and these results cannot establish an unbiased speedup factor. For a stronger performance study, randomize run order, use more repetitions, report distributions, separate hashing from I/O, record storage characteristics and control cache state using an explicit platform-specific protocol.

Trace time begins when the runtime accounting object is constructed. Experiment wall time begins immediately after runtime construction. This explains small differences between the final trace timestamp and reported wall duration.

## Remaining limits

- No process-crash recovery or power-loss durability is claimed. All queues and result state are in memory; a restart creates a new runtime and callers must resubmit requests.
- Cancellation is cooperative between chunks and at publication. It cannot forcibly interrupt a blocked OS read or the current hash pass.
- Clients can intentionally pin the entire budget indefinitely. Shutdown can complete while their leases remain alive; the payload bound still applies to those leases.
- Diagnostics are bounded, but callers can retain any number of completed ticket handles outside runtime-owned history. The byte budget is not a total-process memory cap.
- The catalogue is immutable for a runtime instance. Generation invalidation fences obsolete work but does not change expected asset content.
- Root canonicalization is not protection against hostile concurrent filesystem changes. Use a trusted local catalogue and source directory.
- The workload is two real sample models, not a production game's asset distribution. There is no decompression, texture decoding, scene construction, GPU work or console testing.
- AddressSanitizer/UndefinedBehaviorSanitizer CI is configured separately from the native Windows measurement. ThreadSanitizer is an optional build mode; no successful local TSAN execution is claimed.
