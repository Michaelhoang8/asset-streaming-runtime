#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace asset {

struct Asset {
    std::string id;
    std::filesystem::path path;
    std::size_t bytes{};
    std::string sha256;
    std::string origin;
};

enum class Status { queued, reading, ready, taken, cancelled, stale, failed, rejected };
std::string to_string(Status status);

struct Config {
    std::size_t workers = 3;
    std::size_t buffer_budget = 8 * 1024 * 1024;
    std::size_t max_outstanding = 16;
    std::size_t trace_capacity = 4096;
    std::size_t history_capacity = 128;
    std::size_t chunk_bytes = 64 * 1024;
    std::chrono::milliseconds priority_aging{250};
    bool dispatch_paused = false;
    bool io_paused = false;
    bool publication_paused = false;
    // Deterministic fault-injection gate; disabled during ordinary performance runs.
    std::size_t pause_after_bytes_for_test = 0;
};

struct Snapshot {
    std::uint64_t ticket{};
    std::string asset_id;
    std::uint64_t generation{};
    int priority{};
    Status status = Status::rejected;
    std::size_t bytes_read{};
    std::size_t expected_bytes{};
    int worker = -1;
    std::string reason;
};

struct Trace {
    std::uint64_t sequence{};
    std::uint64_t at_us{};
    std::string event;
    std::uint64_t ticket{};
    std::string asset_id;
    std::uint64_t generation{};
    int worker = -1;
    std::size_t bytes_read{};
    std::size_t buffer_bytes{};
};

struct Statistics {
    std::size_t buffer_bytes{};
    std::size_t peak_buffer_bytes{};
    std::size_t outstanding{};
    std::size_t accepted{};
    std::size_t rejected{};
    std::size_t completed{};
    std::size_t cancelled{};
    std::size_t stale{};
    std::size_t failed{};
    std::size_t actual_bytes_read{};
    std::size_t trace_dropped{};
    std::size_t history_dropped{};
};

namespace detail {
struct Accounting;
struct Job;
struct State;
} // namespace detail

class Ticket {
  public:
    Ticket() = default;
    [[nodiscard]] bool valid() const noexcept {
        return static_cast<bool>(job_);
    }

  private:
    std::shared_ptr<detail::Job> job_;
    std::shared_ptr<detail::Accounting> accounting_;
    friend class Runtime;
};

class Buffer {
  public:
    ~Buffer();
    Buffer(const Buffer &) = delete;
    Buffer &operator=(const Buffer &) = delete;
    [[nodiscard]] const std::vector<std::uint8_t> &bytes() const noexcept {
        return data_;
    }
    [[nodiscard]] const std::string &digest() const noexcept {
        return digest_;
    }
    [[nodiscard]] std::uint64_t generation() const noexcept {
        return generation_;
    }

  private:
    Buffer(std::shared_ptr<detail::Accounting>, const Snapshot &, std::size_t);
    std::shared_ptr<detail::Accounting> accounting_;
    std::vector<std::uint8_t> data_;
    std::string digest_;
    std::string asset_id_;
    std::uint64_t ticket_{};
    std::uint64_t generation_{};
    int worker_ = -1;
    std::size_t reservation_{};
    friend struct detail::State;
};

using Lease = std::shared_ptr<const Buffer>;

class Runtime {
  public:
    Runtime(std::filesystem::path root, std::vector<Asset> catalog, Config config = {});
    ~Runtime();
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;
    Ticket submit(const std::string &asset_id, int priority = 10);
    Ticket submit_for(const std::string &asset_id, int priority, std::chrono::milliseconds timeout);
    [[nodiscard]] Snapshot inspect(const Ticket &) const;
    [[nodiscard]] bool wait(const Ticket &, std::chrono::milliseconds timeout) const;
    Lease take(const Ticket &);
    bool cancel(const Ticket &);
    std::uint64_t invalidate(const std::string &asset_id);
    [[nodiscard]] bool is_current(const Ticket &) const;
    void set_dispatch_paused(bool);
    void set_io_paused(bool);
    void set_publication_paused(bool);
    void shutdown();
    [[nodiscard]] Statistics statistics() const;
    [[nodiscard]] std::vector<Trace> trace() const;
    [[nodiscard]] std::vector<Snapshot> history() const;

  private:
    std::shared_ptr<detail::State> state_;
};

std::string sha256(const std::vector<std::uint8_t> &bytes);
std::string sha256_file(const std::filesystem::path &path);

} // namespace asset
