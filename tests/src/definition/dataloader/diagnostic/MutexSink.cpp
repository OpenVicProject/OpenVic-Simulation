#include "openvic-simulation/definition/dataloader/diagnostic/MutexSink.hpp"

#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticBag.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticItem.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticLevel.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_constexpr.hpp>
#include <snitch/snitch_macros_misc.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

namespace {
	std::string to_std(const memory::string& str) {
		return std::string { str.data(), str.size() };
	}

	class CountingMockSink final : public DiagnosticSink {
	public:
		static inline CountingMockSink* last_constructed = nullptr;

		explicit CountingMockSink(size_t seed_value) : seed(seed_value) {
			last_constructed = this;
		}

		void consume(DiagnosticItem const& item) override {
			++consume_count;
			last_message = std::string { item.message().data(), item.message().size() };
		}

		size_t seed = 0;
		size_t consume_count = 0;
		std::string last_message;
	};

	class OpenMockSink : public DiagnosticSink {
	public:
		static inline OpenMockSink* last_constructed = nullptr;

		OpenMockSink() {
			last_constructed = this;
		}

		void consume(DiagnosticItem const& item) override {
			++consume_count;
			messages.emplace_back(item.message().data(), item.message().size());
		}

		size_t consume_count = 0;
		std::vector<std::string> messages;
	};
}

TEST_CASE("N threads delivering M items each land exactly once order-insensitively", "[MutexSink]") {
	constexpr size_t THREAD_COUNT = 4;
	constexpr size_t ITEMS_PER_THREAD = 250;
	constexpr size_t TOTAL = THREAD_COUNT * ITEMS_PER_THREAD;

	DiagnosticBag bag { nullptr };
	std::vector<DiagnosticItem*> items;
	items.reserve(TOTAL);
	std::unordered_map<std::string, DiagnosticLevel> expected {};
	for (size_t i = 0; i < TOTAL; ++i) {
		DiagnosticItem* item = nullptr;
		if (i % 3 == 0) {
			item = &bag.error(nullptr).with_message("mutex message {}", i);
		} else if (i % 3 == 1) {
			item = &bag.warning(nullptr).with_message("mutex message {}", i);
		} else {
			item = &bag.info(nullptr).with_message("mutex message {}", i);
		}
		items.push_back(item);
		expected.emplace(fmt::format("mutex message {}", i), item->level());
	}

	auto inner = memory::make_unique<AccumulatingMockSink>();
	AccumulatingMockSink* inner_raw = inner.get();
	MutexSink<std::mutex, AccumulatingMockSink> sink { std::move(inner) };

	std::vector<std::thread> threads;
	threads.reserve(THREAD_COUNT);
	for (size_t t = 0; t < THREAD_COUNT; ++t) {
		threads.emplace_back([&, t] {
			for (size_t i = t * ITEMS_PER_THREAD; i < (t + 1) * ITEMS_PER_THREAD; ++i) {
				sink.consume(*items[i]);
			}
		});
	}
	for (std::thread& thread : threads) {
		thread.join();
	}

	REQUIRE(inner_raw->records.size() == TOTAL);

	std::unordered_map<std::string, size_t> seen {};
	for (const AccumulatingMockSink::Record& record : inner_raw->records) {
		const std::string message = to_std(record.message);
		const auto match = expected.find(message);
		REQUIRE(match != expected.end());
		CAPTURE(message);
		CHECK(record.level == match->second);
		CHECK(record.code == 0u);
		CHECK(record.primary);
		CHECK(record.related_count == 0u);
		++seen[message];
	}

	REQUIRE(seen.size() == TOTAL);
	for (const auto& [message, count] : seen) {
		CAPTURE(message);
		CHECK(count == 1u);
	}

	REQUIRE(inner_raw->calls.size() == TOTAL);
	for (const std::string& call : inner_raw->calls) {
		CHECK(call == "consume");
	}
}

TEST_CASE("MutexSink wraps a sink and delegates every call under the lock", "[MutexSink]") {
	DiagnosticBag bag { nullptr };
	DiagnosticItem& item = bag.warning(nullptr).with_message("delegate message");

	auto inner = memory::make_unique<AccumulatingMockSink>();
	AccumulatingMockSink* inner_raw = inner.get();
	MutexSink<std::mutex, AccumulatingMockSink> sink { std::move(inner) };

	SECTION("The wrapped sink starts empty until a call arrives") {
		CHECK(inner_raw->records.empty());
		CHECK(inner_raw->calls.empty());
	}

	SECTION("consume delegates with the item's full snapshot") {
		sink.consume(item);

		REQUIRE(inner_raw->records.size() == 1);
		CHECK(to_std(inner_raw->records[0].message) == "delegate message");
		CHECK(inner_raw->records[0].level == DiagnosticLevel::WARN);
		CHECK(inner_raw->records[0].code == 0u);
		CHECK(inner_raw->records[0].primary);
		REQUIRE(inner_raw->calls.size() == 1);
		CHECK(inner_raw->calls[0] == "consume");
	}

	SECTION("begin consume flush and end delegate in call order") {
		sink.begin();
		sink.consume(item);
		sink.flush();
		sink.end();

		REQUIRE(inner_raw->calls.size() == 4);
		CHECK(inner_raw->calls[0] == "begin");
		CHECK(inner_raw->calls[1] == "consume");
		CHECK(inner_raw->calls[2] == "flush");
		CHECK(inner_raw->calls[3] == "end");
		REQUIRE(inner_raw->records.size() == 1);
		CHECK(to_std(inner_raw->records[0].message) == "delegate message");
	}
}

TEST_CASE("Value and pre-made-pointer construction paths build a working inner sink", "[MutexSink]") {
	DiagnosticBag bag { nullptr };
	DiagnosticItem& item = bag.error(nullptr).with_message("construction message");

	SECTION("The forwarding constructor value-constructs the inner sink and delegates") {
		CountingMockSink::last_constructed = nullptr;
		MutexSink<std::mutex, CountingMockSink> sink { size_t { 11 } };

		REQUIRE(CountingMockSink::last_constructed != nullptr);
		CHECK(CountingMockSink::last_constructed->seed == 11u);

		sink.consume(item);

		REQUIRE(CountingMockSink::last_constructed->consume_count == 1u);
		CHECK(CountingMockSink::last_constructed->last_message == "construction message");
	}

	SECTION("The factory value-constructs the inner sink and delegates") {
		CountingMockSink::last_constructed = nullptr;
		auto sink = make_mutex_sink<std::mutex, CountingMockSink>(size_t { 7 });

		REQUIRE(CountingMockSink::last_constructed != nullptr);
		CHECK(CountingMockSink::last_constructed->seed == 7u);

		sink->consume(item);

		REQUIRE(CountingMockSink::last_constructed->consume_count == 1u);
		CHECK(CountingMockSink::last_constructed->last_message == "construction message");
	}

	SECTION("The factory pointer overload wraps a pre-made sink and delegates") {
		DiagnosticItem& info_item = bag.info(nullptr).with_message("factory message");

		auto inner = memory::make_unique<AccumulatingMockSink>();
		AccumulatingMockSink* inner_raw = inner.get();

		auto sink = make_mutex_sink<std::mutex, AccumulatingMockSink>(std::move(inner));

		sink->consume(info_item);

		REQUIRE(inner_raw->records.size() == 1);
		CHECK(to_std(inner_raw->records[0].message) == "factory message");
		CHECK(inner_raw->records[0].level == DiagnosticLevel::INFO);
		CHECK(inner_raw->records[0].code == 0u);
		REQUIRE(inner_raw->calls.size() == 1);
		CHECK(inner_raw->calls[0] == "consume");
	}
}

TEST_CASE("A non-final sink type is stored through unique_base_ptr", "[MutexSink]") {
	DiagnosticBag bag { nullptr };
	DiagnosticItem& item = bag.error(nullptr).with_message("base pointer message");

	SECTION("The pointer type follows the inner sink's finality") {
		CONSTEXPR_CHECK(
			std::is_same_v<
				MutexSink<std::mutex, AccumulatingMockSink>::sink_pointer_type, memory::unique_ptr<AccumulatingMockSink>>
		);
		CONSTEXPR_CHECK(
			std::is_same_v<MutexSink<std::mutex, OpenMockSink>::sink_pointer_type, memory::unique_base_ptr<OpenMockSink>>
		);
	}

	SECTION("The forwarding constructor builds a non-final inner sink that delegates") {
		OpenMockSink::last_constructed = nullptr;
		MutexSink<std::mutex, OpenMockSink> sink {};

		REQUIRE(OpenMockSink::last_constructed != nullptr);

		sink.consume(item);

		REQUIRE(OpenMockSink::last_constructed->consume_count == 1u);
		REQUIRE(OpenMockSink::last_constructed->messages.size() == 1u);
		CHECK(OpenMockSink::last_constructed->messages[0] == "base pointer message");
	}

	SECTION("The pointer overload accepts a pre-made unique_base_ptr") {
		memory::unique_base_ptr<OpenMockSink> base = memory::make_unique<OpenMockSink>();
		OpenMockSink* base_raw = base.get();
		REQUIRE(base_raw != nullptr);

		auto sink = make_mutex_sink<std::mutex, OpenMockSink>(OV_MOV(base));

		sink->consume(item);

		REQUIRE(base_raw->consume_count == 1u);
		REQUIRE(base_raw->messages.size() == 1u);
		CHECK(base_raw->messages[0] == "base pointer message");
	}
}
