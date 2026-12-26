#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"

#include <array>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

#include <type_safe/deferred_construction.hpp>
#include <type_safe/optional_ref.hpp>
#include <type_safe/output_parameter.hpp>

#include "openvic-simulation/definition/dataloader/dsl/List.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ListSink.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ValueParser.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

namespace ast = ovdl::v2script::ast;

namespace {
	struct Fixture {
		dsl::TraverseContext ctx { nullptr };
		TestAst ast;
	};

	struct FakeData {
		template<typename T>
		struct FakeParser {
			template<typename TraverseData, typename Node>
			static auto parse(dsl::TraverseContext&, TraverseData&, Node const*, auto) {
				return std::true_type {};
			}
		};

		template<typename T>
		static constexpr FakeParser<T> parser_for() {
			return {};
		}
	};
}

namespace OpenVic::dataloader::dsl {
	namespace {
		struct RequiredProbe {
			bool* event_sink_called = nullptr;

			template<typename TraverseData, typename Node, typename Sink>
			auto event_sink(TraverseContext& ctx, TraverseData& data, Node const* node, Sink&& sink) {
				*event_sink_called = true;
				return sink(ctx, data, node);
			}
		};
	}

	template<>
	struct rule_is_required<RequiredProbe> : std::true_type {};
}

namespace OpenVic::dataloader {
	namespace {
		struct WrapProbe {
			std::string text;
		};
	}

	template<>
	struct ValueParser<WrapProbe> {
		template<typename TraverseData, typename Node>
		static bool
		parse(dsl::TraverseContext& ctx, TraverseData& data, Node const* value, type_safe::optional_ref<WrapProbe> in_out) {
			std::string_view sv;
			if (!ValueParser<std::string_view> {}.parse(ctx, data, value, type_safe::opt_ref(sv))) {
				return false;
			}
			if (in_out.has_value()) {
				in_out.value() = WrapProbe { std::string { sv } };
			}
			return true;
		}
	};
}

TEST_CASE("node-expectation helpers report ERROR with the found kind name") {
	Fixture f;

	diagnostic::expected_file_tree_or_list_value(f.ctx, f.ast.create_value_statement("bare"));
	diagnostic::expected_flat_value(f.ctx, f.ast.create_list({}));
	diagnostic::expected_assign_statement(f.ctx, f.ast.create_identifier("x"));

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 3);

	auto const* tree_item = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FILE_TREE_OR_LIST_VALUE);
	REQUIRE(tree_item != nullptr);
	CHECK(tree_item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*tree_item, "Expected a file tree or list value, found value statement"));

	auto const* flat_item = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FLAT_VALUE);
	REQUIRE(flat_item != nullptr);
	CHECK(flat_item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*flat_item, "Expected a flat value, found list value"));

	auto const* assign_item = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_ASSIGN_STATEMENT);
	REQUIRE(assign_item != nullptr);
	CHECK(assign_item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*assign_item, "Expected an assign statement, found identifier value"));
	CHECK_FALSE(msg_has(*assign_item, "a assign statement"));
}

TEST_CASE("type_conversion_failed reports ERROR C0200 with the target type name") {
	Fixture f;
	diagnostic::type_conversion_failed(f.ctx, f.ast.create_string("42"), "fixed_point");

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 1);
	CHECK(items[0]->is_primary());
	CHECK(items[0]->level() == DiagnosticLevel::ERROR);
	CHECK(code_is(*items[0], diagnostic::code_type::TYPE_CONVERSION_FAIL));
	CHECK(msg_is(*items[0], "Could not convert to type fixed_point"));
}

TEST_CASE("expected_keys and expected_values have singular and plural forms") {
	Fixture f;
	auto* node = f.ast.create_root();

	std::array<std::string_view, 1> one_key { "name" };
	std::array<std::string_view, 2> two_keys { "alpha", "beta" };
	std::array<std::string_view, 1> one_value { "42" };
	std::array<std::string_view, 3> three_values { "42", "abc", "true" };

	diagnostic::expected_keys(f.ctx, node, one_key);
	diagnostic::expected_keys(f.ctx, node, two_keys);
	diagnostic::expected_values(f.ctx, node, one_value);
	diagnostic::expected_values(f.ctx, node, three_values);

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 4);

	std::vector<DiagnosticItem const*> key_items;
	std::vector<DiagnosticItem const*> value_items;
	for (DiagnosticItem const* item : items) {
		if (!item->is_primary()) {
			continue;
		}
		if (code_is(*item, diagnostic::code_type::EXPECT_KEY)) {
			key_items.push_back(item);
		} else {
			CHECK(code_is(*item, diagnostic::code_type::EXPECT_VALUE));
			value_items.push_back(item);
		}
	}

	REQUIRE(key_items.size() == 2);
	REQUIRE(value_items.size() == 2);
	CHECK(msg_is(*key_items[0], "Expected key: name"));
	CHECK(msg_is(*key_items[1], "Expected keys: [alpha, beta]"));
	CHECK(msg_is(*value_items[0], "Expected value: 42"));
	CHECK(msg_is(*value_items[1], "Expected values: [42, abc, true]"));
	for (DiagnosticItem const* item : key_items) {
		CHECK(item->level() == DiagnosticLevel::ERROR);
	}
	for (DiagnosticItem const* item : value_items) {
		CHECK(item->level() == DiagnosticLevel::ERROR);
	}
}

TEST_CASE("found_duplicate_key links a previous-key hint for flat/flat assigns at ERROR") {
	Fixture f;
	auto* current = f.ast.create_assign("country", "france");
	auto* prev = f.ast.create_assign("country", "spain");
	diagnostic::found_duplicate_key(f.ctx, current, prev, DiagnosticLevel::ERROR);

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 2);

	DiagnosticItem const* primary = nullptr;
	DiagnosticItem const* hint = nullptr;
	for (DiagnosticItem const* item : items) {
		if (item->is_primary()) {
			primary = item;
		} else {
			hint = item;
		}
	}
	REQUIRE(primary != nullptr);
	REQUIRE(hint != nullptr);

	CHECK(primary->level() == DiagnosticLevel::ERROR);
	CHECK(code_is(*primary, diagnostic::code_type::FOUND_DUPLICATE_KEY));
	CHECK(msg_is(*primary, "Duplicate key with value: [country, france]"));

	CHECK(hint->is_secondary());
	CHECK(hint->level() == DiagnosticLevel::ERROR);
	CHECK(code_is(*hint, diagnostic::code_type::FOUND_DUPLICATE_KEY));
	CHECK(msg_is(*hint, "previous key"));

	REQUIRE(primary->related_items().size() == 1);
	CHECK(primary->related_items()[0] == hint);
	REQUIRE(hint->related_items().size() == 1);
	CHECK(hint->related_items()[0] == primary);
}

TEST_CASE("found_duplicate_key honours the requested level (WARN)") {
	Fixture f;
	auto* current = f.ast.create_assign("k", "v");
	auto* prev = f.ast.create_assign("k", "w");
	diagnostic::found_duplicate_key(f.ctx, current, prev, DiagnosticLevel::WARN);

	auto const* primary = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY);
	REQUIRE(primary != nullptr);
	CHECK(primary->level() == DiagnosticLevel::WARN);
	CHECK(msg_is(*primary, "Duplicate key with value: [k, v]"));
}

TEST_CASE("found_duplicate_key reports the bare key when the RHS is not flat") {
	Fixture f;
	auto* current = f.ast.create<ast::AssignStatement>(f.ast.create_identifier("country"), f.ast.create_list({}));
	auto* prev = f.ast.create_assign("country", "old");
	diagnostic::found_duplicate_key(f.ctx, current, prev, DiagnosticLevel::ERROR);

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 2);

	DiagnosticItem const* primary = nullptr;
	DiagnosticItem const* hint = nullptr;
	for (DiagnosticItem const* item : items) {
		if (item->is_primary()) {
			primary = item;
		} else {
			hint = item;
		}
	}
	REQUIRE(primary != nullptr);
	REQUIRE(hint != nullptr);

	CHECK(primary->level() == DiagnosticLevel::ERROR);
	CHECK(code_is(*primary, diagnostic::code_type::FOUND_DUPLICATE_KEY));
	CHECK(msg_is(*primary, "Duplicate key: country"));
	CHECK(hint->is_secondary());
	CHECK(hint->level() == DiagnosticLevel::ERROR);
	CHECK(code_is(*hint, diagnostic::code_type::FOUND_DUPLICATE_KEY));
	CHECK(msg_is(*hint, "previous key"));
}

TEST_CASE("found_duplicate_key reports the node kind for non-assign duplicates") {
	Fixture f;
	auto* current = f.ast.create_identifier("x");
	auto* prev = f.ast.create_assign("k", "v");
	diagnostic::found_duplicate_key(f.ctx, current, prev, DiagnosticLevel::ERROR);

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 2);

	DiagnosticItem const* primary = nullptr;
	DiagnosticItem const* hint = nullptr;
	for (DiagnosticItem const* item : items) {
		if (item->is_primary()) {
			primary = item;
		} else {
			hint = item;
		}
	}
	REQUIRE(primary != nullptr);
	REQUIRE(hint != nullptr);

	CHECK(primary->level() == DiagnosticLevel::ERROR);
	CHECK(code_is(*primary, diagnostic::code_type::FOUND_DUPLICATE_NODE));
	CHECK(msg_is(*primary, "Duplicate node: identifier value"));
	CHECK(hint->is_secondary());
	CHECK(hint->level() == DiagnosticLevel::ERROR);
	CHECK(code_is(*hint, diagnostic::code_type::FOUND_DUPLICATE_NODE));
	CHECK(msg_is(*hint, "previous node"));
}

TEST_CASE("found_duplicate_key and found_unknown_key are no-ops for non-flat LHS") {
	Fixture f;
	auto* current = f.ast.create<ast::AssignStatement>(f.ast.create_list({}), f.ast.create_list({}));
	auto* prev = f.ast.create_assign("k", "v");

	diagnostic::found_duplicate_key(f.ctx, current, prev, DiagnosticLevel::ERROR);
	diagnostic::found_unknown_key(f.ctx, current, DiagnosticLevel::ERROR);

	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("found_duplicate_map_key always warns regardless of node shape") {
	Fixture f;
	diagnostic::found_duplicate_map_key(f.ctx, f.ast.create_assign("mykey", "myvalue"), "mykey");
	diagnostic::found_duplicate_map_key(f.ctx, f.ast.create_identifier("other"), "other");

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 2);
	for (DiagnosticItem const* item : items) {
		CHECK(item->is_primary());
		CHECK(item->level() == DiagnosticLevel::WARN);
		CHECK(code_is(*item, diagnostic::code_type::FOUND_DUPLICATE_MAP_KEY));
		CHECK(item->related_items().empty());
	}
	CHECK(msg_has(*items[0], "Duplicate map key"));
	CHECK(msg_has(*items[0], "mykey"));
	CHECK(msg_has(*items[1], "Duplicate map key"));
	CHECK(msg_has(*items[1], "other"));
}

TEST_CASE("found_unknown_key reports the value pair at the requested level") {
	Fixture f;
	diagnostic::found_unknown_key(f.ctx, f.ast.create_assign("key", "value"), DiagnosticLevel::ERROR);

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 1);
	CHECK(items[0]->is_primary());
	CHECK(items[0]->level() == DiagnosticLevel::ERROR);
	CHECK(code_is(*items[0], diagnostic::code_type::FOUND_UNKNOWN_KEY));
	CHECK(msg_is(*items[0], "Unknown key with value: [key, value]"));
	CHECK(items[0]->related_items().empty());
}

TEST_CASE("found_unknown_key reports the bare key at WARN and the node kind for non-assigns") {
	Fixture f;
	auto* flat_nonflat = f.ast.create<ast::AssignStatement>(f.ast.create_identifier("country"), f.ast.create_list({}));
	diagnostic::found_unknown_key(f.ctx, flat_nonflat, DiagnosticLevel::WARN);
	diagnostic::found_unknown_key(f.ctx, f.ast.create_identifier("x"), DiagnosticLevel::ERROR);

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 2);

	CHECK(items[0]->is_primary());
	CHECK(items[0]->level() == DiagnosticLevel::WARN);
	CHECK(code_is(*items[0], diagnostic::code_type::FOUND_UNKNOWN_KEY));
	CHECK(msg_is(*items[0], "Unknown key: country"));

	CHECK(items[1]->is_primary());
	CHECK(items[1]->level() == DiagnosticLevel::ERROR);
	CHECK(code_is(*items[1], diagnostic::code_type::FOUND_UNKNOWN_NODE));
	CHECK(msg_is(*items[1], "Unknown node: identifier value"));
}

TEST_CASE("duplicate reported twice lands in colony twice") {
	Fixture f;
	auto* current = f.ast.create_assign("country", "france");
	auto* prev = f.ast.create_assign("country", "spain");

	diagnostic::found_duplicate_key(f.ctx, current, prev, DiagnosticLevel::ERROR);
	diagnostic::found_duplicate_key(f.ctx, current, prev, DiagnosticLevel::ERROR);

	auto const items = collect(f.ctx.diagnostic);
	REQUIRE(items.size() == 4);
	CHECK(count_primaries(f.ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY) == 2);

	std::size_t primaries = 0;
	std::size_t hints = 0;
	for (DiagnosticItem const* item : items) {
		if (item->is_primary()) {
			++primaries;
			CHECK(code_is(*item, diagnostic::code_type::FOUND_DUPLICATE_KEY));
			REQUIRE(item->related_items().size() == 1);
		} else {
			++hints;
			CHECK(item->level() == DiagnosticLevel::ERROR);
			CHECK(code_is(*item, diagnostic::code_type::FOUND_DUPLICATE_KEY));
			REQUIRE(item->related_items().size() == 1);
		}
	}
	CHECK(primaries == 2);
	CHECK(hints == 2);
}

TEST_CASE("required rule on a null node returns false without calling the sink") {
	TestAst ast;
	dsl::TraverseContext ctx { nullptr };

	bool sink_called = false;
	bool func_called = false;
	auto func = [&func_called](auto&, auto&, auto const*, auto...) {
		func_called = true;
		return true;
	};

	auto list_rule = dsl::list(dsl::RequiredProbe { &sink_called }).sink(func);

	int unused_data {};

	ast::FileTree* node = ast.create_root();

	constexpr std::array<ast::Node const*, 1> null_nodes { nullptr };
	CHECK_FALSE(list_rule.call_func(ctx, unused_data, node, null_nodes, std::tuple {}));
	CHECK_FALSE(sink_called);
	CHECK_FALSE(func_called);

	std::array<ast::Node const*, 1> const real_nodes { node };
	CHECK(list_rule.call_func(ctx, unused_data, node, real_nodes, std::tuple {}));
	CHECK(sink_called);
	CHECK(func_called);
}

TEST_CASE("output_parameter placement-new branch writes through after dead-check removal") {
	TestAst ast;
	dsl::TraverseContext ctx { nullptr };
	int unused_data {};

	ValueParser<type_safe::output_parameter<WrapProbe>> parser {};

	auto* ident = ast.create_identifier("test");
	type_safe::deferred_construction<WrapProbe> value;
	CHECK(parser.parse(ctx, unused_data, ident, type_safe::out(value)));
	CHECK(value.has_value());
	CHECK(value.value().text == "test");
	CHECK(collect(ctx.diagnostic).empty());

	auto* list_node = ast.create_list({});
	type_safe::deferred_construction<WrapProbe> value2;
	CHECK_FALSE(parser.parse(ctx, unused_data, list_node, type_safe::out(value2)));
	CHECK_FALSE(value2.has_value());
	CHECK(primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FLAT_VALUE) != nullptr);
}

TEST_CASE("every ValueParser::parse is a non-static const member") {
	static_assert(std::is_member_function_pointer_v<decltype(&ValueParser<fixed_point_t>::parse<FakeData, ast::Node>)>);
	static_assert(std::is_member_function_pointer_v<decltype(&ValueParser<std::string_view>::parse<FakeData, ast::Node>)>);
	static_assert(std::is_member_function_pointer_v<decltype(&ValueParser<ovdl::symbol<>>::parse<FakeData, ast::Node>)>);
	static_assert(std::is_member_function_pointer_v<decltype(&ValueParser<bool>::parse<FakeData, ast::Node>)>);
	static_assert(std::is_member_function_pointer_v<
				  decltype(&ValueParser<type_safe::output_parameter<fixed_point_t>>::parse<FakeData, ast::Node>)>);

	TestAst ast;
	dsl::TraverseContext ctx { nullptr };
	int unused_data {};
	ValueParser<std::string_view> parser;
	auto* ident = ast.create_identifier("member message");
	std::string_view sv;
	CHECK(parser.parse(ctx, unused_data, ident, type_safe::opt_ref(sv)));
	CHECK(sv == "member message");
}
