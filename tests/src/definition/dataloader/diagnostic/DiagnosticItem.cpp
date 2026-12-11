#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticItem.hpp"

#include <string_view>
#include <type_traits>

#include <type_safe/strong_typedef.hpp>

#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticBag.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticCode.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticLevel.hpp"

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_constexpr.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic::dataloader;

TEST_CASE("with_message formats via fmt and replaces the previous message", "[DiagnosticItem]") {
	DiagnosticBag bag { nullptr };

	DiagnosticItem& item = bag.error(nullptr);
	CHECK(item.message().empty());

	item.with_message("one");
	CHECK(item.message() == "one");

	item.with_message("two {} {}", 40, 'F');
	CHECK(item.message() == "two 40 F");

	item.with_message("three");
	CHECK(item.message() == "three");

	item.with_message("fmt {}-{}", "a", 2);
	CHECK(item.message() == "fmt a-2");
}

TEST_CASE("with_code round-trips through the strong typedef with mixed equality", "[DiagnosticItem]") {
	CONSTEXPR_CHECK(std::equality_comparable<diagnostic_code_t>);
	constexpr diagnostic_code_t code { 0xC0DE0u };
	CONSTEXPR_CHECK(code == 0xC0DE0u);
	CONSTEXPR_CHECK(0xC0DE0u == code);

	DiagnosticBag bag { nullptr };

	DiagnosticItem& item = bag.warning(nullptr);

	CHECK(item.diagnostic_code() == 0u);
	CHECK(0u == item.diagnostic_code());
	CHECK(item.diagnostic_code() != 0xC0DE0u);

	item.with_code(diagnostic_code_t { 0xC0DE0u });
	CHECK(item.diagnostic_code() == 0xC0DE0u);
	CHECK(0xC0DE0u == item.diagnostic_code());

	DiagnosticItem& item2 = bag.error(nullptr).with_code(type_safe::underlying_type<diagnostic_code_t> { 0xBEEFu });
	CHECK(item2.diagnostic_code() == 0xBEEFu);
	CHECK(item.diagnostic_code() != item2.diagnostic_code());
}

TEST_CASE("info/hint/suggestion create bidirectionally-linked secondaries in the same bag", "[DiagnosticItem]") {
	DiagnosticBag bag { nullptr };
	DiagnosticItem& primary = bag.error(nullptr).with_message("primary");

	DiagnosticItem& hint = primary.hint();

	CHECK(hint.is_secondary());
	CHECK_FALSE(hint.is_primary());
	CHECK(hint.level() == DiagnosticLevel::HINT);
	CHECK(&hint.diagnostic() == &bag);
	CHECK(hint.location().is_empty());

	REQUIRE(primary.related_items().size() == 1);
	CHECK(primary.related_items()[0] == &hint);
	REQUIRE(hint.related_items().size() == 1);
	CHECK(hint.related_items()[0] == &primary);

	hint.with_message("relabeled hint");
	bool found_in_colony = false;
	for (DiagnosticItem const& item : bag.diagnostics()) {
		if (&item == &hint) {
			CHECK(item.message() == "relabeled hint");
			found_in_colony = true;
		}
	}
	CHECK(found_in_colony);

	CHECK(bag.diagnostics().size() == 2);

	DiagnosticItem& info = primary.info();
	DiagnosticItem& suggestion = primary.suggestion();
	CHECK(info.is_secondary());
	CHECK(info.level() == DiagnosticLevel::INFO);
	CHECK(suggestion.is_secondary());
	CHECK(suggestion.level() == DiagnosticLevel::SUGGEST);

	REQUIRE(primary.related_items().size() == 3);
	CHECK(primary.related_items()[0] == &hint);
	CHECK(primary.related_items()[1] == &info);
	CHECK(primary.related_items()[2] == &suggestion);

	CHECK(bag.diagnostics().size() == 4);
}

TEST_CASE("item value-copies are detached value snapshots", "[DiagnosticItem]") {
	DiagnosticBag bag { nullptr };
	DiagnosticItem& primary = bag.error(nullptr).with_code(0xC0DE0u).with_message("original");
	DiagnosticItem& hint = primary.hint(nullptr).with_message("hint");

	DiagnosticItem item_copy { primary };
	item_copy.with_message("mutated copy");
	item_copy.with_level(DiagnosticLevel::WARN);
	item_copy.with_code(type_safe::underlying_type<diagnostic_code_t> { 0xBEEFu });

	CHECK(primary.message() == "original");
	CHECK(primary.level() == DiagnosticLevel::ERROR);
	CHECK(primary.diagnostic_code() == 0xC0DE0u);

	CHECK(item_copy.message() == "mutated copy");
	CHECK(item_copy.level() == DiagnosticLevel::WARN);
	CHECK(item_copy.diagnostic_code() == 0xBEEFu);
	CHECK(item_copy.is_primary());

	CHECK(&item_copy.diagnostic() == &bag);
	REQUIRE(item_copy.related_items().size() == 1);
	CHECK(item_copy.related_items()[0] == &hint);
}

TEST_CASE("FilePosition construction records the exact source position", "[DiagnosticItem]") {
	DiagnosticBag bag { nullptr };
	DiagnosticItem item { bag, ovdl::FilePosition { 3, 4, 5, 6 } };

	CHECK(item.location().start_line == 3);
	CHECK(item.location().end_line == 4);
	CHECK(item.location().start_column == 5);
	CHECK(item.location().end_column == 6);
	CHECK_FALSE(item.location().is_empty());

	CHECK(item.message().empty());
	CHECK(item.is_primary());
	CHECK_FALSE(item.is_secondary());
	CHECK(item.level() == DiagnosticLevel::NONE);
	CHECK(item.diagnostic_code() == 0u);
	CHECK(item.filepath().empty());
	CHECK(bag.diagnostics().empty());
}

TEST_CASE("secondary factories accept explicit FilePositions with primary fallback", "[DiagnosticItem]") {
	DiagnosticBag bag { nullptr };
	DiagnosticItem& primary = bag.error(nullptr).with_message("primary");

	DiagnosticItem& hint = primary.hint(ovdl::FilePosition { 7, 7, 2, 3 });
	CHECK(hint.is_secondary());
	CHECK(hint.location().start_line == 7);
	CHECK(hint.location().start_column == 2);

	DiagnosticItem& info = primary.info(ovdl::FilePosition {});
	CHECK(info.is_secondary());
	CHECK(info.location().is_empty());

	CHECK(bag.diagnostics().size() == 3);
	REQUIRE(primary.related_items().size() == 2);
	CHECK(primary.related_items()[0] == &hint);
	CHECK(primary.related_items()[1] == &info);
	REQUIRE(hint.related_items().size() == 1);
	CHECK(hint.related_items()[0] == &primary);

	DiagnosticItem& suggestion = primary.suggestion(ovdl::FilePosition { 9, 9, 1, 2 });
	CHECK(suggestion.level() == DiagnosticLevel::SUGGEST);
	CHECK(suggestion.location().start_line == 9);
	CHECK(bag.diagnostics().size() == 4);
}

TEST_CASE("message() on an rvalue item moves the message out", "[DiagnosticItem]") {
	DiagnosticBag bag { nullptr };
	DiagnosticItem& item = bag.error(nullptr).with_message("movable message");

	CHECK(item.message() == "movable message");

	OpenVic::memory::string moved = OV_MOV(item).message();
	CHECK(std::string_view { moved.data(), moved.size() } == "movable message");

	CHECK(item.level() == DiagnosticLevel::ERROR);
	CHECK(bag.diagnostics().size() == 1);
	item.with_message("replaced after move");
	CHECK(item.message() == "replaced after move");
}
