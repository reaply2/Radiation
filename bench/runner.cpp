#include "bench/runner.h"

#include "core/build_info.h"
#include "core/platform.h"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>

namespace spline::bench {
namespace {

using json = nlohmann::json;

class Collector final : public benchmark::BenchmarkReporter {
public:
    bool ReportContext(const Context&) override { return true; }
    void ReportRuns(const std::vector<Run>& runs) override {
        for (const Run& run : runs) {
            if (run.run_type != Run::RT_Iteration) continue;
            if (run.skipped != benchmark::internal::NotSkipped) error = run.skip_message;
            else samples.push_back(run.real_accumulated_time * 1000);
        }
    }
    std::vector<double> samples;
    std::string error;
};

json describe_machine(const std::string& driver) {
    const HardwareInfo& hardware = hardware_info();
    const BuildInfo& build = build_info();
    return {{"schema", 1},
            {"commit", build.commit},
            {"version", build.version},
            {"build_type", build.type},
            {"compiler", build.compiler},
            {"platform", build.platform},
            {"sanitizer", build.sanitizer},
            {"hardware",
             {{"cpu", hardware.cpu},
              {"logical_cores", hardware.logical_cores},
              {"memory_bytes", hardware.memory_bytes},
              {"os", hardware.os},
              {"fingerprint", hardware.fingerprint}}},
            {"driver", driver}};
}

} // namespace

double percentile(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) return 0;
    const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(sorted.size())));
    return sorted[std::clamp<std::size_t>(rank, 1, sorted.size()) - 1];
}

Result<json> run(const RunOptions& options) {
    static std::mutex mutex;
    const std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock) return Error{ErrorCode::conflict, "a benchmark is already running.", "", "Wait for it or cancel it. Two at once would disturb each other."};

    const std::vector<Scenario>& known = options.scenarios ? *options.scenarios : scenarios();
    std::vector<const Scenario*> chosen;
    for (const std::string& name : options.names) {
        const auto it = std::find_if(known.begin(), known.end(), [&](const Scenario& s) { return s.name == name; });
        if (it == known.end()) return Error{ErrorCode::not_found, "there is no benchmark named \"" + name + "\".", "", "List the benchmarks to see the names."};
        chosen.push_back(&*it);
    }
    if (chosen.empty()) {
        for (const Scenario& scenario : known) chosen.push_back(&scenario);
    }

    json out = describe_machine(options.driver);
    out["results"] = json::array();
    for (std::size_t i = 0; i < chosen.size(); ++i) {
        const Scenario& scenario = *chosen[i];
        if (options.progress && !options.progress(i, chosen.size(), scenario.name)) {
            return Error{ErrorCode::cancelled, "the benchmark run was cancelled.", "", ""};
        }
        std::function<double()> sample;
        try {
            sample = scenario.prepare();
            sample(); // warm the caches
        } catch (const std::exception& e) {
            return Error{ErrorCode::internal, std::string("the benchmark could not be prepared: ") + e.what(), scenario.name, ""};
        }
        benchmark::ClearRegisteredBenchmarks();
        benchmark::RegisterBenchmark(scenario.name, [&](benchmark::State& state) {
            for (auto _ : state) {
                try {
                    state.SetIterationTime(sample() / 1000);
                } catch (const std::exception& e) {
                    state.SkipWithError(e.what());
                    break;
                }
            }
        })->UseManualTime()->Iterations(1)->Repetitions(options.samples > 0 ? options.samples : scenario.samples);
        Collector collector;
        benchmark::RunSpecifiedBenchmarks(&collector, ".*");
        benchmark::ClearRegisteredBenchmarks();
        if (!collector.error.empty()) return Error{ErrorCode::internal, "the benchmark failed: " + collector.error, scenario.name, ""};
        std::sort(collector.samples.begin(), collector.samples.end());
        json result{{"name", scenario.name},
                    {"description", scenario.description},
                    {"samples", collector.samples.size()},
                    {"median_ms", percentile(collector.samples, 0.5)},
                    {"p95_ms", percentile(collector.samples, 0.95)},
                    {"p99_ms", percentile(collector.samples, 0.99)}};
        if (scenario.budget_ms > 0) {
            result["target_ms"] = scenario.budget_ms;
            result["within_target"] = percentile(collector.samples, 0.99) < scenario.budget_ms;
        }
        out["results"].push_back(std::move(result));
    }
    return out;
}

std::vector<std::string> over_budget(const json& run) {
    std::vector<std::string> names;
    for (const json& result : run.at("results")) {
        if (!result.value("within_target", true)) names.push_back(result.at("name").get<std::string>());
    }
    return names;
}

Result<json> compare(const json& before, const json& after, bool force) {
    try {
        json differences = json::array();
        const auto check = [&](const char* what, const json& a, const json& b) {
            if (a != b) differences.push_back(what);
        };
        check("machine", before.at("hardware").at("fingerprint"), after.at("hardware").at("fingerprint"));
        check("build type", before.at("build_type"), after.at("build_type"));
        check("sanitizer", before.at("sanitizer"), after.at("sanitizer"));
        check("compiler", before.at("compiler"), after.at("compiler"));
        check("driver", before.at("driver"), after.at("driver"));
        if (!differences.empty() && !force) {
            std::string list;
            for (const json& d : differences) list += (list.empty() ? "" : ", ") + d.get<std::string>();
            return Error{ErrorCode::conflict, "these results cannot be compared, because they differ in: " + list + ".", "",
                         "Measure both on the same machine and build, or force the comparison."};
        }
        std::map<std::string, const json*> old;
        for (const json& r : before.at("results")) old[r.at("name").get<std::string>()] = &r;
        json rows = json::array(), missing = json::array(), slower = json::array();
        for (const json& r : after.at("results")) {
            const auto name = r.at("name").get<std::string>();
            const auto it = old.find(name);
            if (it == old.end()) {
                missing.push_back(name);
                continue;
            }
            const double a = it->second->at("median_ms").get<double>(), b = r.at("median_ms").get<double>();
            const double change = a > 0 ? b / a - 1 : 0;
            if (change > slower_limit) slower.push_back(name);
            rows.push_back({{"name", name}, {"before_ms", a}, {"after_ms", b}, {"change", change}, {"slower", change > slower_limit}});
            old.erase(it);
        }
        for (const auto& [name, unused] : old) missing.push_back(name);
        return json{{"before_commit", before.at("commit")}, {"after_commit", after.at("commit")}, {"differences", differences},
                    {"rows", rows}, {"slower", slower}, {"only_in_one", missing}};
    } catch (const json::exception&) {
        return Error{ErrorCode::corrupt, "this is not a benchmark result.", "", "Use the output of a benchmark run."};
    }
}

std::string text_table(const json& run) {
    std::string out;
    char line[200];
    std::snprintf(line, sizeof(line), "%-22s %9s %9s %9s %8s %9s\n", "benchmark (ms)", "median", "p95", "p99", "samples", "target");
    out += line;
    for (const json& r : run.at("results")) {
        const double target = r.value("target_ms", 0.0);
        std::snprintf(line, sizeof(line), "%-22s %9.3f %9.3f %9.3f %8d %9s %s\n", r.at("name").get<std::string>().c_str(),
                      r.at("median_ms").get<double>(), r.at("p95_ms").get<double>(), r.at("p99_ms").get<double>(), r.at("samples").get<int>(),
                      target > 0 ? ("< " + std::to_string(static_cast<int>(target))).c_str() : "-",
                      target == 0 ? "" : r.at("within_target").get<bool>() ? "ok" : "MISSED");
        out += line;
    }
    return out;
}

} // namespace spline::bench
