# Architecture and ownership

## Execution path

```text
trusted manifest ── submit / submit_for ── bounded queued requests
                                             │
                                 select eligible priority + age
                                             │
                           reserve expected bytes under shared mutex
                                             │
                                  worker reads real file chunks
                                             │
                               size + SHA-256 + generation check
                                             │
                                    untaken ready completion
                                             │ take once
                                  immutable shared client lease
                                             │ last owner releases
                              free payload, return reservation, wake
```

The library uses standard C++20, `std::thread`, `std::condition_variable`, filesystem paths and buffered file reads. “Asynchronous” describes the caller-facing worker-pool API; the individual worker performs blocking file I/O. There is no claim of OS-native overlapped I/O, io_uring or zero-copy loading.

## Request state machine

| State | Owns outstanding slot? | Can own payload reservation? | Next outcomes |
| --- | --- | --- | --- |
| `queued` | Yes | No | Reading, cancelled, stale |
| `reading` | Yes | Yes | Ready, failed, cancelled, stale |
| `ready` | Yes | Yes | Taken, cancelled, stale |
| `taken` | No | Caller lease can retain it | Final lease release |
| `cancelled`, `stale`, `failed` | No | A worker may still be unwinding its private buffer | Release after unwind |
| `rejected` | No | No | Terminal |

`wait()` waits for a status other than queued/reading. It does not imply the result is successful: callers inspect status, then use `take()`. `take()` moves a ready result to an immutable lease exactly once. It does not mean the memory is immediately free.

`completed` counts successful ready publications, including a completion subsequently cancelled or invalidated before consumption. It is not a count of client takes. The final ticket status and trace distinguish these outcomes.

## One mutex for state and reservations

The accounting object owns the state mutex, condition variable, counters and bounded diagnostic rings. Admission, selection, cancellation, invalidation, publication and buffer-release notifications synchronize through this same mutex. This prevents a budget waiter from missing a release between checking the predicate and sleeping.

A worker selects only a queued file whose **full expected payload** fits the currently available budget. It reserves those bytes while holding the mutex, then allocates and reads outside the mutex. Workers do not allocate partial payloads and wait for the rest, and they do not reserve bytes while waiting on another lease. Oversized requests are rejected before allocation.

This prevents a particular internal deadlock pattern; it does not guarantee progress when the application pins all memory forever. A client must drain any ready completions and release leases. Waiting in submission order can pin later ready buffers while an earlier request is still queued for memory. The experiment deliberately consumes **any ready ticket** rather than waiting for one predetermined ticket at a time.

## Lease lifetime and destruction order

A buffer retains the accounting object, not the full worker-pool state. A client lease can therefore outlive `Runtime` safely. Ticket handles similarly retain the snapshot/accounting data they need, while runtime-owned completion history remains bounded.

The final buffer destructor first frees its payload outside the accounting mutex, then acquires the mutex to return the reservation and wake waiters. Cancellation, invalidation and shutdown move owned buffers into temporary storage and destroy them after unlocking. This avoids recursively acquiring the same mutex in a buffer destructor.

Construction failures distinguish a reservation with no constructed buffer from a buffer whose shared-pointer control-block allocation failed. The latter invokes the buffer destructor, so returning its reservation again would double-decrement accounting.

The budget is a bound on logical payload reservations. It includes active reads, untaken results and client-held leases. It excludes object/container metadata, caller-owned ticket handles, allocator rounding, library read buffers, the separate manifest-hashing scratch buffer, OS cache and GPU memory. The catalogue and caller handles are not dynamically constrained by the payload cap.

## Cancellation and generation fence

Queued cancellation removes the queue entry immediately. Active cancellation sets a flag observed before reads, between chunks and at publication. Ready cancellation removes the untaken buffer. No callback runs under the state mutex.

Each catalogue asset starts at generation one. `invalidate(id)` advances the generation, cancels queued or active requests as stale, and removes an untaken ready result. Publication and `take()` both validate the generation under the same mutex. An old in-flight request cannot displace a newer completion.

An already acquired lease cannot be retracted from caller code. Its bytes remain immutable and its generation remains visible; `is_current(ticket)` reports whether it belongs to the current generation. Invalidation does not change the catalogue path, expected size or hash. Updating actual source content requires constructing a new catalogue/runtime; this is not a file-watcher hot-reload system.

## Scheduling and shutdown

Priorities range from zero (urgent) to twenty (background). Among files that fit the available budget, selection uses priority reduced by waiting-age increments, then FIFO for equal effective priorities. Aging is evaluated **when dispatch wakes**. It does not interrupt an active read, release a client lease, reserve future memory for a large file or provide hard real-time fairness.

Shutdown is serialized against another shutdown call, marks the pool stopping, cancels queued/reading/ready work and wakes all waiters, including timed submitters and test gates. It then joins the workers outside the accounting mutex. It does not wait for client-owned leases. Final snapshots and history remain readable after shutdown.

Cancellation and shutdown are cooperative. A blocked operating-system read or SHA-256 pass must return before its worker can finish. There is no guaranteed shutdown deadline for a stalled filesystem.

## Catalogue and integrity boundary

Construction rejects invalid identifiers, duplicate IDs, malformed SHA-256 strings, absolute paths, parent traversal and paths resolving outside the configured root. Canonical paths are checked at construction. This is **trusted local catalogue hygiene**, not a sandbox against a hostile process replacing symlinks concurrently.

Before reading, the runtime checks the expected file size; it detects short reads and growth, then verifies SHA-256 before publication. A same-size changed file fails its hash contract. This is integrity against a trusted manifest, not origin authentication if an attacker can replace both the file and its manifest.

## Diagnostics and inspector

Trace events capture a monotonic sequence, relative steady-clock time, ticket, generation, worker, bytes read and current reserved bytes while holding the state mutex. Every 256 KiB of read progress and the final chunk are recorded; cancellation gates may add a separate trace event. Trace and completion history use bounded rings with eviction counters.

The inspector reads the exported experiment; it cannot control a live process. Read bars include allocation, file I/O, hashing and any explicit test gate before publication. It does not claim to split CPU hashing time from disk time. The memory plot steps through recorded reservation snapshots. The bounded-trace case starts at the retained trace tail and clearly reports missing history.
