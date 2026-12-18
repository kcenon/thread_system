#pragma once

// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2025, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

#include <kcenon/common/interfaces/monitoring_interface.h>
#include <iostream>
#include <deque>
#include <mutex>
#include <thread>
#include <atomic>

/**
 * @brief Mock monitoring implementation for demonstration
 *
 * In a real application, this would be replaced with:
 * #include <monitoring_system/monitoring.h>
 * using monitoring_module::monitoring;
 *
 * @note Issue #312: Updated to implement common::interfaces::IMonitor
 */
class mock_monitoring : public kcenon::common::interfaces::IMonitor {
public:
    mock_monitoring()
        : active_(false)
        , total_collections_(0)
        , max_history_(100) {
    }

    ~mock_monitoring() {
        stop();
    }

    kcenon::common::VoidResult record_metric(const std::string& name, double value) override {
        std::lock_guard<std::mutex> lock(mutex_);
        current_snapshot_.add_metric(name, value);
        return kcenon::common::ok();
    }

    kcenon::common::VoidResult record_metric(
        const std::string& name,
        double value,
        const std::unordered_map<std::string, std::string>& tags) override {
        std::lock_guard<std::mutex> lock(mutex_);
        kcenon::common::interfaces::metric_value mv(name, value);
        mv.tags = tags;
        current_snapshot_.metrics.push_back(mv);
        return kcenon::common::ok();
    }

    kcenon::common::Result<kcenon::common::interfaces::metrics_snapshot> get_metrics() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return kcenon::common::ok(current_snapshot_);
    }

    kcenon::common::Result<kcenon::common::interfaces::health_check_result> check_health() override {
        kcenon::common::interfaces::health_check_result result;
        result.status = active_.load()
            ? kcenon::common::interfaces::health_status::healthy
            : kcenon::common::interfaces::health_status::unknown;
        result.message = active_.load() ? "Monitoring active" : "Monitoring inactive";
        return kcenon::common::ok(result);
    }

    kcenon::common::VoidResult reset() override {
        std::lock_guard<std::mutex> lock(mutex_);
        current_snapshot_ = {};
        history_.clear();
        total_collections_.store(0);
        return kcenon::common::ok();
    }

    bool is_active() const {
        return active_.load();
    }

    void start() {
        if (!active_.exchange(true)) {
            std::cout << "[MockMonitoring] Started" << std::endl;
            collection_thread_ = std::thread(&mock_monitoring::collect_loop, this);
        }
    }

    void stop() {
        if (active_.exchange(false)) {
            if (collection_thread_.joinable()) {
                collection_thread_.join();
            }
            std::cout << "[MockMonitoring] Stopped" << std::endl;
        }
    }

    struct monitoring_stats {
        std::uint64_t total_collections;
    };

    monitoring_stats get_stats() const {
        return {total_collections_.load()};
    }

private:
    void collect_loop() {
        while (active_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));

            if (active_.load()) {
                std::lock_guard<std::mutex> lock(mutex_);

                // Store snapshot in history
                history_.push_back(current_snapshot_);
                if (history_.size() > max_history_) {
                    history_.pop_front();
                }

                total_collections_.fetch_add(1);
            }
        }
    }

private:
    kcenon::common::interfaces::metrics_snapshot current_snapshot_;
    std::deque<kcenon::common::interfaces::metrics_snapshot> history_;
    mutable std::mutex mutex_;

    std::atomic<bool> active_;
    std::thread collection_thread_;
    std::atomic<std::uint64_t> total_collections_;
    const size_t max_history_;
};
