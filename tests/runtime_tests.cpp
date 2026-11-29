#include "asset/runtime.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
#define CHECK(expression)                                                                               \
    do {                                                                                                \
        if (!(expression))                                                                              \
            throw std::runtime_error(std::string("check failed: ") + #expression);                      \
    } while (false)

struct Fixture {
    std::filesystem::path root;
    Fixture() {
        static std::atomic<unsigned> counter{};
        root = std::filesystem::temp_directory_path() /
               ("asset-runtime-test-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(counter++));
        CHECK(std::filesystem::create_directory(root));
    }
    ~Fixture() {
        std::error_code error;
        if (root.parent_path() == std::filesystem::temp_directory_path() &&
            root.filename().string().starts_with("asset-runtime-test-"))
            std::filesystem::remove_all(root, error);
    }
    asset::Asset file(const std::string &id, std::size_t size, std::uint8_t value = 37) {
        std::vector<std::uint8_t> bytes(size, value);
        std::ofstream output(root / (id + ".bin"), std::ios::binary);
        output.write(reinterpret_cast<const char *>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
        output.close();
        return {id, id + ".bin", size, asset::sha256(bytes), "generated-test-fixture"};
    }
};

void until(const std::function<bool()> &predicate) {
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline)
            throw std::runtime_error("timed out waiting for invariant");
        std::this_thread::sleep_for(1ms);
    }
}

asset::Lease ready(asset::Runtime &runtime, const asset::Ticket &ticket) {
    CHECK(runtime.wait(ticket, 3s));
    CHECK(runtime.inspect(ticket).status == asset::Status::ready);
    auto lease = runtime.take(ticket);
    CHECK(lease);
    return lease;
}

void throws(const std::function<void()> &function) {
    bool threw = false;
    try {
        function();
    } catch (const std::invalid_argument &) {
        threw = true;
    }
    CHECK(threw);
}

void valid_read_and_single_take() {
    Fixture f;
    auto item = f.file("valid", 12001);
    asset::Runtime runtime(f.root, {item});
    auto ticket = runtime.submit(item.id);
    auto lease = ready(runtime, ticket);
    CHECK(lease->bytes().size() == item.bytes);
    CHECK(lease->bytes()[91] == 37);
    CHECK(lease->digest() == item.sha256);
    CHECK(!runtime.take(ticket));
    CHECK(runtime.statistics().outstanding == 0);
    lease.reset();
    until([&] { return runtime.statistics().buffer_bytes == 0; });
}

void empty_file_is_valid() {
    Fixture f;
    auto item = f.file("empty", 0);
    asset::Runtime runtime(f.root, {item});
    auto lease = ready(runtime, runtime.submit(item.id));
    CHECK(lease->bytes().empty());
    CHECK(lease->digest() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

void size_mismatch_fails_before_read() {
    Fixture f;
    auto item = f.file("size", 42);
    item.bytes = 43;
    asset::Runtime runtime(f.root, {item});
    auto ticket = runtime.submit(item.id);
    CHECK(runtime.wait(ticket, 3s));
    CHECK(runtime.inspect(ticket).status == asset::Status::failed);
    CHECK(runtime.statistics().actual_bytes_read == 0);
    until([&] { return runtime.statistics().buffer_bytes == 0; });
}

void corrupt_file_never_publishes() {
    Fixture f;
    auto item = f.file("hash", 42000);
    f.file("hash", 42000, 99);
    asset::Runtime runtime(f.root, {item});
    auto ticket = runtime.submit(item.id);
    CHECK(runtime.wait(ticket, 3s));
    CHECK(runtime.inspect(ticket).status == asset::Status::failed);
    CHECK(runtime.inspect(ticket).reason.find("SHA-256") != std::string::npos);
    CHECK(!runtime.take(ticket));
}

void missing_file_releases_reservation() {
    Fixture f;
    auto item = f.file("missing", 4000);
    std::filesystem::remove(f.root / item.path);
    asset::Runtime runtime(f.root, {item});
    auto ticket = runtime.submit(item.id);
    CHECK(runtime.wait(ticket, 3s));
    CHECK(runtime.inspect(ticket).status == asset::Status::failed);
    until([&] { return runtime.statistics().buffer_bytes == 0; });
}

void capacity_is_nonblocking_and_recoverable() {
    Fixture f;
    auto item = f.file("capacity", 12);
    asset::Config c;
    c.max_outstanding = 2;
    c.dispatch_paused = true;
    asset::Runtime runtime(f.root, {item}, c);
    auto a = runtime.submit(item.id);
    auto b = runtime.submit(item.id);
    auto rejected = runtime.submit(item.id);
    CHECK(runtime.inspect(rejected).status == asset::Status::rejected);
    CHECK(runtime.statistics().outstanding == 2);
    CHECK(runtime.cancel(a));
    CHECK(runtime.inspect(runtime.submit(item.id)).status == asset::Status::queued);
    CHECK(runtime.cancel(b));
}

void concurrent_admission_never_exceeds_bound() {
    Fixture f;
    auto item = f.file("concurrent", 8);
    asset::Config c;
    c.max_outstanding = 7;
    c.dispatch_paused = true;
    asset::Runtime runtime(f.root, {item}, c);
    std::vector<std::thread> threads;
    std::atomic<int> accepted{}, rejected{};
    for (int i = 0; i < 32; ++i)
        threads.emplace_back([&] {
            auto ticket = runtime.submit(item.id);
            if (runtime.inspect(ticket).status == asset::Status::queued)
                ++accepted;
            else
                ++rejected;
        });
    for (auto &thread : threads)
        thread.join();
    CHECK(accepted == 7);
    CHECK(rejected == 25);
    CHECK(runtime.statistics().outstanding == 7);
}

void priority_then_fifo() {
    Fixture f;
    auto low = f.file("low", 100), high1 = f.file("high1", 100), high2 = f.file("high2", 100);
    asset::Config c;
    c.workers = 1;
    c.dispatch_paused = true;
    asset::Runtime runtime(f.root, {low, high1, high2}, c);
    auto a = runtime.submit(low.id, 20), b = runtime.submit(high1.id, 0),
         d = runtime.submit(high2.id, 0);
    runtime.set_dispatch_paused(false);
    auto x = ready(runtime, a), y = ready(runtime, b), z = ready(runtime, d);
    std::vector<std::string> starts;
    for (const auto &event : runtime.trace())
        if (event.event == "read_start")
            starts.push_back(event.asset_id);
    CHECK((starts == std::vector<std::string>{"high1", "high2", "low"}));
}

void aging_promotes_old_background_work() {
    Fixture f;
    auto old = f.file("old", 100), fresh = f.file("fresh", 100);
    asset::Config c;
    c.workers = 1;
    c.dispatch_paused = true;
    c.priority_aging = 1ms;
    asset::Runtime runtime(f.root, {old, fresh}, c);
    auto a = runtime.submit(old.id, 20);
    std::this_thread::sleep_for(25ms);
    auto b = runtime.submit(fresh.id, 0);
    runtime.set_dispatch_paused(false);
    auto x = ready(runtime, a), y = ready(runtime, b);
    std::vector<std::string> starts;
    for (const auto &e : runtime.trace())
        if (e.event == "read_start")
            starts.push_back(e.asset_id);
    CHECK(starts.front() == "old");
}

void queued_cancellation_never_reads() {
    Fixture f;
    auto item = f.file("queued", 100);
    asset::Config c;
    c.dispatch_paused = true;
    asset::Runtime runtime(f.root, {item}, c);
    auto ticket = runtime.submit(item.id);
    CHECK(runtime.cancel(ticket));
    CHECK(!runtime.cancel(ticket));
    CHECK(runtime.wait(ticket, 1ms));
    CHECK(runtime.inspect(ticket).status == asset::Status::cancelled);
    CHECK(runtime.statistics().actual_bytes_read == 0);
}

void cancel_after_first_real_chunk() {
    Fixture f;
    auto item = f.file("partial", 256 * 1024);
    asset::Config c;
    c.workers = 1;
    c.pause_after_bytes_for_test = 64 * 1024;
    asset::Runtime runtime(f.root, {item}, c);
    auto ticket = runtime.submit(item.id);
    until([&] { return runtime.inspect(ticket).bytes_read == 64 * 1024; });
    CHECK(runtime.cancel(ticket));
    CHECK(runtime.wait(ticket, 3s));
    CHECK(runtime.inspect(ticket).status == asset::Status::cancelled);
    CHECK(runtime.statistics().actual_bytes_read == 64 * 1024);
    CHECK(!runtime.take(ticket));
    until([&] { return runtime.statistics().buffer_bytes == 0; });
}

void cancel_ready_completion_releases_payload() {
    Fixture f;
    auto item = f.file("ready", 1000);
    asset::Runtime runtime(f.root, {item});
    auto ticket = runtime.submit(item.id);
    CHECK(runtime.wait(ticket, 3s));
    CHECK(runtime.cancel(ticket));
    CHECK(runtime.inspect(ticket).status == asset::Status::cancelled);
    CHECK(!runtime.take(ticket));
    until([&] { return runtime.statistics().buffer_bytes == 0; });
}

void cancellation_at_publication_gate() {
    Fixture f;
    auto item = f.file("publish", 10000);
    asset::Config c;
    c.publication_paused = true;
    asset::Runtime runtime(f.root, {item}, c);
    auto ticket = runtime.submit(item.id);
    until([&] { return runtime.inspect(ticket).bytes_read == item.bytes; });
    CHECK(runtime.cancel(ticket));
    CHECK(runtime.wait(ticket, 3s));
    CHECK(runtime.inspect(ticket).status == asset::Status::cancelled);
    CHECK(runtime.statistics().completed == 0);
}

void stale_generation_cannot_publish() {
    Fixture f;
    auto item = f.file("generation", 18000);
    asset::Config c;
    c.publication_paused = true;
    asset::Runtime runtime(f.root, {item}, c);
    auto old = runtime.submit(item.id);
    until([&] { return runtime.inspect(old).bytes_read == item.bytes; });
    CHECK(runtime.invalidate(item.id) == 2);
    auto fresh = runtime.submit(item.id);
    runtime.set_publication_paused(false);
    CHECK(runtime.wait(old, 3s));
    CHECK(runtime.inspect(old).status == asset::Status::stale);
    CHECK(!runtime.take(old));
    auto lease = ready(runtime, fresh);
    CHECK(lease->generation() == 2);
    CHECK(!runtime.is_current(old));
    CHECK(runtime.is_current(fresh));
}

void invalidating_ready_completion_fences_take() {
    Fixture f;
    auto item = f.file("ready-generation", 1000);
    asset::Runtime runtime(f.root, {item});
    auto old = runtime.submit(item.id);
    CHECK(runtime.wait(old, 3s));
    runtime.invalidate(item.id);
    CHECK(runtime.inspect(old).status == asset::Status::stale);
    CHECK(!runtime.take(old));
    auto fresh = runtime.submit(item.id);
    auto lease = ready(runtime, fresh);
    CHECK(lease->generation() == 2);
}

void old_client_lease_is_immutable_but_not_current() {
    Fixture f;
    auto item = f.file("leased-generation", 1000);
    asset::Runtime runtime(f.root, {item});
    auto old = runtime.submit(item.id);
    auto old_lease = ready(runtime, old);
    runtime.invalidate(item.id);
    CHECK(!runtime.is_current(old));
    auto fresh = runtime.submit(item.id);
    auto fresh_lease = ready(runtime, fresh);
    CHECK(old_lease->generation() == 1);
    CHECK(fresh_lease->generation() == 2);
    CHECK(old_lease->bytes() == fresh_lease->bytes());
}

void retained_lease_applies_backpressure_without_reserving_more() {
    Fixture f;
    auto a = f.file("lease-a", 1024), b = f.file("lease-b", 1024);
    asset::Config c;
    c.buffer_budget = 1024;
    c.workers = 3;
    asset::Runtime runtime(f.root, {a, b}, c);
    auto lease = ready(runtime, runtime.submit(a.id));
    auto blocked = runtime.submit(b.id);
    CHECK(!runtime.wait(blocked, 20ms));
    CHECK(runtime.inspect(blocked).status == asset::Status::queued);
    CHECK(runtime.statistics().peak_buffer_bytes <= 1024);
    lease.reset();
    auto recovered = ready(runtime, blocked);
    CHECK(recovered->bytes().size() == 1024);
}

void shutdown_wakes_memory_waiters_and_preserves_client_lease() {
    Fixture f;
    auto a = f.file("shutdown-a", 1024), b = f.file("shutdown-b", 1024);
    asset::Config c;
    c.buffer_budget = 1024;
    asset::Runtime runtime(f.root, {a, b}, c);
    auto lease = ready(runtime, runtime.submit(a.id));
    auto pending = runtime.submit(b.id);
    runtime.shutdown();
    CHECK(runtime.inspect(pending).status == asset::Status::cancelled);
    CHECK(lease->bytes().size() == 1024);
    CHECK(runtime.statistics().buffer_bytes == 1024);
    lease.reset();
    CHECK(runtime.statistics().buffer_bytes == 0);
}

void shutdown_wakes_blocked_submitter_and_paused_reader() {
    Fixture f;
    auto item = f.file("shutdown-reader", 2048);
    asset::Config c;
    c.max_outstanding = 1;
    c.io_paused = true;
    asset::Runtime runtime(f.root, {item}, c);
    auto active = runtime.submit(item.id);
    until([&] { return runtime.inspect(active).status == asset::Status::reading; });
    auto blocked = std::async(std::launch::async, [&] { return runtime.submit_for(item.id, 10, 10s); });
    runtime.shutdown();
    CHECK(blocked.wait_for(1s) == std::future_status::ready);
    auto rejected = blocked.get();
    CHECK(runtime.inspect(rejected).reason == "runtime shutdown");
    CHECK(runtime.inspect(active).status == asset::Status::cancelled);
    CHECK(runtime.statistics().buffer_bytes == 0);
}

void trace_and_history_are_bounded() {
    Fixture f;
    auto item = f.file("bounded", 128);
    asset::Config c;
    c.trace_capacity = 8;
    c.history_capacity = 3;
    asset::Runtime runtime(f.root, {item}, c);
    for (int i = 0; i < 25; ++i) {
        auto lease = ready(runtime, runtime.submit(item.id));
        lease.reset();
        until([&] { return runtime.statistics().buffer_bytes == 0; });
    }
    CHECK(runtime.trace().size() == 8);
    CHECK(runtime.history().size() == 3);
    CHECK(runtime.statistics().trace_dropped > 0);
    CHECK(runtime.statistics().history_dropped == 22);
    auto trace = runtime.trace();
    for (std::size_t i = 1; i < trace.size(); ++i)
        CHECK(trace[i - 1].sequence < trace[i].sequence);
}

void repeated_cancel_does_not_fill_hidden_queue() {
    Fixture f;
    auto item = f.file("cancel-repeat", 8);
    asset::Config c;
    c.dispatch_paused = true;
    c.max_outstanding = 1;
    c.trace_capacity = 10;
    c.history_capacity = 5;
    asset::Runtime runtime(f.root, {item}, c);
    for (int i = 0; i < 500; ++i) {
        auto ticket = runtime.submit(item.id);
        CHECK(runtime.inspect(ticket).status == asset::Status::queued);
        CHECK(runtime.cancel(ticket));
    }
    CHECK(runtime.statistics().outstanding == 0);
    CHECK(runtime.history().size() == 5);
    runtime.set_dispatch_paused(false);
    auto lease = ready(runtime, runtime.submit(item.id));
}

void invalid_configuration_and_catalog_are_rejected() {
    Fixture f;
    auto item = f.file("config", 10);
    asset::Config c;
    c.workers = 0;
    throws([&] { asset::Runtime runtime(f.root, {item}, c); });
    c = {};
    c.chunk_bytes = 0;
    throws([&] { asset::Runtime runtime(f.root, {item}, c); });
    auto escape = item;
    escape.path = "../outside.bin";
    throws([&] { asset::Runtime runtime(f.root, {escape}); });
    escape.path = f.root / item.path;
    throws([&] { asset::Runtime runtime(f.root, {escape}); });
    throws([&] { asset::Runtime runtime(f.root, {item, item}); });
    item.sha256 = "not-a-digest";
    throws([&] { asset::Runtime runtime(f.root, {item}); });
}

void unknown_assets_and_invalid_priorities_are_rejected() {
    Fixture f;
    auto item = f.file("known", 10);
    asset::Runtime runtime(f.root, {item});
    CHECK(runtime.inspect(runtime.submit("unknown")).status == asset::Status::rejected);
    CHECK(runtime.inspect(runtime.submit(item.id, -1)).status == asset::Status::rejected);
    CHECK(runtime.inspect(runtime.submit(item.id, 21)).status == asset::Status::rejected);
    CHECK(runtime.statistics().accepted == 0);
}

void foreign_and_empty_tickets_are_rejected() {
    Fixture f;
    auto item = f.file("foreign", 10);
    asset::Runtime first(f.root, {item}), second(f.root, {item});
    auto ticket = first.submit(item.id);
    throws([&] { (void)second.inspect(ticket); });
    throws([&] { second.cancel(ticket); });
    throws([&] { (void)first.inspect({}); });
}

void lease_outlives_runtime_safely() {
    Fixture f;
    auto item = f.file("lifetime", 1024);
    asset::Lease lease;
    {
        asset::Runtime runtime(f.root, {item});
        lease = ready(runtime, runtime.submit(item.id));
    }
    CHECK(lease->bytes().size() == 1024);
    CHECK(lease->digest() == item.sha256);
    lease.reset();
}

void file_truncation_during_read_is_detected() {
    Fixture f;
    auto item = f.file("truncate", 256 * 1024);
    asset::Config c;
    c.workers = 1;
    c.pause_after_bytes_for_test = 64 * 1024;
    asset::Runtime runtime(f.root, {item}, c);
    auto ticket = runtime.submit(item.id);
    until([&] { return runtime.inspect(ticket).bytes_read == 64 * 1024; });
    std::filesystem::resize_file(f.root / item.path, 64 * 1024);
    runtime.set_io_paused(false);
    CHECK(runtime.wait(ticket, 3s));
    CHECK(runtime.inspect(ticket).status == asset::Status::failed);
    CHECK(!runtime.take(ticket));
    until([&] { return runtime.statistics().buffer_bytes == 0; });
}

void oversized_assets_are_rejected_before_reservation() {
    Fixture f;
    auto item = f.file("large", 1025);
    asset::Config c;
    c.buffer_budget = 1024;
    asset::Runtime runtime(f.root, {item}, c);
    auto ticket = runtime.submit(item.id);
    CHECK(runtime.inspect(ticket).status == asset::Status::rejected);
    CHECK(runtime.statistics().peak_buffer_bytes == 0);
    CHECK(runtime.statistics().actual_bytes_read == 0);
}

void ready_results_count_against_outstanding_bound() {
    Fixture f;
    auto item = f.file("untaken", 10);
    asset::Config c;
    c.max_outstanding = 1;
    asset::Runtime runtime(f.root, {item}, c);
    auto ticket = runtime.submit(item.id);
    CHECK(runtime.wait(ticket, 3s));
    CHECK(runtime.inspect(runtime.submit(item.id)).status == asset::Status::rejected);
    auto lease = runtime.take(ticket);
    auto next = runtime.submit(item.id);
    CHECK(runtime.inspect(next).status != asset::Status::rejected);
}

void shutdown_is_idempotent_and_rejects_new_work() {
    Fixture f;
    auto item = f.file("stop", 10);
    asset::Runtime runtime(f.root, {item});
    auto completed = runtime.submit(item.id);
    auto lease = ready(runtime, completed);
    lease.reset();
    runtime.shutdown();
    runtime.shutdown();
    CHECK(runtime.inspect(completed).status == asset::Status::taken);
    CHECK(runtime.history().size() == 1);
    CHECK(runtime.history().front().ticket == runtime.inspect(completed).ticket);
    CHECK(runtime.history().front().status == asset::Status::taken);
    CHECK(!runtime.trace().empty());
    auto ticket = runtime.submit(item.id);
    CHECK(runtime.inspect(ticket).status == asset::Status::rejected);
    CHECK(runtime.inspect(ticket).reason == "runtime shutdown");
}

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"valid read and single take", valid_read_and_single_take},
        {"empty file", empty_file_is_valid},
        {"size mismatch", size_mismatch_fails_before_read},
        {"integrity failure", corrupt_file_never_publishes},
        {"missing file", missing_file_releases_reservation},
        {"capacity recovery", capacity_is_nonblocking_and_recoverable},
        {"concurrent bounded admission", concurrent_admission_never_exceeds_bound},
        {"priority and FIFO", priority_then_fifo},
        {"priority aging", aging_promotes_old_background_work},
        {"queued cancellation", queued_cancellation_never_reads},
        {"mid-read cancellation", cancel_after_first_real_chunk},
        {"ready cancellation", cancel_ready_completion_releases_payload},
        {"publication cancellation", cancellation_at_publication_gate},
        {"generation fencing", stale_generation_cannot_publish},
        {"ready invalidation", invalidating_ready_completion_fences_take},
        {"client generation semantics", old_client_lease_is_immutable_but_not_current},
        {"lease backpressure", retained_lease_applies_backpressure_without_reserving_more},
        {"shutdown with held lease", shutdown_wakes_memory_waiters_and_preserves_client_lease},
        {"shutdown wakes submitters/readers", shutdown_wakes_blocked_submitter_and_paused_reader},
        {"bounded trace/history", trace_and_history_are_bounded},
        {"cancel churn", repeated_cancel_does_not_fill_hidden_queue},
        {"catalog/config contracts", invalid_configuration_and_catalog_are_rejected},
        {"request contracts", unknown_assets_and_invalid_priorities_are_rejected},
        {"ticket ownership", foreign_and_empty_tickets_are_rejected},
        {"lease lifetime", lease_outlives_runtime_safely},
        {"mid-read truncation", file_truncation_during_read_is_detected},
        {"oversized asset", oversized_assets_are_rejected_before_reservation},
        {"untaken completion capacity", ready_results_count_against_outstanding_bound},
        {"repeated shutdown", shutdown_is_idempotent_and_rejects_new_work}};
    for (const auto &[name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception &error) {
            std::cerr << "FAIL " << name << ": " << error.what() << '\n';
            return 1;
        }
    }
    std::cout << tests.size() << " invariant tests passed\n";
}
