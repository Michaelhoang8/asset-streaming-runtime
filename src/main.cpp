#include "asset/runtime.hpp"
#include "nlohmann/json.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <thread>

using json = nlohmann::json;
using namespace std::chrono_literals;

namespace {
std::string compiler_version() {
#if defined(__clang__)
    return std::string("Clang ") + __clang_version__;
#elif defined(_MSC_VER)
    return "MSVC " + std::to_string(_MSC_VER);
#elif defined(__GNUC__)
    return std::string("GCC ") + __VERSION__;
#else
    return "Unknown C++ compiler";
#endif
}
json snapshot_json(const asset::Snapshot &item) {
    return {{"ticket", item.ticket},
            {"asset_id", item.asset_id},
            {"generation", item.generation},
            {"priority", item.priority},
            {"status", asset::to_string(item.status)},
            {"bytes_read", item.bytes_read},
            {"expected_bytes", item.expected_bytes},
            {"worker", item.worker},
            {"reason", item.reason}};
}
json statistics_json(const asset::Statistics &s) {
    return {{"buffer_bytes", s.buffer_bytes},
            {"peak_buffer_bytes", s.peak_buffer_bytes},
            {"outstanding", s.outstanding},
            {"accepted", s.accepted},
            {"rejected", s.rejected},
            {"completed", s.completed},
            {"cancelled", s.cancelled},
            {"stale", s.stale},
            {"failed", s.failed},
            {"actual_bytes_read", s.actual_bytes_read},
            {"trace_dropped", s.trace_dropped},
            {"history_dropped", s.history_dropped}};
}
json trace_json(const std::vector<asset::Trace> &trace) {
    json result = json::array();
    for (const auto &item : trace)
        result.push_back({{"sequence", item.sequence},
                          {"at_us", item.at_us},
                          {"event", item.event},
                          {"ticket", item.ticket},
                          {"asset_id", item.asset_id},
                          {"generation", item.generation},
                          {"worker", item.worker},
                          {"bytes_read", item.bytes_read},
                          {"buffer_bytes", item.buffer_bytes}});
    return result;
}
void require(bool condition, const std::string &reason) {
    if (!condition)
        throw std::runtime_error("experiment invariant failed: " + reason);
}
void until(const std::function<bool()> &condition) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline)
            throw std::runtime_error("experiment wait deadline exceeded");
        std::this_thread::sleep_for(1ms);
    }
}
asset::Lease take_ready(asset::Runtime &runtime, const asset::Ticket &ticket) {
    require(runtime.wait(ticket, 5s), "completion deadline");
    require(runtime.inspect(ticket).status == asset::Status::ready, "expected verified ready result");
    auto lease = runtime.take(ticket);
    require(static_cast<bool>(lease), "ready result had no immutable buffer");
    return lease;
}
void write_json(const std::filesystem::path &path, const json &value) {
    std::ofstream output(path, std::ios::binary);
    if (!output)
        throw std::runtime_error("cannot write " + path.string());
    output << value.dump(2) << '\n';
    if (!output)
        throw std::runtime_error("write failed " + path.string());
}
asset::Asset fixture(const std::filesystem::path &root, const std::string &id, std::size_t size,
                     std::uint8_t seed = 43) {
    std::vector<std::uint8_t> data(size);
    for (std::size_t i = 0; i < size; ++i)
        data[i] = static_cast<std::uint8_t>((i * 131 + seed) % 251);
    const auto relative = id + ".bin";
    std::ofstream output(root / relative, std::ios::binary);
    output.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
    output.close();
    if (!output)
        throw std::runtime_error("fixture write failed");
    return {id, relative, size, asset::sha256(data), "generated-fault-fixture"};
}
json finish_run(const std::string &id, const std::string &title, const std::string &kind,
                const std::string &note, asset::Runtime &runtime, const asset::Config &config,
                const std::vector<asset::Ticket> &tickets, std::chrono::steady_clock::time_point started,
                json checks, json receipts = json::array()) {
    runtime.shutdown();
    json jobs = json::array();
    for (const auto &ticket : tickets)
        jobs.push_back(snapshot_json(runtime.inspect(ticket)));
    const auto stats = runtime.statistics();
    require(stats.peak_buffer_bytes <= config.buffer_budget, "reserved buffer bytes exceeded cap");
    require(stats.buffer_bytes == 0, "run retained a client/completion buffer");
    require(stats.outstanding == 0, "run retained active jobs after shutdown");
    const auto elapsed =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    checks.push_back(
        {{"name", "Buffer reservations stayed within configured budget"}, {"passed", true}});
    checks.push_back(
        {{"name", "Shutdown ended with zero live buffers and outstanding jobs"}, {"passed", true}});
    return {{"id", id},
            {"title", title},
            {"kind", kind},
            {"note", note},
            {"duration_ms", elapsed},
            {"workers", config.workers},
            {"buffer_budget", config.buffer_budget},
            {"max_outstanding", config.max_outstanding},
            {"chunk_bytes", config.chunk_bytes},
            {"trace_capacity", config.trace_capacity},
            {"statistics", statistics_json(stats)},
            {"jobs", jobs},
            {"trace", trace_json(runtime.trace())},
            {"checks", checks},
            {"receipts", receipts}};
}
json baseline(const std::filesystem::path &root, const std::vector<asset::Asset> &assets,
              std::size_t workers, int repetition) {
    asset::Config config;
    config.workers = workers;
    config.max_outstanding = 32;
    asset::Runtime runtime(root, assets, config);
    const auto started = std::chrono::steady_clock::now();
    std::vector<asset::Ticket> tickets;
    for (const auto &item : assets) {
        const int priority = item.path.extension() == ".gltf"  ? 0
                             : item.path.extension() == ".bin" ? 5
                                                               : 10;
        tickets.push_back(runtime.submit(item.id, priority));
    }
    std::vector<bool> consumed(tickets.size());
    json receipts = json::array();
    std::size_t complete = 0;
    const auto deadline = std::chrono::steady_clock::now() + 15s;
    // Drain any ready completion; submission-order waits can pin later results and exhaust the budget.
    while (complete < tickets.size()) {
        require(std::chrono::steady_clock::now() < deadline, "baseline completion deadline");
        bool progress = false;
        for (std::size_t i = 0; i < tickets.size(); ++i) {
            if (consumed[i])
                continue;
            const auto state = runtime.inspect(tickets[i]);
            if (state.status == asset::Status::ready) {
                auto lease = runtime.take(tickets[i]);
                require(lease && lease->digest() == assets[i].sha256, "public source buffer digest");
                receipts.push_back({{"asset_id", assets[i].id},
                                    {"bytes", lease->bytes().size()},
                                    {"sha256", lease->digest()},
                                    {"origin", assets[i].origin}});
                consumed[i] = true;
                ++complete;
                progress = true;
            } else if (state.status != asset::Status::queued && state.status != asset::Status::reading) {
                throw std::runtime_error("baseline asset failed: " + state.asset_id + ": " +
                                         state.reason);
            }
        }
        if (!progress)
            std::this_thread::sleep_for(1ms);
    }
    until([&] { return runtime.statistics().buffer_bytes == 0; });
    const std::string id = "workers-" + std::to_string(workers) + "-run-" + std::to_string(repetition);
    auto run = finish_run(
        id,
        std::to_string(workers) + " worker" + (workers == 1 ? "" : "s") + " / run " +
            std::to_string(repetition),
        "real-asset-read",
        "Unmodified pinned Khronos files. Filesystem/OS caches were not flushed; elapsed time includes "
        "SHA-256 and completion draining.",
        runtime, config, tickets, started,
        json::array({{{"name", "Every real asset produced its manifest SHA-256"}, {"passed", true}}}),
        receipts);
    const auto bytes = runtime.statistics().actual_bytes_read;
    run["validated_mib_per_second"] =
        static_cast<double>(bytes) / (1024.0 * 1024.0) / (run["duration_ms"].get<double>() / 1000.0);
    return run;
}
json memory_pressure(const std::filesystem::path &root) {
    auto first = fixture(root, "pressure-a", 4 * 1024 * 1024),
         second = fixture(root, "pressure-b", 4 * 1024 * 1024, 73);
    asset::Config config;
    config.buffer_budget = 4 * 1024 * 1024;
    config.workers = 3;
    asset::Runtime runtime(root, {first, second}, config);
    const auto started = std::chrono::steady_clock::now();
    auto a = runtime.submit(first.id);
    auto lease = take_ready(runtime, a);
    auto b = runtime.submit(second.id);
    std::this_thread::sleep_for(40ms);
    require(runtime.inspect(b).status == asset::Status::queued,
            "held lease should block another full-size reservation");
    require(runtime.statistics().buffer_bytes == config.buffer_budget, "held lease remains charged");
    lease.reset();
    auto recovered = take_ready(runtime, b);
    recovered.reset();
    until([&] { return runtime.statistics().buffer_bytes == 0; });
    return finish_run(
        "lease-pressure", "Retained lease pressure", "controlled-fault",
        "Generated 4 MiB buffers. The caller deliberately held the first lease for 40 ms; this is "
        "backpressure evidence, not disk timing.",
        runtime, config, {a, b}, started,
        json::array(
            {{{"name", "Second request waited without allocating while client pinned the budget"},
              {"passed", true}},
             {{"name", "Releasing the client lease woke the queued request"}, {"passed", true}}}));
}
json cancellation(const std::filesystem::path &root) {
    auto item = fixture(root, "cancel-mid-read", 512 * 1024);
    asset::Config config;
    config.workers = 1;
    config.pause_after_bytes_for_test = 64 * 1024;
    asset::Runtime runtime(root, {item}, config);
    const auto started = std::chrono::steady_clock::now();
    auto ticket = runtime.submit(item.id);
    until([&] { return runtime.inspect(ticket).bytes_read == 64 * 1024; });
    runtime.cancel(ticket);
    require(runtime.wait(ticket, 3s), "cancel completes");
    require(runtime.inspect(ticket).status == asset::Status::cancelled && !runtime.take(ticket),
            "cancelled partial buffer invisible");
    until([&] { return runtime.statistics().buffer_bytes == 0; });
    return finish_run(
        "mid-read-cancel", "Cancel after a disk chunk", "controlled-fault",
        "A deterministic test gate paused after 64 KiB of a generated 512 KiB file. Cancellation woke "
        "the worker and discarded the partial buffer.",
        runtime, config, {ticket}, started,
        json::array({{{"name", "Exactly 65,536 actual bytes read before cancellation"},
                      {"passed", runtime.statistics().actual_bytes_read == 65536}},
                     {{"name", "Cancelled partial payload was never published"}, {"passed", true}}}));
}
json generation_fence(const std::filesystem::path &root) {
    auto item = fixture(root, "generation-fence", 512 * 1024);
    asset::Config config;
    config.publication_paused = true;
    asset::Runtime runtime(root, {item}, config);
    const auto started = std::chrono::steady_clock::now();
    auto old = runtime.submit(item.id);
    until([&] { return runtime.inspect(old).bytes_read == item.bytes; });
    runtime.invalidate(item.id);
    auto current = runtime.submit(item.id);
    runtime.set_publication_paused(false);
    auto lease = take_ready(runtime, current);
    require(lease->generation() == 2, "new generation number");
    lease.reset();
    require(runtime.wait(old, 3s), "stale request terminates");
    require(runtime.inspect(old).status == asset::Status::stale && !runtime.take(old),
            "old generation cannot publish");
    until([&] { return runtime.statistics().buffer_bytes == 0; });
    return finish_run(
        "generation-fence", "Invalidate before publication", "controlled-fault",
        "The old request read a generated file, then publication was held. Invalidation advanced the "
        "asset generation; only generation two became consumable.",
        runtime, config, {old, current}, started,
        json::array(
            {{{"name", "Old generation completed stale and supplied no lease"}, {"passed", true}},
             {{"name", "New request supplied generation two"}, {"passed", true}}}));
}
json integrity_failures(const std::filesystem::path &root) {
    auto corrupt = fixture(root, "corrupt-copy", 128 * 1024),
         truncated = fixture(root, "truncated-copy", 128 * 1024);
    fixture(root, "corrupt-copy", 128 * 1024, 99);
    std::filesystem::resize_file(root / truncated.path, 100);
    asset::Config config;
    asset::Runtime runtime(root, {corrupt, truncated}, config);
    const auto started = std::chrono::steady_clock::now();
    auto a = runtime.submit(corrupt.id), b = runtime.submit(truncated.id);
    require(runtime.wait(a, 3s) && runtime.wait(b, 3s), "failed reads terminate");
    require(runtime.inspect(a).status == asset::Status::failed &&
                runtime.inspect(b).status == asset::Status::failed,
            "both integrity contracts fail");
    require(!runtime.take(a) && !runtime.take(b), "failed payloads not visible");
    until([&] { return runtime.statistics().buffer_bytes == 0; });
    return finish_run(
        "integrity-failures", "Corruption and truncation", "controlled-fault",
        "Generated fixtures were changed after manifest creation: one same-size corruption and one "
        "truncated file. Real Khronos assets were untouched.",
        runtime, config, {a, b}, started,
        json::array({{{"name", "Same-size corruption fails SHA-256 verification"},
                      {"passed", runtime.inspect(a).reason.find("SHA-256") != std::string::npos}},
                     {{"name", "Truncated file fails its expected-size contract"},
                      {"passed", runtime.inspect(b).reason.find("size") != std::string::npos}}}));
}
json shutdown_pressure(const std::filesystem::path &root) {
    auto item = fixture(root, "shutdown-pressure", 1024 * 1024);
    asset::Config config;
    config.buffer_budget = item.bytes;
    asset::Runtime runtime(root, {item}, config);
    const auto started = std::chrono::steady_clock::now();
    auto first = runtime.submit(item.id);
    auto lease = take_ready(runtime, first);
    auto waiting = runtime.submit(item.id);
    runtime.shutdown();
    require(runtime.inspect(waiting).status == asset::Status::cancelled,
            "shutdown cancels budget waiter");
    require(lease->bytes().size() == item.bytes && runtime.statistics().buffer_bytes == item.bytes,
            "caller lease survives shutdown and remains accounted");
    lease.reset();
    require(runtime.statistics().buffer_bytes == 0, "final release returns reservation");
    return finish_run(
        "shutdown-pressure", "Shutdown with pinned memory", "controlled-fault",
        "The caller retained a full-budget generated buffer while another request waited. Shutdown "
        "joined workers without waiting for the caller to release its immutable lease.",
        runtime, config, {first, waiting}, started,
        json::array({{{"name", "Shutdown cancelled waiting work while a client retained the budget"},
                      {"passed", true}},
                     {{"name", "Lease remained valid and charged until final caller release"},
                      {"passed", true}}}));
}
json bounded_trace(const std::filesystem::path &root) {
    auto item = fixture(root, "bounded-trace", 1024);
    asset::Config config;
    config.trace_capacity = 64;
    config.history_capacity = 16;
    asset::Runtime runtime(root, {item}, config);
    const auto started = std::chrono::steady_clock::now();
    std::vector<asset::Ticket> retained;
    for (int i = 0; i < 200; ++i) {
        auto ticket = runtime.submit(item.id);
        auto lease = take_ready(runtime, ticket);
        lease.reset();
        if (i >= 195)
            retained.push_back(ticket);
    }
    until([&] { return runtime.statistics().buffer_bytes == 0; });
    require(runtime.trace().size() == 64 && runtime.history().size() == 16,
            "bounded diagnostic storage");
    return finish_run(
        "bounded-trace", "Bounded diagnostic history", "controlled-fault",
        "Two hundred generated 1 KiB reads exercised a 64-entry trace ring and 16-entry completion "
        "history. Only the retained trace tail is shown.",
        runtime, config, retained, started,
        json::array({{{"name", "Trace and completion history stayed at their configured bounds"},
                      {"passed", true}},
                     {{"name", "Evicted diagnostics are counted rather than hidden"},
                      {"passed", runtime.statistics().trace_dropped > 0 &&
                                     runtime.statistics().history_dropped > 0}}}));
}
int execute(int argc, char **argv) {
    std::filesystem::path root = ".", out = "evidence";
    if (argc < 2 || std::string(argv[1]) != "experiment")
        throw std::invalid_argument("usage: asset_lab experiment [--root PATH] [--out PATH]");
    for (int i = 2; i < argc; ++i) {
        if (i + 1 >= argc)
            throw std::invalid_argument("flag needs a path");
        const std::string flag = argv[i++];
        if (flag == "--root")
            root = argv[i];
        else if (flag == "--out")
            out = argv[i];
        else
            throw std::invalid_argument("unknown flag " + flag);
    }
    root = std::filesystem::absolute(root);
    std::ifstream input(root / "data/asset-manifest.json");
    if (!input)
        throw std::runtime_error("missing asset manifest");
    json manifest;
    input >> manifest;
    std::vector<asset::Asset> assets;
    for (const auto &row : manifest.at("assets"))
        assets.push_back({row.at("id"), row.at("path").get<std::string>(), row.at("bytes"),
                          row.at("sha256"), row.at("origin")});
    std::filesystem::create_directories(root / ".runtime");
    const auto fault_root =
        root / ".runtime" /
        ("fault-run-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    require(std::filesystem::create_directory(fault_root), "fresh fixture directory");
    json runs = json::array();
    for (const std::size_t workers : {1u, 3u})
        for (int repetition = 1; repetition <= 3; ++repetition)
            runs.push_back(baseline(root, assets, workers, repetition));
    runs.push_back(memory_pressure(fault_root));
    runs.push_back(cancellation(fault_root));
    runs.push_back(generation_fence(fault_root));
    runs.push_back(integrity_failures(fault_root));
    runs.push_back(shutdown_pressure(fault_root));
    runs.push_back(bounded_trace(fault_root));
    std::size_t checks = 0;
    for (const auto &run : runs)
        for (const auto &check : run.at("checks")) {
            require(check.at("passed").get<bool>(), check.at("name"));
            ++checks;
        }
    json result = {
        {"format_version", 1},
        {"clock", "std::chrono::steady_clock; microseconds relative to each runtime"},
        {"compiler", compiler_version()},
        {"cpp_standard", __cplusplus},
        {"hardware_threads", std::thread::hardware_concurrency()},
        {"platform",
#ifdef _WIN32
         "Windows"
#else
         "Linux/Unix"
#endif
        },
        {"source_commit", manifest.at("source_commit")},
        {"source_manifest_sha256", asset::sha256_file(root / "data/asset-manifest.json")},
        {"real_asset_files", assets.size()},
        {"real_asset_bytes", manifest.at("total_bytes")},
        {"checks_passed", checks},
        {"runs", runs},
        {"boundaries",
         {"Memory budget covers runtime-reserved asset payload buffers, including client-held immutable "
          "leases; not total RSS, OS page cache, allocator metadata or graphics memory.",
          "Measurements include validation and caller completion draining. OS caches were not flushed; "
          "fixed run order prevents an unbiased concurrency speedup claim.",
          "Real assets are CC0 Khronos sample files. Generated fault fixtures and deterministic pauses "
          "are explicitly labeled.",
          "This runtime reads bytes and checks integrity. It does not decode glTF, render game scenes, "
          "upload GPU resources or use Minecraft/console SDK code.",
          "Root-path validation is trusted local catalog hygiene, not a sandbox against hostile "
          "concurrent symlink replacement.",
          "Priority aging is considered when dispatch wakes; it does not interrupt active reads or "
          "release pinned client leases."}}};
    std::filesystem::create_directories(out);
    write_json(out / "experiment.json", result);
    std::cout << json{{"runs", runs.size()},
                      {"checks_passed", checks},
                      {"real_files", assets.size()},
                      {"real_bytes", manifest.at("total_bytes")},
                      {"evidence", (out / "experiment.json").string()}}
                     .dump(2)
              << '\n';
    return 0;
}
} // namespace
int main(int argc, char **argv) {
    try {
        return execute(argc, argv);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
