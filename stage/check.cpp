// The same show, written again in C++. It has to agree with every line of results.json.
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace {

constexpr std::int64_t half = 8000;
constexpr std::int64_t reach = 45000;
constexpr std::int64_t never = 1000000000;

struct Place {
    std::size_t kind;
    std::int64_t x;
};
struct Show {
    std::vector<std::int64_t> bytes;
    std::vector<Place> street;
    std::vector<std::pair<int, std::int64_t>> script;
};
struct Totals {
    std::int64_t ticks = 0, bare = 0, fetched = 0, dropped = 0;
    bool operator==(const Totals&) const = default;
};
struct Load {
    std::size_t kind;
    std::int64_t got;
};

class Theatre {
public:
    Theatre(const Show& show, std::string plan, std::int64_t room, std::int64_t speed)
        : show_(show), plan_(std::move(plan)), room_(room), speed_(speed),
          ready_(show.bytes.size()), worth_(show.bytes.size()) {}

    void step(std::int64_t at, int way) {
        ++totals_.ticks;
        weigh(at, way);
        const auto kinds = show_.bytes.size();
        if (busy_ && worth_[busy_->kind] > half && missing()) {
            used_ -= show_.bytes[busy_->kind];
            busy_.reset();
            ++totals_.dropped;
        }
        if (!busy_) {
            auto next = kinds;
            for (std::size_t k = 0; k < kinds; ++k)
                if (!ready_[k] && worth_[k] < never && (next == kinds || worth_[k] < worth_[next])) next = k;
            if (next != kinds) take(next);
        }
        if (busy_) {
            const auto size = show_.bytes[busy_->kind];
            const auto move = std::min(speed_, size - busy_->got);
            busy_->got += move;
            totals_.fetched += move;
            if (busy_->got == size) {
                ready_[busy_->kind] = true;
                busy_.reset();
            }
        }
        if (missing()) ++totals_.bare;
    }
    [[nodiscard]] Totals totals() const { return totals_; }

private:
    void weigh(std::int64_t at, int way) {
        std::fill(worth_.begin(), worth_.end(), never);
        for (const auto& place : show_.street) {
            const auto off = place.x - at;
            const auto far = std::abs(off);
            auto cost = far;
            if (far > half) {
                if (plan_ == "seen" || far > reach) continue;
                if (plan_ == "ahead" && off * way < 0) cost = far * 3;
            }
            worth_[place.kind] = std::min(worth_[place.kind], cost);
        }
    }
    [[nodiscard]] bool missing() const {
        for (std::size_t k = 0; k < worth_.size(); ++k)
            if (worth_[k] <= half && !ready_[k]) return true;
        return false;
    }
    void take(std::size_t next) {
        const auto kinds = show_.bytes.size();
        auto kept = ready_;
        auto used = used_;
        while (used + show_.bytes[next] > room_) {
            auto worst = kinds;
            for (std::size_t k = 0; k < kinds; ++k)
                if (kept[k] && worth_[k] > half && worth_[k] > worth_[next] &&
                    (worst == kinds || worth_[k] > worth_[worst]))
                    worst = k;
            if (worst == kinds) return;
            kept[worst] = false;
            used -= show_.bytes[worst];
        }
        ready_ = kept;
        used_ = used + show_.bytes[next];
        busy_ = Load{next, 0};
    }

    const Show& show_;
    std::string plan_;
    std::int64_t room_, speed_, used_ = 0;
    std::vector<bool> ready_;
    std::vector<std::int64_t> worth_;
    std::optional<Load> busy_;
    Totals totals_;
};

nlohmann::json read(const std::string& path) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("cannot open " + path);
    return nlohmann::json::parse(file);
}

}  // namespace

int main(int argc, char** argv) try {
    const std::string folder = argc > 1 ? argv[1] : "stage";
    const auto source = read(folder + "/show.json");
    Show show;
    for (const auto& kind : source.at("kinds")) show.bytes.push_back(kind.at("bytes").get<std::int64_t>());
    for (const auto& place : source.at("street"))
        show.street.push_back({place.at("kind").get<std::size_t>(), place.at("x").get<std::int64_t>()});
    for (const auto& part : source.at("script"))
        show.script.emplace_back(part.at(0).get<int>(), part.at(1).get<std::int64_t>());

    int checked = 0;
    for (const auto& row : read(folder + "/results.json")) {
        Theatre theatre(show, row.at("plan").get<std::string>(), row.at("room").get<std::int64_t>(),
                        row.at("speed").get<std::int64_t>());
        std::int64_t at = 0;
        int way = 1;
        for (const auto& [ticks, pace] : show.script)
            for (int i = 0; i < ticks; ++i) {
                at += pace;
                if (pace != 0) way = pace > 0 ? 1 : -1;
                theatre.step(at, way);
            }
        const Totals wanted{row.at("ticks").get<std::int64_t>(), row.at("bare").get<std::int64_t>(),
                            row.at("fetched").get<std::int64_t>(), row.at("dropped").get<std::int64_t>()};
        if (theatre.totals() != wanted) {
            std::cerr << "Different answer for " << row.dump() << '\n';
            return EXIT_FAILURE;
        }
        ++checked;
    }
    std::cout << checked << " shows agree\n";
    return checked > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return EXIT_FAILURE;
}
