// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Copyright (c) 2024, 🍀☀🌕🌥 🌊
// See the LICENSE file in the project root for full license information.

/**
 * @file job_composition_test.cpp
 * @brief Unit tests for job composition pattern (with_*() methods)
 *
 * Tests the new composition-based job configuration pattern introduced
 * as part of the "Composition over Inheritance" refactoring initiative.
 */

#include <gtest/gtest.h>
#include <kcenon/thread/core/job.h>
#include <kcenon/thread/core/job_builder.h>
#include <kcenon/thread/core/callback_job.h>
#include <kcenon/thread/core/cancellation_token.h>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

using namespace kcenon::thread;

/**
 * @class JobCompositionTest
 * @brief Test fixture for job composition functionality
 */
class JobCompositionTest : public ::testing::Test
{
protected:
	void SetUp() override
	{
		callback_invoked = false;
		error_callback_invoked = false;
		received_result_ok = false;
		received_error_code = 0;
		received_error_message.clear();
	}

	bool callback_invoked{false};
	bool error_callback_invoked{false};
	bool received_result_ok{false};
	int received_error_code{0};
	std::string received_error_message;
};

// ============================================================================
// Basic Composition Tests
// ============================================================================

TEST_F(JobCompositionTest, JobHasNoComponentsByDefault)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	EXPECT_FALSE(job->has_components());
}

TEST_F(JobCompositionTest, JobHasComponentsAfterWithOnComplete)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	job->with_on_complete([](auto) {});

	EXPECT_TRUE(job->has_components());
}

TEST_F(JobCompositionTest, JobHasComponentsAfterWithOnError)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	job->with_on_error([](const auto&) {});

	EXPECT_TRUE(job->has_components());
}

TEST_F(JobCompositionTest, JobHasComponentsAfterWithPriority)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	job->with_priority(job_priority::high);

	EXPECT_TRUE(job->has_components());
}

// ============================================================================
// Priority Tests
// ============================================================================

TEST_F(JobCompositionTest, DefaultPriorityIsNormal)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	EXPECT_EQ(job->get_priority(), job_priority::normal);
}

TEST_F(JobCompositionTest, PriorityCanBeSetToHigh)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	job->with_priority(job_priority::high);

	EXPECT_EQ(job->get_priority(), job_priority::high);
}

TEST_F(JobCompositionTest, PriorityCanBeSetToLowest)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	job->with_priority(job_priority::lowest);

	EXPECT_EQ(job->get_priority(), job_priority::lowest);
}

TEST_F(JobCompositionTest, PriorityCanBeSetToRealtime)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	job->with_priority(job_priority::realtime);

	EXPECT_EQ(job->get_priority(), job_priority::realtime);
}

// ============================================================================
// Fluent Interface Tests
// ============================================================================

TEST_F(JobCompositionTest, WithOnCompleteReturnsJobReference)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	auto& ref = job->with_on_complete([](auto) {});

	EXPECT_EQ(&ref, job.get());
}

TEST_F(JobCompositionTest, WithOnErrorReturnsJobReference)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	auto& ref = job->with_on_error([](const auto&) {});

	EXPECT_EQ(&ref, job.get());
}

TEST_F(JobCompositionTest, WithPriorityReturnsJobReference)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	auto& ref = job->with_priority(job_priority::high);

	EXPECT_EQ(&ref, job.get());
}

TEST_F(JobCompositionTest, MethodChainingWorks)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	job->with_priority(job_priority::high)
		.with_on_complete([](auto) {})
		.with_on_error([](const auto&) {});

	EXPECT_TRUE(job->has_components());
	EXPECT_EQ(job->get_priority(), job_priority::high);
}

// ============================================================================
// Callback Invocation Tests (via invoke_callbacks)
// ============================================================================

/**
 * @class TestableJob
 * @brief Job that exposes invoke_callbacks for testing
 */
class TestableJob : public job
{
public:
	explicit TestableJob(const std::string& name = "testable_job")
		: job(name)
	{
	}

	[[nodiscard]] auto do_work() -> kcenon::common::VoidResult override
	{
		auto result = work_function_();
		invoke_callbacks(result);
		return result;
	}

	void set_work(std::function<kcenon::common::VoidResult()> fn)
	{
		work_function_ = std::move(fn);
	}

private:
	std::function<kcenon::common::VoidResult()> work_function_ = []() {
		return kcenon::common::ok();
	};
};

TEST_F(JobCompositionTest, OnCompleteCallbackInvokedOnSuccess)
{
	auto job = std::make_unique<TestableJob>("success_job");
	job->set_work([]() { return kcenon::common::ok(); });

	job->with_on_complete([this](auto result) {
		callback_invoked = true;
		received_result_ok = result.is_ok();
	});

	auto result = job->do_work();

	EXPECT_TRUE(result.is_ok());
	EXPECT_TRUE(callback_invoked);
	EXPECT_TRUE(received_result_ok);
}

TEST_F(JobCompositionTest, OnCompleteCallbackInvokedOnError)
{
	auto job = std::make_unique<TestableJob>("error_job");
	job->set_work([]() {
		return kcenon::common::error_info{-100, "Test error", "test"};
	});

	job->with_on_complete([this](auto result) {
		callback_invoked = true;
		received_result_ok = result.is_ok();
		if (result.is_err())
		{
			received_error_code = result.error().code;
			received_error_message = result.error().message;
		}
	});

	auto result = job->do_work();

	EXPECT_TRUE(result.is_err());
	EXPECT_TRUE(callback_invoked);
	EXPECT_FALSE(received_result_ok);
	EXPECT_EQ(received_error_code, -100);
	EXPECT_EQ(received_error_message, "Test error");
}

TEST_F(JobCompositionTest, OnErrorCallbackNotInvokedOnSuccess)
{
	auto job = std::make_unique<TestableJob>("success_job");
	job->set_work([]() { return kcenon::common::ok(); });

	job->with_on_error([this](const auto&) {
		error_callback_invoked = true;
	});

	auto result = job->do_work();

	EXPECT_TRUE(result.is_ok());
	EXPECT_FALSE(error_callback_invoked);
}

TEST_F(JobCompositionTest, OnErrorCallbackInvokedOnError)
{
	auto job = std::make_unique<TestableJob>("error_job");
	job->set_work([]() {
		return kcenon::common::error_info{-200, "Error message", "test"};
	});

	job->with_on_error([this](const auto& err) {
		error_callback_invoked = true;
		received_error_code = err.code;
		received_error_message = err.message;
	});

	auto result = job->do_work();

	EXPECT_TRUE(result.is_err());
	EXPECT_TRUE(error_callback_invoked);
	EXPECT_EQ(received_error_code, -200);
	EXPECT_EQ(received_error_message, "Error message");
}

TEST_F(JobCompositionTest, BothCallbacksInvokedOnError)
{
	auto job = std::make_unique<TestableJob>("error_job");
	job->set_work([]() {
		return kcenon::common::error_info{-300, "Both callbacks", "test"};
	});

	job->with_on_error([this](const auto&) {
		error_callback_invoked = true;
	});

	job->with_on_complete([this](auto) {
		callback_invoked = true;
	});

	auto result = job->do_work();

	EXPECT_TRUE(result.is_err());
	EXPECT_TRUE(error_callback_invoked);
	EXPECT_TRUE(callback_invoked);
}

// ============================================================================
// Memory Efficiency Tests
// ============================================================================

TEST_F(JobCompositionTest, NoMemoryAllocatedWithoutComposition)
{
	auto job1 = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"job1"
	);

	auto job2 = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"job2"
	);

	// Both jobs should have no components (lazy initialization)
	EXPECT_FALSE(job1->has_components());
	EXPECT_FALSE(job2->has_components());
}

TEST_F(JobCompositionTest, ComponentsAllocatedOnlyWhenNeeded)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	EXPECT_FALSE(job->has_components());

	// This should trigger allocation
	job->with_priority(job_priority::high);

	EXPECT_TRUE(job->has_components());
}

// ============================================================================
// Priority Enum Tests
// ============================================================================

TEST_F(JobCompositionTest, PriorityEnumValuesAreOrdered)
{
	EXPECT_LT(static_cast<int>(job_priority::lowest), static_cast<int>(job_priority::low));
	EXPECT_LT(static_cast<int>(job_priority::low), static_cast<int>(job_priority::normal));
	EXPECT_LT(static_cast<int>(job_priority::normal), static_cast<int>(job_priority::high));
	EXPECT_LT(static_cast<int>(job_priority::high), static_cast<int>(job_priority::highest));
	EXPECT_LT(static_cast<int>(job_priority::highest), static_cast<int>(job_priority::realtime));
}

TEST_F(JobCompositionTest, AllPriorityLevelsCanBeSet)
{
	const job_priority priorities[] = {
		job_priority::lowest,
		job_priority::low,
		job_priority::normal,
		job_priority::high,
		job_priority::highest,
		job_priority::realtime
	};

	for (auto priority : priorities)
	{
		auto job = std::make_unique<callback_job>(
			[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
			"test_job"
		);
		job->with_priority(priority);
		EXPECT_EQ(job->get_priority(), priority);
	}
}

// ============================================================================
// Retry Policy Tests
// ============================================================================

TEST_F(JobCompositionTest, NoRetryPolicyByDefault)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	EXPECT_FALSE(job->get_retry_policy().has_value());
}

TEST_F(JobCompositionTest, RetryPolicyCanBeSet)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	auto policy = retry_policy::fixed(3, std::chrono::milliseconds(100));
	job->with_retry(policy);

	EXPECT_TRUE(job->get_retry_policy().has_value());
	EXPECT_EQ(job->get_retry_policy()->get_max_attempts(), 3);
	EXPECT_EQ(job->get_retry_policy()->get_initial_delay(), std::chrono::milliseconds(100));
}

TEST_F(JobCompositionTest, WithRetryReturnsJobReference)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	auto& ref = job->with_retry(retry_policy::no_retry());

	EXPECT_EQ(&ref, job.get());
}

TEST_F(JobCompositionTest, ExponentialBackoffRetryPolicy)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	auto policy = retry_policy::exponential_backoff(5, std::chrono::milliseconds(50), 2.0);
	job->with_retry(policy);

	auto retrieved = job->get_retry_policy();
	EXPECT_TRUE(retrieved.has_value());
	EXPECT_EQ(retrieved->get_strategy(), retry_strategy::exponential_backoff);
	EXPECT_EQ(retrieved->get_max_attempts(), 5);
	EXPECT_EQ(retrieved->get_initial_delay(), std::chrono::milliseconds(50));
	EXPECT_DOUBLE_EQ(retrieved->get_multiplier(), 2.0);
}

// ============================================================================
// Timeout Tests
// ============================================================================

TEST_F(JobCompositionTest, NoTimeoutByDefault)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	EXPECT_FALSE(job->get_timeout().has_value());
}

TEST_F(JobCompositionTest, TimeoutCanBeSet)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	job->with_timeout(std::chrono::milliseconds(5000));

	EXPECT_TRUE(job->get_timeout().has_value());
	EXPECT_EQ(job->get_timeout().value(), std::chrono::milliseconds(5000));
}

TEST_F(JobCompositionTest, WithTimeoutReturnsJobReference)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	auto& ref = job->with_timeout(std::chrono::seconds(30));

	EXPECT_EQ(&ref, job.get());
}

// ============================================================================
// Cancellation Composition Tests
// ============================================================================

TEST_F(JobCompositionTest, NoExplicitCancellationByDefault)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	EXPECT_FALSE(job->has_explicit_cancellation());
}

TEST_F(JobCompositionTest, WithCancellationSetsToken)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	cancellation_token token;
	job->with_cancellation(token);

	EXPECT_TRUE(job->has_explicit_cancellation());
	EXPECT_TRUE(job->has_components());
}

TEST_F(JobCompositionTest, WithCancellationReturnsJobReference)
{
	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	cancellation_token token;
	auto& ref = job->with_cancellation(token);

	EXPECT_EQ(&ref, job.get());
}

// ============================================================================
// Combined Composition Tests
// ============================================================================

TEST_F(JobCompositionTest, AllCompositionMethodsCanBeChained)
{
	cancellation_token token;

	auto job = std::make_unique<callback_job>(
		[]() -> kcenon::common::VoidResult { return kcenon::common::ok(); },
		"test_job"
	);

	job->with_priority(job_priority::high)
		.with_cancellation(token)
		.with_retry(retry_policy::fixed(3, std::chrono::milliseconds(100)))
		.with_timeout(std::chrono::seconds(30))
		.with_on_complete([](auto) {})
		.with_on_error([](const auto&) {});

	EXPECT_TRUE(job->has_components());
	EXPECT_EQ(job->get_priority(), job_priority::high);
	EXPECT_TRUE(job->has_explicit_cancellation());
	EXPECT_TRUE(job->get_retry_policy().has_value());
	EXPECT_TRUE(job->get_timeout().has_value());
}

// ============================================================================
// Retry Policy Class Tests
// ============================================================================

TEST(RetryPolicyTest, NoRetryPolicyHasCorrectDefaults)
{
	auto policy = retry_policy::no_retry();

	EXPECT_EQ(policy.get_strategy(), retry_strategy::none);
	EXPECT_EQ(policy.get_max_attempts(), 1);
	EXPECT_FALSE(policy.is_retry_enabled());
}

TEST(RetryPolicyTest, FixedPolicyConfiguration)
{
	auto policy = retry_policy::fixed(5, std::chrono::milliseconds(200));

	EXPECT_EQ(policy.get_strategy(), retry_strategy::fixed);
	EXPECT_EQ(policy.get_max_attempts(), 5);
	EXPECT_EQ(policy.get_initial_delay(), std::chrono::milliseconds(200));
	EXPECT_TRUE(policy.is_retry_enabled());
}

TEST(RetryPolicyTest, LinearPolicyConfiguration)
{
	auto policy = retry_policy::linear(4, std::chrono::milliseconds(100));

	EXPECT_EQ(policy.get_strategy(), retry_strategy::linear);
	EXPECT_EQ(policy.get_max_attempts(), 4);
	EXPECT_EQ(policy.get_initial_delay(), std::chrono::milliseconds(100));
	EXPECT_TRUE(policy.is_retry_enabled());
}

TEST(RetryPolicyTest, ExponentialBackoffPolicyConfiguration)
{
	auto policy = retry_policy::exponential_backoff(
		6,
		std::chrono::milliseconds(50),
		3.0,
		std::chrono::milliseconds(5000),
		true
	);

	EXPECT_EQ(policy.get_strategy(), retry_strategy::exponential_backoff);
	EXPECT_EQ(policy.get_max_attempts(), 6);
	EXPECT_EQ(policy.get_initial_delay(), std::chrono::milliseconds(50));
	EXPECT_DOUBLE_EQ(policy.get_multiplier(), 3.0);
	EXPECT_EQ(policy.get_max_delay(), std::chrono::milliseconds(5000));
	EXPECT_TRUE(policy.uses_jitter());
	EXPECT_TRUE(policy.is_retry_enabled());
}

TEST(RetryPolicyTest, AttemptTracking)
{
	auto policy = retry_policy::fixed(3, std::chrono::milliseconds(100));

	EXPECT_EQ(policy.get_current_attempt(), 0);
	EXPECT_TRUE(policy.has_attempts_remaining());

	policy.record_attempt();
	EXPECT_EQ(policy.get_current_attempt(), 1);
	EXPECT_TRUE(policy.has_attempts_remaining());

	policy.record_attempt();
	EXPECT_EQ(policy.get_current_attempt(), 2);
	EXPECT_FALSE(policy.has_attempts_remaining());
}

TEST(RetryPolicyCompositionTest, ResetClearsAttemptCounter)
{
	auto policy = retry_policy::fixed(3, std::chrono::milliseconds(100));

	policy.record_attempt();
	policy.record_attempt();
	EXPECT_EQ(policy.get_current_attempt(), 2);

	policy.reset();
	EXPECT_EQ(policy.get_current_attempt(), 0);
	EXPECT_TRUE(policy.has_attempts_remaining());
}

TEST(RetryPolicyTest, FixedDelayCalculation)
{
	auto policy = retry_policy::fixed(3, std::chrono::milliseconds(100));

	// Initial attempt (0) has no delay
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(0));

	policy.record_attempt();
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(100));

	policy.record_attempt();
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(100));
}

TEST(RetryPolicyTest, LinearDelayCalculation)
{
	auto policy = retry_policy::linear(5, std::chrono::milliseconds(100));

	// Initial attempt (0) has no delay
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(0));

	policy.record_attempt();  // attempt 1
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(100));

	policy.record_attempt();  // attempt 2
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(200));

	policy.record_attempt();  // attempt 3
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(300));
}

TEST(RetryPolicyTest, ExponentialDelayCalculation)
{
	auto policy = retry_policy::exponential_backoff(
		5,
		std::chrono::milliseconds(100),
		2.0,
		std::chrono::milliseconds(10000),
		false
	);

	// Initial attempt (0) has no delay
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(0));

	policy.record_attempt();  // attempt 1: 100 * 2^0 = 100
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(100));

	policy.record_attempt();  // attempt 2: 100 * 2^1 = 200
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(200));

	policy.record_attempt();  // attempt 3: 100 * 2^2 = 400
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(400));

	policy.record_attempt();  // attempt 4: 100 * 2^3 = 800
	EXPECT_EQ(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(800));
}

TEST(RetryPolicyTest, MaxDelayIsCapped)
{
	auto policy = retry_policy::exponential_backoff(
		10,
		std::chrono::milliseconds(100),
		2.0,
		std::chrono::milliseconds(500),  // Cap at 500ms
		false
	);

	// Record enough attempts to exceed cap
	for (int i = 0; i < 5; ++i)
	{
		policy.record_attempt();
	}

	// Delay should be capped at 500ms
	EXPECT_LE(policy.get_delay_for_current_attempt(), std::chrono::milliseconds(500));
}

TEST(RetryPolicyTest, ToStringOutput)
{
	auto none_policy = retry_policy::no_retry();
	EXPECT_EQ(none_policy.to_string(), "retry_policy(none)");

	auto fixed_policy = retry_policy::fixed(3, std::chrono::milliseconds(100));
	EXPECT_NE(fixed_policy.to_string().find("fixed"), std::string::npos);
	EXPECT_NE(fixed_policy.to_string().find("attempts=3"), std::string::npos);

	auto exp_policy = retry_policy::exponential_backoff(5);
	EXPECT_NE(exp_policy.to_string().find("exponential"), std::string::npos);
}

// ============================================================================
// Job Builder Tests
// ============================================================================

/**
 * @class JobBuilderTest
 * @brief Test fixture for job_builder functionality
 */
class JobBuilderTest : public ::testing::Test
{
protected:
	void SetUp() override
	{
		work_executed = false;
		callback_invoked = false;
		error_callback_invoked = false;
		received_result_ok = false;
		received_error_code = 0;
		received_error_message.clear();
	}

	bool work_executed{false};
	bool callback_invoked{false};
	bool error_callback_invoked{false};
	bool received_result_ok{false};
	int received_error_code{0};
	std::string received_error_message;
};

TEST_F(JobBuilderTest, BasicJobCreation)
{
	auto job = job_builder()
		.name("basic_job")
		.work([this]() {
			work_executed = true;
			return kcenon::common::ok();
		})
		.build();

	ASSERT_NE(job, nullptr);
	EXPECT_EQ(job->get_name(), "basic_job");

	auto result = job->do_work();
	EXPECT_TRUE(result.is_ok());
	EXPECT_TRUE(work_executed);
}

TEST_F(JobBuilderTest, DefaultNameWhenNotSpecified)
{
	auto job = job_builder()
		.work([]() { return kcenon::common::ok(); })
		.build();

	ASSERT_NE(job, nullptr);
	EXPECT_EQ(job->get_name(), "builder_job");
}

TEST_F(JobBuilderTest, JobWithPriority)
{
	auto job = job_builder()
		.name("priority_job")
		.work([]() { return kcenon::common::ok(); })
		.priority(job_priority::high)
		.build();

	EXPECT_EQ(job->get_priority(), job_priority::high);
}

TEST_F(JobBuilderTest, JobWithOnCompleteCallback)
{
	auto job = job_builder()
		.name("callback_job")
		.work([]() { return kcenon::common::ok(); })
		.on_complete([this](auto result) {
			callback_invoked = true;
			received_result_ok = result.is_ok();
		})
		.build();

	auto result = job->do_work();

	EXPECT_TRUE(result.is_ok());
	EXPECT_TRUE(callback_invoked);
	EXPECT_TRUE(received_result_ok);
}

TEST_F(JobBuilderTest, JobWithOnErrorCallback)
{
	auto job = job_builder()
		.name("error_callback_job")
		.work([]() {
			return kcenon::common::error_info{-100, "Test error", "test"};
		})
		.on_error([this](const auto& err) {
			error_callback_invoked = true;
			received_error_code = err.code;
			received_error_message = err.message;
		})
		.build();

	auto result = job->do_work();

	EXPECT_TRUE(result.is_err());
	EXPECT_TRUE(error_callback_invoked);
	EXPECT_EQ(received_error_code, -100);
	EXPECT_EQ(received_error_message, "Test error");
}

TEST_F(JobBuilderTest, JobWithRetryPolicy)
{
	auto job = job_builder()
		.name("retry_job")
		.work([]() { return kcenon::common::ok(); })
		.retry(retry_policy::exponential_backoff(3))
		.build();

	auto policy = job->get_retry_policy();
	EXPECT_TRUE(policy.has_value());
	EXPECT_EQ(policy->get_max_attempts(), 3);
	EXPECT_EQ(policy->get_strategy(), retry_strategy::exponential_backoff);
}

TEST_F(JobBuilderTest, JobWithTimeout)
{
	auto job = job_builder()
		.name("timeout_job")
		.work([]() { return kcenon::common::ok(); })
		.timeout(std::chrono::seconds(30))
		.build();

	auto timeout = job->get_timeout();
	EXPECT_TRUE(timeout.has_value());
	EXPECT_EQ(timeout.value(), std::chrono::seconds(30));
}

TEST_F(JobBuilderTest, JobWithCancellation)
{
	cancellation_token token;

	auto job = job_builder()
		.name("cancellable_job")
		.work([]() { return kcenon::common::ok(); })
		.cancellation(token)
		.build();

	EXPECT_TRUE(job->has_explicit_cancellation());
}

TEST_F(JobBuilderTest, JobWithCancellationChecksDuringExecution)
{
	cancellation_token token;
	token.cancel();

	auto job = job_builder()
		.name("cancellable_job")
		.work([]() { return kcenon::common::ok(); })
		.cancellation(token)
		.build();

	auto result = job->do_work();
	EXPECT_TRUE(result.is_err());
}

TEST_F(JobBuilderTest, FullCompositionChain)
{
	cancellation_token token;

	auto job = job_builder()
		.name("full_composition_job")
		.work([this]() {
			work_executed = true;
			return kcenon::common::ok();
		})
		.priority(job_priority::realtime)
		.cancellation(token)
		.retry(retry_policy::fixed(5, std::chrono::milliseconds(100)))
		.timeout(std::chrono::minutes(5))
		.on_complete([this](auto result) {
			callback_invoked = true;
			received_result_ok = result.is_ok();
		})
		.on_error([this](const auto&) {
			error_callback_invoked = true;
		})
		.build();

	EXPECT_EQ(job->get_name(), "full_composition_job");
	EXPECT_EQ(job->get_priority(), job_priority::realtime);
	EXPECT_TRUE(job->has_explicit_cancellation());
	EXPECT_TRUE(job->get_retry_policy().has_value());
	EXPECT_TRUE(job->get_timeout().has_value());

	auto result = job->do_work();
	EXPECT_TRUE(result.is_ok());
	EXPECT_TRUE(work_executed);
	EXPECT_TRUE(callback_invoked);
	EXPECT_TRUE(received_result_ok);
	EXPECT_FALSE(error_callback_invoked);
}

TEST_F(JobBuilderTest, BuildSharedReturnsSharedPtr)
{
	auto job = job_builder()
		.name("shared_job")
		.work([]() { return kcenon::common::ok(); })
		.build_shared();

	ASSERT_NE(job, nullptr);
	EXPECT_EQ(job->get_name(), "shared_job");
}

TEST_F(JobBuilderTest, MakeJobConvenienceFunction)
{
	auto job = make_job()
		.name("convenience_job")
		.work([]() { return kcenon::common::ok(); })
		.build();

	ASSERT_NE(job, nullptr);
	EXPECT_EQ(job->get_name(), "convenience_job");
}

TEST_F(JobBuilderTest, JobWithNoWorkFunctionReturnsError)
{
	auto job = job_builder()
		.name("no_work_job")
		.build();

	auto result = job->do_work();
	EXPECT_TRUE(result.is_err());
}

TEST_F(JobBuilderTest, JobWithDataWork)
{
	std::vector<uint8_t> test_data = {0x01, 0x02, 0x03, 0x04};
	bool data_received = false;
	std::vector<uint8_t> received_data;

	auto job = job_builder()
		.name("data_job")
		.work_with_data(test_data, [&data_received, &received_data](const auto& data) {
			data_received = true;
			received_data = data;
			return kcenon::common::ok();
		})
		.build();

	auto result = job->do_work();

	EXPECT_TRUE(result.is_ok());
	EXPECT_TRUE(data_received);
	EXPECT_EQ(received_data, test_data);
}

// ============================================================================
// Job Builder with Custom Job Type Tests
// ============================================================================

/**
 * @class CustomTestJob
 * @brief Custom job class for testing from<>() method
 */
class CustomTestJob : public job
{
public:
	explicit CustomTestJob(int value, const std::string& name = "custom_test_job")
		: job(name)
		, value_(value)
	{
	}

	[[nodiscard]] auto do_work() -> kcenon::common::VoidResult override
	{
		execution_count_++;
		invoke_callbacks(kcenon::common::ok());
		return kcenon::common::ok();
	}

	[[nodiscard]] auto get_value() const -> int { return value_; }
	[[nodiscard]] static auto get_execution_count() -> int { return execution_count_; }
	static void reset_execution_count() { execution_count_ = 0; }

private:
	int value_;
	static int execution_count_;
};

int CustomTestJob::execution_count_ = 0;

TEST_F(JobBuilderTest, FromCustomJobType)
{
	CustomTestJob::reset_execution_count();

	auto job = job_builder()
		.from<CustomTestJob>(42)
		.priority(job_priority::high)
		.build();

	ASSERT_NE(job, nullptr);

	// Verify it's actually a CustomTestJob
	auto* custom = dynamic_cast<CustomTestJob*>(job.get());
	ASSERT_NE(custom, nullptr);
	EXPECT_EQ(custom->get_value(), 42);
	EXPECT_EQ(job->get_priority(), job_priority::high);

	auto result = job->do_work();
	EXPECT_TRUE(result.is_ok());
	EXPECT_EQ(CustomTestJob::get_execution_count(), 1);
}

TEST_F(JobBuilderTest, FromCustomJobTypeWithCallbacks)
{
	CustomTestJob::reset_execution_count();

	auto job = job_builder()
		.from<CustomTestJob>(100, "named_custom_job")
		.on_complete([this](auto result) {
			callback_invoked = true;
			received_result_ok = result.is_ok();
		})
		.build();

	ASSERT_NE(job, nullptr);
	EXPECT_EQ(job->get_name(), "named_custom_job");

	auto* custom = dynamic_cast<CustomTestJob*>(job.get());
	ASSERT_NE(custom, nullptr);
	EXPECT_EQ(custom->get_value(), 100);

	auto result = job->do_work();
	EXPECT_TRUE(result.is_ok());
	EXPECT_TRUE(callback_invoked);
	EXPECT_TRUE(received_result_ok);
}

// Regression test for Issue #808: default job construction avoids shared_ptr
// allocation via cancellation_token::create_empty(), and null-token ops are safe.
TEST_F(JobCompositionTest, DefaultJobUsesEmptyCancellationToken)
{
	auto plain = std::make_unique<callback_job>([]() { return kcenon::common::ok(); });
	EXPECT_FALSE(plain->has_cancellation_token());
	EXPECT_TRUE(plain->get_cancellation_token().is_empty());
	EXPECT_FALSE(plain->get_cancellation_token().is_cancelled());

	auto empty = cancellation_token::create_empty();
	EXPECT_TRUE(empty.is_empty());
	empty.cancel();
	EXPECT_FALSE(empty.is_cancelled());

	bool cb_called = false;
	empty.register_callback([&cb_called]() { cb_called = true; });
	EXPECT_FALSE(cb_called);

	auto live = cancellation_token::create();
	auto linked = cancellation_token::create_linked({empty, live});
	EXPECT_FALSE(linked.is_empty());
	EXPECT_FALSE(linked.is_cancelled());
	live.cancel();
	EXPECT_TRUE(linked.is_cancelled());

	plain->with_cancellation(linked);
	EXPECT_TRUE(plain->has_cancellation_token());
	EXPECT_TRUE(plain->get_cancellation_token().is_cancelled());
}

// Regression test for Issue #808: callback_job rvalue/move constructors.
TEST_F(JobCompositionTest, CallbackJobMoveConstructionAndRvalueData)
{
	std::atomic<int> hits{0};
	std::function<kcenon::common::VoidResult(void)> void_fn =
		[&hits]() -> kcenon::common::VoidResult {
			hits.fetch_add(1, std::memory_order_relaxed);
			return kcenon::common::ok();
		};
	callback_job j1(std::move(void_fn), "moved_void_cb");
	callback_job j1_moved(std::move(j1));
	EXPECT_TRUE(j1_moved.do_work().is_ok());
	EXPECT_EQ(hits.load(), 1);

	std::function<std::optional<std::string>(void)> opt_fn =
		[&hits]() -> std::optional<std::string> {
			hits.fetch_add(1, std::memory_order_relaxed);
			return std::nullopt;
		};
	callback_job j2(std::move(opt_fn), "moved_opt_cb");
	EXPECT_TRUE(j2.do_work().is_ok());
	EXPECT_EQ(hits.load(), 2);

	std::vector<std::uint8_t> payload{1, 2, 3, 4};
	std::size_t observed_sum = 0;
	callback_job j3(
		[&observed_sum](const std::vector<std::uint8_t>& data) -> kcenon::common::VoidResult {
			for (auto b : data)
			{
				observed_sum += b;
			}
			return kcenon::common::ok();
		},
		std::move(payload),
		"moved_data_cb");
	EXPECT_TRUE(payload.empty());
	EXPECT_TRUE(j3.do_work().is_ok());
	EXPECT_EQ(observed_sum, 10u);
}
