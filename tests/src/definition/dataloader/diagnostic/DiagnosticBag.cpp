#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticBag.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <spdlog/logger.h>
#include <spdlog/sinks/base_sink.h>

#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticItem.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticLevel.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_constexpr.hpp>
#include <snitch/snitch_macros_misc.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

namespace {
	class RecordingSpdlogSink final : public spdlog::sinks::base_sink<std::mutex> {
	public:
		struct Entry {
			spdlog::level::level_enum level;
			std::string text;
		};

		std::vector<Entry> entries;

	protected:
		void sink_it_(const spdlog::details::log_msg& msg) override {
			entries.push_back(
				Entry {
					.level = msg.level,
					.text = std::string { msg.payload.data(), msg.payload.size() },
				}
			);
		}

		void flush_() override {}
	};

	struct ReporterRow {
		std::string_view name;
		DiagnosticLevel level;
		DiagnosticItem& (DiagnosticBag::*reporter)(ovdl::v2script::ast::Node const*);
	};

	constexpr ReporterRow reporter_rows[] = {
		{ "fatal", DiagnosticLevel::FATAL, &DiagnosticBag::fatal },
		{ "error", DiagnosticLevel::ERROR, &DiagnosticBag::error },
		{ "warning", DiagnosticLevel::WARN, &DiagnosticBag::warning },
		{ "info", DiagnosticLevel::INFO, &DiagnosticBag::info },
		{ "hint", DiagnosticLevel::HINT, &DiagnosticBag::hint },
		{ "suggestion", DiagnosticLevel::SUGGEST, &DiagnosticBag::suggestion },
	};

	std::vector<DiagnosticLevel> level_sequence(DiagnosticBag const& bag) {
		std::vector<DiagnosticLevel> levels;
		for (DiagnosticItem const& item : bag.diagnostics()) {
			levels.push_back(item.level());
		}
		return levels;
	}

	template<typename T>
	std::vector<std::string_view> message_sequence_of(T&& items) {
		std::vector<std::string_view> messages;
		for (DiagnosticItem const& item : items) {
			messages.push_back(item.message());
		}
		return messages;
	}

	std::vector<std::string_view> message_sequence(DiagnosticBag const& bag) {
		return message_sequence_of(bag.diagnostics());
	}
}

TEST_CASE("DiagnosticLevel ordering is fixed and compact", "[DiagnosticBag]") {
	CONSTEXPR_CHECK(std::is_enum_v<DiagnosticLevel>);
	CONSTEXPR_CHECK(sizeof(DiagnosticLevel) == 1);
	CONSTEXPR_CHECK(static_cast<std::uint8_t>(DiagnosticLevel::NONE) == 0);
	CONSTEXPR_CHECK(static_cast<std::uint8_t>(DiagnosticLevel::FATAL) == 1);
	CONSTEXPR_CHECK(static_cast<std::uint8_t>(DiagnosticLevel::ERROR) == 2);
	CONSTEXPR_CHECK(static_cast<std::uint8_t>(DiagnosticLevel::WARN) == 3);
	CONSTEXPR_CHECK(static_cast<std::uint8_t>(DiagnosticLevel::INFO) == 4);
	CONSTEXPR_CHECK(static_cast<std::uint8_t>(DiagnosticLevel::HINT) == 5);
	CONSTEXPR_CHECK(static_cast<std::uint8_t>(DiagnosticLevel::SUGGEST) == 6);
}

TEST_CASE("each reporter creates a primary item with the right level through a null parser", "[DiagnosticBag]") {
	DiagnosticBag bag { nullptr };

	CHECK(bag.parser() == nullptr);
	CHECK(bag.diagnostics().empty());

	for (ReporterRow const& row : reporter_rows) {
		DiagnosticItem& item = (bag.*(row.reporter))(nullptr);
		CAPTURE(row.name);
		CHECK(item.level() == row.level);
		CHECK(item.is_primary());
		CHECK(item.filepath().empty());
		CHECK(item.location().is_empty());
	}

	std::vector<DiagnosticLevel> const levels = level_sequence(bag);
	REQUIRE(levels.size() == 6);
	for (size_t i = 0; i < levels.size(); ++i) {
		CAPTURE(i);
		CHECK(levels[i] == reporter_rows[i].level);
	}
}

TEST_CASE("filter views select items by level and code in insertion order", "[DiagnosticBag]") {
	DiagnosticBag bag { nullptr };
	bag.error(nullptr).with_message("e");
	bag.warning(nullptr).with_message("w1");
	bag.info(nullptr).with_message("i");
	bag.warning(nullptr).with_message("w2");
	bag.hint(nullptr).with_message("h");
	bag.warning(nullptr).with_message("w3");

	std::vector<std::string_view> const warning_messages = message_sequence_of(bag.warnings());
	CHECK(warning_messages == std::vector<std::string_view> { "w1", "w2", "w3" });

	struct FilterRow {
		DiagnosticLevel level;
		std::vector<std::string_view> messages;
	};

	for (FilterRow const& row : std::vector<FilterRow> {
			 { DiagnosticLevel::ERROR, { "e" } },
			 { DiagnosticLevel::INFO, { "i" } },
			 { DiagnosticLevel::HINT, { "h" } },
			 { DiagnosticLevel::NONE, {} },
		 }) {
		std::vector<std::string_view> const selected = message_sequence_of(bag.of_level(row.level));
		CAPTURE(static_cast<int>(row.level));
		CHECK(selected == row.messages);
	}

	bag.error(nullptr).with_code(diagnostic_code_t { 0xC0DE0u }).with_message("c1");
	bag.info(nullptr).with_code(diagnostic_code_t { 0xC0DE0u }).with_message("c2");
	bag.hint(nullptr).with_message("no code");

	CHECK(message_sequence_of(bag.of_code(diagnostic_code_t { 0xC0DE0u })) == std::vector<std::string_view> { "c1", "c2" });
	CHECK(message_sequence_of(bag.of_code(diagnostic_code_t { 0xBEEFu })).empty());
	CHECK(
		message_sequence_of(bag.of_code(diagnostic_code_t { 0u })) ==
		std::vector<std::string_view> { "e", "w1", "i", "w2", "h", "w3", "no code" }
	);
}

TEST_CASE("counters derive from finalised levels and clear() resets the colony", "[DiagnosticBag]") {
	DiagnosticBag bag { nullptr };

	DiagnosticItem& deferred = bag.report(DiagnosticLevel::NONE, nullptr).with_message("deferred");
	CHECK(deferred.level() == DiagnosticLevel::NONE);
	CHECK(bag.error_count() == 0);
	CHECK(bag.warning_count() == 0);
	CHECK_FALSE(bag.has_fatal_error());

	DiagnosticItem& fatal_item = bag.fatal(nullptr).with_message("fatal one");
	bag.error(nullptr).with_message("error one");
	bag.warning(nullptr).with_message("warn one");
	bag.warning(nullptr).with_message("warn two");
	bag.info(nullptr).with_message("info one");

	CHECK(bag.error_count() == 2);
	CHECK(bag.warning_count() == 2);
	CHECK(bag.has_fatal_error());

	deferred.with_level(DiagnosticLevel::ERROR);
	CHECK(bag.error_count() == 3);
	CHECK(bag.warning_count() == 2);

	DiagnosticItem& error_two = bag.error(nullptr).with_message("error two");
	CHECK(bag.error_count() == 4);
	error_two.hint(nullptr).with_message("info hint");
	CHECK(bag.error_count() == 4);
	error_two.item(DiagnosticLevel::ERROR, nullptr).with_message("error-level secondary");
	CHECK(bag.error_count() == 5);

	fatal_item.with_level(DiagnosticLevel::WARN);
	CHECK_FALSE(bag.has_fatal_error());
	CHECK(bag.error_count() == 4);
	CHECK(bag.warning_count() == 3);

	bag.clear();
	CHECK(bag.diagnostics().empty());
	CHECK(bag.error_count() == 0);
	CHECK(bag.warning_count() == 0);
	CHECK_FALSE(bag.has_fatal_error());

	bag.warning(nullptr).with_message("after clear");
	CHECK(bag.diagnostics().size() == 1);
}

TEST_CASE("sort() imposes one deterministic total order", "[DiagnosticBag]") {
	SECTION("sorted order is independent of insertion order") {
		auto sorted_levels = [](bool error_inserted_first) {
			DiagnosticBag bag { nullptr };
			DiagnosticItem& error = bag.error(nullptr).with_message("error");
			if (error_inserted_first) {
				bag.info(nullptr).with_message("info");
				bag.suggestion(nullptr).with_message("suggest");
			} else {
				bag.suggestion(nullptr).with_message("suggest");
				bag.info(nullptr).with_message("info");
			}
			error.suggestion(nullptr).with_message("suggest secondary");
			bag.sort();
			return level_sequence(bag);
		};

		std::vector<DiagnosticLevel> const order_a = sorted_levels(true);
		std::vector<DiagnosticLevel> const order_b = sorted_levels(false);

		CHECK(order_a == order_b);
		REQUIRE(order_a.size() == 4);
		CHECK(order_a[0] == DiagnosticLevel::SUGGEST);
		CHECK(order_a[1] == DiagnosticLevel::INFO);
		CHECK(order_a[2] == DiagnosticLevel::ERROR);
		CHECK(order_a[3] == DiagnosticLevel::SUGGEST);
	}

	SECTION("sort() is idempotent") {
		DiagnosticBag bag { nullptr };
		bag.info(nullptr).with_message("info");
		bag.fatal(nullptr).with_message("fatal");
		bag.error(nullptr).with_message("error");
		bag.report(DiagnosticLevel::NONE, nullptr).with_message("none");
		bag.sort();
		std::vector<DiagnosticLevel> const first_pass = level_sequence(bag);
		bag.sort();
		std::vector<DiagnosticLevel> const second_pass = level_sequence(bag);

		CHECK(first_pass == second_pass);
		REQUIRE(first_pass.size() == 4);
		CHECK(first_pass[0] == DiagnosticLevel::INFO);
		CHECK(first_pass[1] == DiagnosticLevel::ERROR);
		CHECK(first_pass[2] == DiagnosticLevel::FATAL);
		CHECK(first_pass[3] == DiagnosticLevel::NONE);
	}

	SECTION("as_sorted() returns a sorted copy and leaves the original in insertion order") {
		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_message("error");
		bag.info(nullptr).with_message("info");
		DiagnosticBag sorted = bag.as_sorted();

		std::vector<DiagnosticLevel> const original = level_sequence(bag);
		REQUIRE(original.size() == 2);
		CHECK(original[0] == DiagnosticLevel::ERROR);
		CHECK(original[1] == DiagnosticLevel::INFO);

		std::vector<DiagnosticLevel> const copy_order = level_sequence(sorted);
		REQUIRE(copy_order.size() == 2);
		CHECK(copy_order[0] == DiagnosticLevel::INFO);
		CHECK(copy_order[1] == DiagnosticLevel::ERROR);
	}

	SECTION("positioned items sort by file position, not insertion order") {
		TestParser parser { "first = 1\nsecond = 2\n" };
		REQUIRE(parser.parsed());

		ovdl::v2script::ast::Statement const* first_stmt = statement_at(parser.root(), 0);
		ovdl::v2script::ast::Statement const* second_stmt = statement_at(parser.root(), 1);
		REQUIRE(first_stmt != nullptr);
		REQUIRE(second_stmt != nullptr);

		CHECK(parser.parser()->get_position(first_stmt).start_line == 1);
		CHECK(parser.parser()->get_position(first_stmt).start_column == 1);
		CHECK(parser.parser()->get_position(second_stmt).start_line == 2);
		CHECK(parser.parser()->get_position(second_stmt).start_column == 1);

		DiagnosticBag& bag = parser.bag();
		bag.warning(second_stmt).with_message("line 2");
		bag.error(first_stmt).with_message("line 1");
		bag.sort();

		CHECK(message_sequence(bag) == std::vector<std::string_view> { "line 1", "line 2" });
	}
}

TEST_CASE("bag copy and move are self-contained", "[DiagnosticBag]") {
	SECTION("copy re-adopts the colony and remaps related-item links") {
		DiagnosticBag copy { nullptr };
		{
			DiagnosticBag source { nullptr };
			DiagnosticItem& primary = source.error(nullptr).with_message("primary");
			DiagnosticItem& hint = primary.hint(nullptr).with_message("hint");
			source.warning(nullptr).with_message("warn");

			copy = DiagnosticBag { source };
			CHECK(copy.diagnostics().size() == 3);

			primary.with_message("primary MUTATED");
			hint.with_message("hint MUTATED");
			source.info(nullptr).with_message("added later");
			CHECK(copy.diagnostics().size() == 3);
		}

		std::vector<std::string_view> const messages = message_sequence(copy);
		REQUIRE(messages.size() == 3);
		CHECK(messages[0] == "primary");
		CHECK(messages[1] == "hint");
		CHECK(messages[2] == "warn");

		DiagnosticItem const* copied_primary = nullptr;
		DiagnosticItem const* copied_hint = nullptr;
		for (DiagnosticItem const* item : collect(copy)) {
			if (item->message() == "primary") {
				copied_primary = item;
			}
			if (item->message() == "hint") {
				copied_hint = item;
			}
		}
		REQUIRE(copied_primary != nullptr);
		REQUIRE(copied_hint != nullptr);
		REQUIRE(copied_primary->related_items().size() == 1);
		CHECK(copied_primary->related_items()[0] == copied_hint);
		CHECK(&copied_primary->diagnostic() == &copy);
	}

	SECTION("move empties the source and rebinds items to the destination") {
		DiagnosticBag moved { nullptr };
		{
			DiagnosticBag source { nullptr };
			source.error(nullptr).with_message("move me");
			moved = std::move(source);
			CHECK(source.diagnostics().empty());
		}
		CHECK(moved.diagnostics().size() == 1);
		std::vector<DiagnosticItem const*> const items = collect(moved);
		REQUIRE(items.size() == 1);
		CHECK(items[0]->message() == "move me");
		CHECK(&items[0]->diagnostic() == &moved);
	}

	SECTION("self-assignment is a safe no-op") {
		DiagnosticBag bag { nullptr };
		DiagnosticItem& primary = bag.error(nullptr).with_message("self");
		DiagnosticItem& hint = primary.hint(nullptr).with_message("linked");

		DiagnosticBag& alias = bag;
		bag = alias;
		CHECK(message_sequence(bag) == std::vector<std::string_view> { "self", "linked" });

		bag = std::move(alias);
		CHECK(message_sequence(bag) == std::vector<std::string_view> { "self", "linked" });

		std::vector<DiagnosticItem const*> const intact = collect(bag);
		REQUIRE(intact.size() == 2);
		CHECK(intact[0] == &primary);
		CHECK(intact[1] == &hint);
		CHECK(&intact[0]->diagnostic() == &bag);
		REQUIRE(intact[0]->related_items().size() == 1);
		CHECK(intact[0]->related_items()[0] == &hint);
	}
}

TEST_CASE("repeated identical reports append without deduplication", "[DiagnosticBag]") {
	DiagnosticBag bag { nullptr };
	bag.error(nullptr).with_message("duplicate");
	bag.error(nullptr).with_message("duplicate");

	std::vector<DiagnosticItem const*> const items = collect(bag);
	REQUIRE(items.size() == 2);
	CHECK(items[0] != items[1]);
	CHECK(items[0]->message() == "duplicate");
	CHECK(items[1]->message() == "duplicate");
}

TEST_CASE("log_to maps levels and skips secondaries and NONE items", "[DiagnosticBag]") {
	DiagnosticBag bag { nullptr };

	DiagnosticItem& error_primary = bag.error(nullptr).with_message("error primary");
	error_primary.hint(nullptr).with_message("related hint");

	bag.warning(nullptr).with_message("warn primary");
	bag.info(nullptr).with_message("info primary");
	bag.hint(nullptr).with_message("hint primary");
	bag.suggestion(nullptr).with_message("suggest primary");
	bag.fatal(nullptr).with_message("fatal primary");
	bag.report(DiagnosticLevel::NONE, nullptr).with_message("none primary");

	auto sink = std::make_shared<RecordingSpdlogSink>();
	spdlog::logger logger { "bag-log-to-test", sink };
	logger.set_level(spdlog::level::trace);
	logger.set_pattern("%v\n");

	bag.log_to(&logger);

	REQUIRE(sink->entries.size() == 6);

	struct LogRow {
		std::string_view message;
		spdlog::level::level_enum spdlog_level;
	};

	for (LogRow const& row : std::vector<LogRow> {
			 { "error primary", spdlog::level::err },
			 { "warn primary", spdlog::level::warn },
			 { "info primary", spdlog::level::info },
			 { "hint primary", spdlog::level::info },
			 { "suggest primary", spdlog::level::info },
			 { "fatal primary", spdlog::level::err },
		 }) {
		bool found = false;
		for (RecordingSpdlogSink::Entry const& entry : sink->entries) {
			if (text_contains(entry.text, row.message)) {
				CAPTURE(row.message);
				CHECK(entry.level == row.spdlog_level);
				found = true;
			}
		}
		CAPTURE(row.message);
		CHECK(found);
	}

	bool error_entry_found = false;
	for (RecordingSpdlogSink::Entry const& entry : sink->entries) {
		CAPTURE(entry.text);
		CHECK_FALSE(text_contains(entry.text, "none primary"));
		if (text_contains(entry.text, "error primary")) {
			CHECK(text_contains(entry.text, "error primary\n\thint: related hint"));
			error_entry_found = true;
		} else {
			CHECK_FALSE(text_contains(entry.text, "related hint"));
		}
	}
	CHECK(error_entry_found);
}

TEST_CASE("log_to prefixes positioned entries with file position", "[DiagnosticBag]") {
	TestParser parser { "first = 1\nsecond = 2\n" };
	REQUIRE(parser.parsed());

	ovdl::v2script::ast::Statement const* first_stmt = statement_at(parser.root(), 0);
	ovdl::v2script::ast::Statement const* second_stmt = statement_at(parser.root(), 1);
	REQUIRE(first_stmt != nullptr);
	REQUIRE(second_stmt != nullptr);

	DiagnosticBag& bag = parser.bag();
	bag.error(first_stmt).with_message("positioned error");
	bag.warning(second_stmt).with_message("positioned warn");

	auto sink = std::make_shared<RecordingSpdlogSink>();
	spdlog::logger logger { "bag-log-to-position-test", sink };
	logger.set_level(spdlog::level::trace);
	logger.set_pattern("%v\n");

	bag.log_to(&logger);

	REQUIRE(sink->entries.size() == 2);
	bool saw_error = false;
	bool saw_warn = false;
	for (RecordingSpdlogSink::Entry const& entry : sink->entries) {
		CAPTURE(entry.text);
		if (text_contains(entry.text, "positioned error")) {
			CHECK(text_contains(entry.text, ":1:1: positioned error"));
			saw_error = true;
		} else if (text_contains(entry.text, "positioned warn")) {
			CHECK(text_contains(entry.text, ":2:1: positioned warn"));
			saw_warn = true;
		}
	}
	CHECK(saw_error);
	CHECK(saw_warn);
}
