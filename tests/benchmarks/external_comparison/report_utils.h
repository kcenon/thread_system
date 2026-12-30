// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/utsname.h>
#elif defined(__linux__)
#include <sys/utsname.h>
#endif

namespace kcenon::thread::bench_report {

struct HardwareMetadata {
    std::string os;
    std::string cpu_model;
    std::size_t physical_cores{1};
    std::size_t logical_cores{1};
    std::size_t numa_nodes{1};
    std::string compiler;
    std::string build_flags;
    std::size_t repetitions{5};
};

struct SummaryStats {
    std::size_t count{0};
    double min_ns{0.0};
    double q1_ns{0.0};
    double median_ns{0.0};
    double q3_ns{0.0};
    double iqr_ns{0.0};
    double max_ns{0.0};
    double mean_ns{0.0};
    double stddev_ns{0.0};
    double cv_pct{0.0};
    double median_items_per_sec{0.0};
};

struct BenchmarkRecord {
    std::string suite;
    std::string scenario;
    std::string library;
    std::string semantics;
    std::size_t workers{0};
    std::size_t producers{0};
    std::size_t items{0};
    std::vector<double> samples_ns;
    SummaryStats stats;
};

struct CliOptions {
    std::size_t repetitions{5};
    std::string json_path;
    std::string markdown_path;
    std::string filter;
};

inline auto parse_cli(int argc, char** argv) -> CliOptions {
    CliOptions opts;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--reps" && i + 1 < argc) {
            opts.repetitions = std::max<std::size_t>(1, std::stoull(argv[++i]));
        } else if (arg == "--json" && i + 1 < argc) {
            opts.json_path = argv[++i];
        } else if (arg == "--markdown" && i + 1 < argc) {
            opts.markdown_path = argv[++i];
        } else if (arg == "--filter" && i + 1 < argc) {
            opts.filter = argv[++i];
        }
    }
    return opts;
}

inline auto trim_copy(std::string value) -> std::string {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

inline auto collect_hardware_metadata(std::size_t repetitions) -> HardwareMetadata {
    HardwareMetadata meta;
    meta.repetitions = repetitions;
    meta.logical_cores = std::max<std::size_t>(1, std::thread::hardware_concurrency());
    meta.physical_cores = meta.logical_cores;
#ifdef THREAD_EXT_COMPILER_STR
    meta.compiler = THREAD_EXT_COMPILER_STR;
#else
    meta.compiler = "unknown";
#endif
#ifdef THREAD_EXT_FLAGS_STR
    meta.build_flags = THREAD_EXT_FLAGS_STR;
#else
    meta.build_flags = "unknown";
#endif

#if defined(__APPLE__)
    struct utsname uts {};
    if (uname(&uts) == 0) {
        meta.os = std::string(uts.sysname) + " " + uts.release + " (" + uts.machine + ")";
    } else {
        meta.os = "macOS";
    }
    char brand[256] = {};
    size_t brand_len = sizeof(brand);
    if (sysctlbyname("machdep.cpu.brand_string", brand, &brand_len, nullptr, 0) == 0) {
        meta.cpu_model = trim_copy(brand);
    } else {
        meta.cpu_model = uts.machine;
    }
    int phys = 0;
    size_t phys_len = sizeof(phys);
    if (sysctlbyname("hw.physicalcpu", &phys, &phys_len, nullptr, 0) == 0 && phys > 0) {
        meta.physical_cores = static_cast<std::size_t>(phys);
    }
    meta.numa_nodes = 1;
#elif defined(__linux__)
    struct utsname uts {};
    if (uname(&uts) == 0) {
        meta.os = std::string(uts.sysname) + " " + uts.release + " (" + uts.machine + ")";
    } else {
        meta.os = "Linux";
    }
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::string line;
    while (std::getline(cpuinfo, line)) {
        if (line.rfind("model name", 0) == 0 || line.rfind("Model", 0) == 0) {
            const auto colon = line.find(':');
            if (colon != std::string::npos) {
                meta.cpu_model = trim_copy(line.substr(colon + 1));
                break;
            }
        }
    }
    if (meta.cpu_model.empty()) {
        meta.cpu_model = uts.machine;
    }
    // Count NUMA nodes under /sys/devices/system/node/node[0-9]*
    std::error_code ec;
    std::size_t nodes = 0;
    const std::filesystem::path node_root{"/sys/devices/system/node"};
    if (std::filesystem::exists(node_root, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(node_root, ec)) {
            const auto name = entry.path().filename().string();
            if (name.rfind("node", 0) == 0 && name.size() > 4 &&
                std::isdigit(static_cast<unsigned char>(name[4]))) {
                ++nodes;
            }
        }
    }
    if (nodes > 0) {
        meta.numa_nodes = nodes;
    }
    // Physical cores via lscpu-style fallback from /proc/cpuinfo core id pairs
    std::ifstream cpu_cores("/proc/cpuinfo");
    int siblings = 0;
    int cpu_cores_val = 0;
    while (std::getline(cpu_cores, line)) {
        if (line.rfind("siblings", 0) == 0 && siblings == 0) {
            const auto colon = line.find(':');
            if (colon != std::string::npos) {
                siblings = std::stoi(trim_copy(line.substr(colon + 1)));
            }
        } else if (line.rfind("cpu cores", 0) == 0 && cpu_cores_val == 0) {
            const auto colon = line.find(':');
            if (colon != std::string::npos) {
                cpu_cores_val = std::stoi(trim_copy(line.substr(colon + 1)));
            }
        }
    }
    if (siblings > 0 && cpu_cores_val > 0 && siblings >= cpu_cores_val) {
        const std::size_t smt = static_cast<std::size_t>(siblings / cpu_cores_val);
        if (smt > 0 && meta.logical_cores >= smt) {
            meta.physical_cores = meta.logical_cores / smt;
        }
    }
#else
    meta.os = "Windows";
    meta.cpu_model = "x86_64/arm64";
    meta.numa_nodes = 1;
#endif
    return meta;
}

inline auto percentile(const std::vector<double>& sorted, double p) -> double {
    if (sorted.empty()) {
        return 0.0;
    }
    if (sorted.size() == 1) {
        return sorted.front();
    }
    const double idx = p * static_cast<double>(sorted.size() - 1);
    const auto lo = static_cast<std::size_t>(std::floor(idx));
    const auto hi = static_cast<std::size_t>(std::ceil(idx));
    const double frac = idx - static_cast<double>(lo);
    return sorted[lo] + (sorted[hi] - sorted[lo]) * frac;
}

inline auto compute_stats(std::vector<double> samples, std::size_t items) -> SummaryStats {
    SummaryStats s;
    if (samples.empty()) {
        return s;
    }
    std::sort(samples.begin(), samples.end());
    s.count = samples.size();
    s.min_ns = samples.front();
    s.max_ns = samples.back();
    s.q1_ns = percentile(samples, 0.25);
    s.median_ns = percentile(samples, 0.50);
    s.q3_ns = percentile(samples, 0.75);
    s.iqr_ns = s.q3_ns - s.q1_ns;

    const double sum = std::accumulate(samples.begin(), samples.end(), 0.0);
    s.mean_ns = sum / static_cast<double>(samples.size());

    double sq_sum = 0.0;
    for (double v : samples) {
        const double d = v - s.mean_ns;
        sq_sum += d * d;
    }
    const double denom = samples.size() > 1 ? static_cast<double>(samples.size() - 1) : 1.0;
    s.stddev_ns = std::sqrt(sq_sum / denom);
    s.cv_pct = (s.mean_ns > 0.0) ? (s.stddev_ns / s.mean_ns) * 100.0 : 0.0;
    s.median_items_per_sec =
        (s.median_ns > 0.0) ? (static_cast<double>(items) / (s.median_ns * 1e-9)) : 0.0;
    return s;
}

inline auto json_escape(const std::string& input) -> std::string {
    std::string out;
    out.reserve(input.size() + 8);
    for (char c : input) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

inline auto format_rate(double ops_per_sec) -> std::string {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    if (ops_per_sec >= 1e6) {
        oss << (ops_per_sec / 1e6) << "M/s";
    } else if (ops_per_sec >= 1e3) {
        oss << (ops_per_sec / 1e3) << "K/s";
    } else {
        oss << ops_per_sec << "/s";
    }
    return oss.str();
}

inline auto format_duration(double ns) -> std::string {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    if (ns >= 1e6) {
        oss << (ns / 1e6) << " ms";
    } else if (ns >= 1e3) {
        oss << (ns / 1e3) << " us";
    } else {
        oss << ns << " ns";
    }
    return oss.str();
}

inline auto build_markdown_report(const std::string& title,
                                  const HardwareMetadata& meta,
                                  const std::vector<BenchmarkRecord>& records,
                                  bool include_semantics) -> std::string {
    std::ostringstream out;
    out << "# " << title << "\n\n";
    out << "## Hardware & Build Metadata\n\n";
    out << "| Field | Value |\n";
    out << "|---|---|\n";
    out << "| OS | `" << meta.os << "` |\n";
    out << "| CPU | `" << meta.cpu_model << "` |\n";
    out << "| Physical / Logical Cores | " << meta.physical_cores << " / " << meta.logical_cores << " |\n";
    out << "| NUMA Nodes | " << meta.numa_nodes << " |\n";
    out << "| Compiler | `" << meta.compiler << "` |\n";
    out << "| Build Flags | `" << meta.build_flags << "` |\n";
    out << "| Repetitions | " << meta.repetitions << " |\n\n";

    out << "## Results\n\n";
    if (include_semantics) {
        out << "| Scenario | Library | Semantics | Threads | Median | IQR | CV% | Throughput |\n";
        out << "|---|---|---|---:|---:|---:|---:|---:|\n";
    } else {
        out << "| Scenario | Library | Producers | Workers | Median | IQR | CV% | Throughput |\n";
        out << "|---|---|---:|---:|---:|---:|---:|---:|\n";
    }

    for (const auto& r : records) {
        std::ostringstream cv_oss;
        cv_oss << std::fixed << std::setprecision(2) << r.stats.cv_pct << "%";
        if (include_semantics) {
            out << "| `" << r.scenario << "` | `" << r.library << "` | " << r.semantics
                << " | " << r.workers << " | " << format_duration(r.stats.median_ns)
                << " | " << format_duration(r.stats.iqr_ns) << " | " << cv_oss.str()
                << " | " << format_rate(r.stats.median_items_per_sec) << " |\n";
        } else {
            out << "| `" << r.scenario << "` | `" << r.library << "` | " << r.producers
                << " | " << r.workers << " | " << format_duration(r.stats.median_ns)
                << " | " << format_duration(r.stats.iqr_ns) << " | " << cv_oss.str()
                << " | " << format_rate(r.stats.median_items_per_sec) << " |\n";
        }
    }
    return out.str();
}

inline auto build_json_report(const std::string& title,
                              const HardwareMetadata& meta,
                              const std::vector<BenchmarkRecord>& records) -> std::string {
    std::ostringstream out;
    out << std::fixed << std::setprecision(3);
    out << "{\n";
    out << "  \"title\": \"" << json_escape(title) << "\",\n";
    out << "  \"hardware\": {\n";
    out << "    \"os\": \"" << json_escape(meta.os) << "\",\n";
    out << "    \"cpu_model\": \"" << json_escape(meta.cpu_model) << "\",\n";
    out << "    \"physical_cores\": " << meta.physical_cores << ",\n";
    out << "    \"logical_cores\": " << meta.logical_cores << ",\n";
    out << "    \"numa_nodes\": " << meta.numa_nodes << ",\n";
    out << "    \"compiler\": \"" << json_escape(meta.compiler) << "\",\n";
    out << "    \"build_flags\": \"" << json_escape(meta.build_flags) << "\",\n";
    out << "    \"repetitions\": " << meta.repetitions << "\n";
    out << "  },\n";
    out << "  \"benchmarks\": [\n";
    for (std::size_t i = 0; i < records.size(); ++i) {
        const auto& r = records[i];
        out << "    {\n";
        out << "      \"suite\": \"" << json_escape(r.suite) << "\",\n";
        out << "      \"scenario\": \"" << json_escape(r.scenario) << "\",\n";
        out << "      \"library\": \"" << json_escape(r.library) << "\",\n";
        out << "      \"semantics\": \"" << json_escape(r.semantics) << "\",\n";
        out << "      \"producers\": " << r.producers << ",\n";
        out << "      \"workers\": " << r.workers << ",\n";
        out << "      \"items\": " << r.items << ",\n";
        out << "      \"median_ns\": " << r.stats.median_ns << ",\n";
        out << "      \"q1_ns\": " << r.stats.q1_ns << ",\n";
        out << "      \"q3_ns\": " << r.stats.q3_ns << ",\n";
        out << "      \"iqr_ns\": " << r.stats.iqr_ns << ",\n";
        out << "      \"mean_ns\": " << r.stats.mean_ns << ",\n";
        out << "      \"stddev_ns\": " << r.stats.stddev_ns << ",\n";
        out << "      \"cv_pct\": " << r.stats.cv_pct << ",\n";
        out << "      \"median_items_per_sec\": " << r.stats.median_items_per_sec << ",\n";
        out << "      \"samples_ns\": [";
        for (std::size_t j = 0; j < r.samples_ns.size(); ++j) {
            out << r.samples_ns[j] << (j + 1 < r.samples_ns.size() ? ", " : "");
        }
        out << "]\n";
        out << "    }" << (i + 1 < records.size() ? "," : "") << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    return out.str();
}

inline void emit_reports(const std::string& title,
                         const HardwareMetadata& meta,
                         const std::vector<BenchmarkRecord>& records,
                         const CliOptions& opts,
                         bool include_semantics) {
    const std::string md = build_markdown_report(title, meta, records, include_semantics);
    std::cout << md << "\n";

    if (!opts.markdown_path.empty()) {
        std::ofstream mf(opts.markdown_path);
        mf << md;
    }
    if (!opts.json_path.empty()) {
        std::ofstream jf(opts.json_path);
        jf << build_json_report(title, meta, records);
    }
}

}  // namespace kcenon::thread::bench_report
