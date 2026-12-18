// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// See the LICENSE file in the project root for full license information.

// Regression tests for Issue #771: a job that throws must be handled as a
// failed job, must not leave thread_worker::current_job_ pointing at the
// destroyed job, and must not terminate the process when the exception type
// does not derive from std::exception.

#include <gtest/gtest.h>

#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/job_queue.h>
#include <kcenon/thread/core/thread_base.h>
#include <kcenon/thread/core/thread_worker.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>

namespace kcenon::thread::test {
namespace {

constexpr auto wait_limit = std::chrono::seconds(5);

template <typename Predicate>
auto wait_until(Predicate pred, std::chrono::milliseconds timeout = wait_limit) -> bool {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!pred()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

auto make_std_throwing_job(std::atomic<int>& started) -> std::unique_ptr<job> {
    return std::make_unique<callback_job>([&started]() -> kcenon::common::VoidResult {
        started.fetch_add(1, std::memory_order_relaxed);
        throw std::runtime_error("job failure");
    });
}

auto make_int_throwing_job(std::atomic<int>& started) -> std::unique_ptr<job> {
    return std::make_unique<callback_job>([&started]() -> kcenon::common::VoidResult {
        started.fetch_add(1, std::memory_order_relaxed);
        throw 42;
    });
}

auto make_counting_job(std::atomic<int>& completed) -> std::unique_ptr<job> {
    return std::make_unique<callback_job>([&completed]() -> kcenon::common::VoidResult {
        completed.fetch_add(1, std::memory_order_relaxed);
        return kcenon::common::ok();
    });
}

class WorkerJobExceptionTest : public ::testing::Test {
protected:
    void SetUp() override {
        worker_ = std::make_unique<thread_worker>();
        worker_->set_context(thread_context{});
        queue_ = std::make_shared<job_queue>();
        worker_->set_job_queue(queue_);
        ASSERT_FALSE(worker_->start().is_err());
    }

    void TearDown() override {
        if (worker_ && worker_->is_running()) {
            (void)stop_worker();
        }
    }

    // A worker used without a pool blocks in job_queue::dequeue() while idle,
    // so the queue is stopped first, as thread_pool::stop() does.
    // thread_base::stop() still calls on_stop_requested() before it joins.
    auto stop_worker() -> common::VoidResult {
        queue_->stop();
        return worker_->stop();
    }

    std::unique_ptr<thread_worker> worker_;
    std::shared_ptr<job_queue> queue_;
};

// The exception is converted into a job failure, so the worker's accounting
// runs. stop() then reads current_job_: with a dangling pointer this is a
// use-after-free that the sanitizer builds report.
TEST_F(WorkerJobExceptionTest, StdExceptionIsCountedAsFailedJobAndStopIsSafe) {
    std::atomic<int> started{0};
    ASSERT_FALSE(queue_->enqueue(make_std_throwing_job(started)).is_err());

    ASSERT_TRUE(wait_until([this] { return worker_->get_jobs_failed() == 1; }));
    EXPECT_EQ(started.load(), 1);
    EXPECT_EQ(worker_->get_jobs_completed(), 0u);

    ASSERT_TRUE(wait_until([this] { return worker_->is_idle(); }));
    EXPECT_FALSE(stop_worker().is_err());
}

// set_job_queue() waits until current_job_ is null. If a throwing job left the
// pointer set, the replacement would block until some later job completed.
TEST_F(WorkerJobExceptionTest, QueueReplacementAfterThrowingJobDoesNotBlock) {
    std::atomic<int> started{0};
    ASSERT_FALSE(queue_->enqueue(make_std_throwing_job(started)).is_err());
    ASSERT_TRUE(wait_until([&started] { return started.load() == 1; }));

    std::atomic<int> unblock_completed{0};  // outlives the job that uses it
    auto replacement = std::make_shared<job_queue>();
    auto replaced = std::async(std::launch::async,
                               [this, replacement] { worker_->set_job_queue(replacement); });

    const bool finished = replaced.wait_for(wait_limit) == std::future_status::ready;
    if (!finished) {
        // Unblock the helper thread so the test can fail without hanging:
        // completing any job clears current_job_.
        (void)queue_->enqueue(make_counting_job(unblock_completed));
    }
    replaced.get();
    queue_ = replacement;  // the worker now waits on the replacement queue
    EXPECT_TRUE(finished) << "set_job_queue() blocked after a job threw";
}

// A type that does not derive from std::exception used to leave the thread
// function and call std::terminate. The worker must survive and keep working.
TEST_F(WorkerJobExceptionTest, NonStdExceptionDoesNotTerminateAndWorkerContinues) {
    std::atomic<int> started{0};
    std::atomic<int> completed{0};
    ASSERT_FALSE(queue_->enqueue(make_int_throwing_job(started)).is_err());
    ASSERT_FALSE(queue_->enqueue(make_counting_job(completed)).is_err());

    ASSERT_TRUE(wait_until([&completed] { return completed.load() == 1; }));
    EXPECT_EQ(started.load(), 1);
    EXPECT_EQ(worker_->get_jobs_failed(), 1u);
    EXPECT_EQ(worker_->get_jobs_completed(), 1u);
}

// A throwing job is a job failure, not a worker failure: it must not trigger
// the worker's exponential backoff or its stop after ten consecutive failures.
// With the backoff, twelve throwing jobs would take far longer than the limit
// and the worker would exit before the last job.
TEST_F(WorkerJobExceptionTest, ConsecutiveThrowingJobsDoNotStallOrStopWorker) {
    constexpr int throwing_jobs = 12;
    std::atomic<int> started{0};
    std::atomic<int> completed{0};
    for (int i = 0; i < throwing_jobs; ++i) {
        ASSERT_FALSE(queue_->enqueue(make_std_throwing_job(started)).is_err());
    }
    ASSERT_FALSE(queue_->enqueue(make_counting_job(completed)).is_err());

    ASSERT_TRUE(wait_until([&completed] { return completed.load() == 1; }));
    EXPECT_EQ(started.load(), throwing_jobs);
    EXPECT_EQ(worker_->get_jobs_failed(), static_cast<std::uint64_t>(throwing_jobs));
    EXPECT_TRUE(worker_->is_running());
}

// thread_base itself must also survive a non-std exception from do_work(),
// for derived classes that do not catch inside do_work().
class int_throwing_base_worker : public thread_base {
public:
    int_throwing_base_worker() : thread_base("int_throwing_base_worker") {}

    int_throwing_base_worker(const int_throwing_base_worker&) = delete;
    auto operator=(const int_throwing_base_worker&) -> int_throwing_base_worker& = delete;
    int_throwing_base_worker(int_throwing_base_worker&&) = delete;
    auto operator=(int_throwing_base_worker&&) -> int_throwing_base_worker& = delete;

    ~int_throwing_base_worker() override { stop(); }

    [[nodiscard]] auto calls() const -> int { return calls_.load(); }

protected:
    auto should_continue_work() const -> bool override { return calls_.load() < 2; }

    auto do_work() -> common::VoidResult override {
        if (calls_.fetch_add(1) == 0) {
            throw 42;
        }
        return common::ok();
    }

private:
    std::atomic<int> calls_{0};
};

TEST(ThreadBaseExceptionTest, NonStdExceptionFromDoWorkDoesNotTerminate) {
    int_throwing_base_worker worker;
    ASSERT_FALSE(worker.start().is_err());

    // The second call happens after the first failure's backoff (100 ms).
    ASSERT_TRUE(wait_until([&worker] { return worker.calls() == 2; }));
    EXPECT_FALSE(worker.stop().is_err());
}

}  // namespace
}  // namespace kcenon::thread::test
