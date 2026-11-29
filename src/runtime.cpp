#include "asset/runtime.hpp"
#include "picosha2/picosha2.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>

namespace asset {

std::string to_string(Status value) {
    switch (value) {
    case Status::queued:
        return "queued";
    case Status::reading:
        return "reading";
    case Status::ready:
        return "ready";
    case Status::taken:
        return "taken";
    case Status::cancelled:
        return "cancelled";
    case Status::stale:
        return "stale";
    case Status::failed:
        return "failed";
    case Status::rejected:
        return "rejected";
    }
    return "unknown";
}

std::string sha256(const std::vector<std::uint8_t> &bytes) {
    return picosha2::hash256_hex_string(bytes);
}

std::string sha256_file(const std::filesystem::path &path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        throw std::runtime_error("cannot open file for hashing: " + path.string());
    picosha2::hash256_one_by_one hash;
    std::vector<char> chunk(64 * 1024);
    while (stream) {
        stream.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        hash.process(chunk.begin(), chunk.begin() + stream.gcount());
    }
    if (!stream.eof())
        throw std::runtime_error("read failed during hashing");
    hash.finish();
    return picosha2::get_hash_hex_string(hash);
}

namespace detail {

struct Accounting {
    mutable std::mutex mutex;
    std::condition_variable changed;
    Statistics stats;
    std::deque<Trace> trace;
    std::deque<Snapshot> history;
    std::size_t trace_capacity;
    std::size_t history_capacity;
    std::uint64_t trace_sequence = 0;
    const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();

    explicit Accounting(const Config &config)
        : trace_capacity(config.trace_capacity), history_capacity(config.history_capacity) {}

    // All calls hold mutex. Release notifications use this same mutex as waiters.
    void record(const std::string &event, const Snapshot &item) {
        const auto elapsed = std::chrono::steady_clock::now() - started;
        Trace entry{++trace_sequence,
                    static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count()),
                    event,
                    item.ticket,
                    item.asset_id,
                    item.generation,
                    item.worker,
                    item.bytes_read,
                    stats.buffer_bytes};
        if (trace_capacity == 0) {
            ++stats.trace_dropped;
            return;
        }
        if (trace.size() == trace_capacity) {
            trace.pop_front();
            ++stats.trace_dropped;
        }
        trace.push_back(std::move(entry));
    }

    void remember(const Snapshot &item) {
        if (history_capacity == 0) {
            ++stats.history_dropped;
            return;
        }
        if (history.size() == history_capacity) {
            history.pop_front();
            ++stats.history_dropped;
        }
        history.push_back(item);
    }
};

struct Job {
    Snapshot snapshot;
    Asset asset;
    std::chrono::steady_clock::time_point enqueued;
    bool cancellation_requested = false;
    Status cancellation_status = Status::cancelled;
    bool gate_triggered = false;
    std::shared_ptr<Buffer> result;
};

struct State : std::enable_shared_from_this<State> {
    std::filesystem::path root;
    Config config;
    std::shared_ptr<Accounting> accounting;
    std::unordered_map<std::string, Asset> catalog;
    std::unordered_map<std::string, std::uint64_t> generations;
    std::unordered_map<std::uint64_t, std::shared_ptr<Job>> active;
    std::deque<std::shared_ptr<Job>> queue;
    std::vector<std::thread> workers;
    std::mutex shutdown_mutex;
    std::uint64_t next_ticket = 0;
    bool stopping = false;

    State(std::filesystem::path directory, std::vector<Asset> assets, Config settings)
        : root(std::filesystem::weakly_canonical(std::move(directory))), config(settings),
          accounting(std::make_shared<Accounting>(settings)) {
        if (config.workers == 0 || config.workers > 64 || config.buffer_budget == 0 ||
            config.max_outstanding == 0 || config.chunk_bytes == 0 ||
            config.chunk_bytes > 16 * 1024 * 1024 || config.priority_aging.count() <= 0) {
            throw std::invalid_argument("invalid runtime capacity or worker configuration");
        }
        for (auto &entry : assets) {
            if (entry.id.empty() || entry.id.size() > 200 || entry.path.empty() ||
                entry.path.is_absolute())
                throw std::invalid_argument("asset identifier/path must be nonempty and relative");
            for (const auto &component : entry.path)
                if (component == "..")
                    throw std::invalid_argument("parent traversal is not an asset path");
            if (entry.sha256.size() != 64 ||
                !std::all_of(entry.sha256.begin(), entry.sha256.end(),
                             [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
                throw std::invalid_argument("invalid SHA-256 metadata");
            entry.path = std::filesystem::weakly_canonical(root / entry.path);
            const auto mismatch =
                std::mismatch(root.begin(), root.end(), entry.path.begin(), entry.path.end());
            if (mismatch.first != root.end())
                throw std::invalid_argument("asset resolves outside root");
            if (!catalog.emplace(entry.id, entry).second)
                throw std::invalid_argument("duplicate asset identifier");
            generations.emplace(entry.id, 1);
        }
    }

    void start() {
        try {
            for (std::size_t i = 0; i < config.workers; ++i)
                workers.emplace_back(
                    [self = shared_from_this(), i] { self->work(static_cast<int>(i)); });
        } catch (...) {
            stop();
            throw;
        }
    }

    void finish(const std::shared_ptr<Job> &job, Status status, std::string reason = {}) {
        job->snapshot.status = status;
        job->snapshot.reason = std::move(reason);
        if (active.erase(job->snapshot.ticket) > 0)
            --accounting->stats.outstanding;
        if (status == Status::cancelled)
            ++accounting->stats.cancelled;
        if (status == Status::stale)
            ++accounting->stats.stale;
        if (status == Status::failed)
            ++accounting->stats.failed;
        accounting->record(to_string(status), job->snapshot);
        accounting->remember(job->snapshot);
        accounting->changed.notify_all();
    }

    std::shared_ptr<Job> select() {
        if (config.dispatch_paused)
            return {};
        auto best = queue.end();
        int best_priority = std::numeric_limits<int>::max();
        const auto now = std::chrono::steady_clock::now();
        for (auto it = queue.begin(); it != queue.end(); ++it) {
            const auto &job = *it;
            if (job->asset.bytes > config.buffer_budget - accounting->stats.buffer_bytes)
                continue;
            const auto waited =
                std::chrono::duration_cast<std::chrono::milliseconds>(now - job->enqueued);
            const auto age = std::min<std::int64_t>(20, waited.count() / config.priority_aging.count());
            const int effective = std::max(0, job->snapshot.priority - static_cast<int>(age));
            if (best == queue.end() || effective < best_priority) {
                best = it;
                best_priority = effective;
            }
        }
        if (best == queue.end())
            return {};
        auto result = *best;
        queue.erase(best);
        return result;
    }

    bool wait_gate(std::unique_lock<std::mutex> &lock, const std::shared_ptr<Job> &job,
                   bool publication) {
        accounting->changed.wait(lock, [&] {
            return stopping || job->cancellation_requested ||
                   !(publication ? config.publication_paused : config.io_paused);
        });
        return !stopping && !job->cancellation_requested;
    }

    void work(int worker) {
        while (true) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock lock(accounting->mutex);
                accounting->changed.wait(lock,
                                         [&] { return stopping || static_cast<bool>(job = select()); });
                if (stopping)
                    return;
                job->snapshot.status = Status::reading;
                job->snapshot.worker = worker;
                accounting->stats.buffer_bytes += job->asset.bytes;
                accounting->stats.peak_buffer_bytes =
                    std::max(accounting->stats.peak_buffer_bytes, accounting->stats.buffer_bytes);
                accounting->record("read_start", job->snapshot);
                accounting->changed.notify_all();
            }
            std::shared_ptr<Buffer> buffer;
            bool buffer_constructed = false;
            std::string failure;
            bool cancelled = false;
            try {
                auto *allocated = new Buffer(accounting, job->snapshot, job->asset.bytes);
                buffer_constructed = true;
                buffer = std::shared_ptr<Buffer>(allocated);
                if (!std::filesystem::is_regular_file(job->asset.path))
                    throw std::runtime_error("asset is not a readable regular file");
                if (std::filesystem::file_size(job->asset.path) != job->asset.bytes)
                    throw std::runtime_error("file size differs from manifest");
                std::ifstream input(job->asset.path, std::ios::binary);
                if (!input)
                    throw std::runtime_error("file open failed");
                std::size_t offset = 0;
                while (offset < job->asset.bytes) {
                    {
                        std::unique_lock lock(accounting->mutex);
                        if (!wait_gate(lock, job, false)) {
                            cancelled = true;
                            break;
                        }
                    }
                    const auto count = std::min(config.chunk_bytes, job->asset.bytes - offset);
                    input.read(reinterpret_cast<char *>(buffer->data_.data() + offset),
                               static_cast<std::streamsize>(count));
                    const auto received = static_cast<std::size_t>(input.gcount());
                    offset += received;
                    {
                        std::lock_guard lock(accounting->mutex);
                        job->snapshot.bytes_read = offset;
                        accounting->stats.actual_bytes_read += received;
                        if (offset == job->asset.bytes || offset % (256 * 1024) < count)
                            accounting->record("read_progress", job->snapshot);
                        if (!job->gate_triggered && config.pause_after_bytes_for_test != 0 &&
                            offset >= config.pause_after_bytes_for_test) {
                            job->gate_triggered = true;
                            config.io_paused = true;
                            accounting->record("test_gate", job->snapshot);
                        }
                        accounting->changed.notify_all();
                    }
                    if (received != count)
                        throw std::runtime_error("file truncated during read");
                }
                if (!cancelled) {
                    char extra{};
                    if (input.get(extra))
                        throw std::runtime_error("file grew during read");
                    if (!input.eof())
                        throw std::runtime_error("filesystem read failed");
                    buffer->digest_ = asset::sha256(buffer->data_);
                    if (buffer->digest_ != job->asset.sha256)
                        throw std::runtime_error("SHA-256 integrity mismatch");
                }
            } catch (const std::exception &error) {
                failure = error.what();
                if (!buffer_constructed) {
                    // A failed vector allocation never constructed a Buffer destructor.
                    std::lock_guard lock(accounting->mutex);
                    accounting->stats.buffer_bytes -= job->asset.bytes;
                    accounting->changed.notify_all();
                }
            }
            {
                std::unique_lock lock(accounting->mutex);
                if (failure.empty() && !cancelled && !job->cancellation_requested && !stopping)
                    cancelled = !wait_gate(lock, job, true);
                if (generations.at(job->asset.id) != job->snapshot.generation) {
                    finish(job, Status::stale, "asset generation invalidated");
                } else if (cancelled || stopping || job->cancellation_requested) {
                    finish(job, job->cancellation_status,
                           stopping ? "runtime shutdown" : "request cancelled");
                } else if (!failure.empty()) {
                    finish(job, Status::failed, failure);
                } else {
                    job->result = buffer;
                    job->snapshot.status = Status::ready;
                    ++accounting->stats.completed;
                    accounting->record("ready", job->snapshot);
                    accounting->changed.notify_all();
                }
            }
            // Destroy rejected/partial buffers only outside Accounting::mutex.
            buffer.reset();
        }
    }

    void stop() {
        std::lock_guard shutdown_lock(shutdown_mutex);
        std::vector<std::shared_ptr<Buffer>> discarded;
        {
            std::lock_guard lock(accounting->mutex);
            if (!stopping) {
                stopping = true;
                std::vector<std::shared_ptr<Job>> jobs;
                for (const auto &[id, job] : active) {
                    (void)id;
                    jobs.push_back(job);
                }
                queue.clear();
                for (const auto &job : jobs) {
                    job->cancellation_requested = true;
                    if (job->snapshot.status == Status::reading)
                        continue;
                    if (job->result)
                        discarded.push_back(std::move(job->result));
                    finish(job, Status::cancelled, "runtime shutdown");
                }
                accounting->record("shutdown", {});
            }
            accounting->changed.notify_all();
        }
        discarded.clear();
        for (auto &worker : workers)
            if (worker.joinable())
                worker.join();
    }
};

} // namespace detail

Buffer::Buffer(std::shared_ptr<detail::Accounting> accounting, const Snapshot &job, std::size_t size)
    : accounting_(std::move(accounting)), data_(size), asset_id_(job.asset_id), ticket_(job.ticket),
      generation_(job.generation), worker_(job.worker), reservation_(size) {}

Buffer::~Buffer() {
    // Free payload storage before returning its capacity to another worker.
    std::vector<std::uint8_t>().swap(data_);
    std::lock_guard lock(accounting_->mutex);
    accounting_->stats.buffer_bytes -= reservation_;
    Snapshot item;
    item.ticket = ticket_;
    item.asset_id = asset_id_;
    item.generation = generation_;
    item.worker = worker_;
    accounting_->record("buffer_released", item);
    accounting_->changed.notify_all();
}

Runtime::Runtime(std::filesystem::path root, std::vector<Asset> catalog, Config config)
    : state_(std::make_shared<detail::State>(std::move(root), std::move(catalog), config)) {
    state_->start();
}

Runtime::~Runtime() {
    shutdown();
}

Ticket Runtime::submit(const std::string &asset_id, int priority) {
    return submit_for(asset_id, priority, std::chrono::milliseconds(0));
}

Ticket Runtime::submit_for(const std::string &asset_id, int priority,
                           std::chrono::milliseconds timeout) {
    const auto &state = state_;
    auto &accounting = *state->accounting;
    std::unique_lock lock(accounting.mutex);
    auto job = std::make_shared<detail::Job>();
    job->snapshot.ticket = ++state->next_ticket;
    job->snapshot.asset_id = asset_id;
    job->snapshot.priority = priority;
    job->snapshot.status = Status::rejected;
    Ticket ticket;
    ticket.job_ = job;
    ticket.accounting_ = state->accounting;
    auto reject = [&](const std::string &reason) {
        job->snapshot.reason = reason;
        ++accounting.stats.rejected;
        accounting.record("rejected", job->snapshot);
        accounting.remember(job->snapshot);
        return ticket;
    };
    const auto entry = state->catalog.find(asset_id);
    if (entry == state->catalog.end())
        return reject("unknown asset identifier");
    if (priority < 0 || priority > 20)
        return reject("priority must be 0 through 20");
    if (entry->second.bytes > state->config.buffer_budget)
        return reject("asset exceeds entire buffer budget");
    if (timeout.count() > 0)
        accounting.changed.wait_for(lock, timeout, [&] {
            return state->stopping || accounting.stats.outstanding < state->config.max_outstanding;
        });
    if (state->stopping)
        return reject("runtime shutdown");
    if (accounting.stats.outstanding >= state->config.max_outstanding)
        return reject("outstanding job capacity reached");
    job->asset = entry->second;
    job->snapshot.expected_bytes = job->asset.bytes;
    job->snapshot.generation = state->generations.at(asset_id);
    job->snapshot.status = Status::queued;
    job->enqueued = std::chrono::steady_clock::now();
    state->active.emplace(job->snapshot.ticket, job);
    state->queue.push_back(job);
    ++accounting.stats.outstanding;
    ++accounting.stats.accepted;
    accounting.record("queued", job->snapshot);
    accounting.changed.notify_all();
    return ticket;
}

Snapshot Runtime::inspect(const Ticket &ticket) const {
    if (!ticket.job_ || ticket.accounting_ != state_->accounting)
        throw std::invalid_argument("foreign or empty ticket");
    std::lock_guard lock(state_->accounting->mutex);
    return ticket.job_->snapshot;
}

bool Runtime::wait(const Ticket &ticket, std::chrono::milliseconds timeout) const {
    if (!ticket.job_ || ticket.accounting_ != state_->accounting)
        throw std::invalid_argument("foreign or empty ticket");
    std::unique_lock lock(state_->accounting->mutex);
    return state_->accounting->changed.wait_for(lock, timeout, [&] {
        const auto status = ticket.job_->snapshot.status;
        return status != Status::queued && status != Status::reading;
    });
}

Lease Runtime::take(const Ticket &ticket) {
    if (!ticket.job_ || ticket.accounting_ != state_->accounting)
        throw std::invalid_argument("foreign or empty ticket");
    std::lock_guard lock(state_->accounting->mutex);
    if (ticket.job_->snapshot.status != Status::ready)
        return {};
    Lease result = std::move(ticket.job_->result);
    state_->finish(ticket.job_, Status::taken);
    return result;
}

bool Runtime::cancel(const Ticket &ticket) {
    if (!ticket.job_ || ticket.accounting_ != state_->accounting)
        throw std::invalid_argument("foreign or empty ticket");
    std::shared_ptr<Buffer> discarded;
    {
        std::lock_guard lock(state_->accounting->mutex);
        const auto &job = ticket.job_;
        if (job->cancellation_requested ||
            (job->snapshot.status != Status::queued && job->snapshot.status != Status::reading &&
             job->snapshot.status != Status::ready))
            return false;
        job->cancellation_requested = true;
        state_->accounting->record("cancel_requested", job->snapshot);
        if (job->snapshot.status != Status::reading) {
            std::erase(state_->queue, job);
            discarded = std::move(job->result);
            state_->finish(job, Status::cancelled, "request cancelled");
        }
        state_->accounting->changed.notify_all();
    }
    return true;
}

std::uint64_t Runtime::invalidate(const std::string &asset_id) {
    std::vector<std::shared_ptr<Buffer>> discarded;
    std::uint64_t generation;
    {
        std::lock_guard lock(state_->accounting->mutex);
        const auto entry = state_->generations.find(asset_id);
        if (entry == state_->generations.end())
            throw std::invalid_argument("unknown asset identifier");
        generation = ++entry->second;
        std::vector<std::shared_ptr<detail::Job>> jobs;
        for (const auto &[id, job] : state_->active) {
            (void)id;
            if (job->asset.id == asset_id)
                jobs.push_back(job);
        }
        for (const auto &job : jobs) {
            job->cancellation_requested = true;
            job->cancellation_status = Status::stale;
            state_->accounting->record("generation_invalidated", job->snapshot);
            if (job->snapshot.status != Status::reading) {
                std::erase(state_->queue, job);
                if (job->result)
                    discarded.push_back(std::move(job->result));
                state_->finish(job, Status::stale, "asset generation invalidated");
            }
        }
        state_->accounting->changed.notify_all();
    }
    return generation;
}

bool Runtime::is_current(const Ticket &ticket) const {
    if (!ticket.job_ || ticket.accounting_ != state_->accounting)
        throw std::invalid_argument("foreign or empty ticket");
    std::lock_guard lock(state_->accounting->mutex);
    const auto found = state_->generations.find(ticket.job_->snapshot.asset_id);
    return found != state_->generations.end() && ticket.job_->snapshot.generation == found->second;
}

void Runtime::set_dispatch_paused(bool value) {
    std::lock_guard lock(state_->accounting->mutex);
    state_->config.dispatch_paused = value;
    state_->accounting->changed.notify_all();
}
void Runtime::set_io_paused(bool value) {
    std::lock_guard lock(state_->accounting->mutex);
    state_->config.io_paused = value;
    state_->accounting->changed.notify_all();
}
void Runtime::set_publication_paused(bool value) {
    std::lock_guard lock(state_->accounting->mutex);
    state_->config.publication_paused = value;
    state_->accounting->changed.notify_all();
}
void Runtime::shutdown() {
    if (state_)
        state_->stop();
}
Statistics Runtime::statistics() const {
    std::lock_guard lock(state_->accounting->mutex);
    return state_->accounting->stats;
}
std::vector<Trace> Runtime::trace() const {
    std::lock_guard lock(state_->accounting->mutex);
    return {state_->accounting->trace.begin(), state_->accounting->trace.end()};
}
std::vector<Snapshot> Runtime::history() const {
    std::lock_guard lock(state_->accounting->mutex);
    return {state_->accounting->history.begin(), state_->accounting->history.end()};
}

} // namespace asset
