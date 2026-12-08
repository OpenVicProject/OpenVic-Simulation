#include "openvic-simulation/definition/dataloader/dsl/Symbol.hpp"

#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Key.hpp"
#include "openvic-simulation/definition/dataloader/dsl/List.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ListSink.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ListOptions.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Traverse.hpp"
#include "openvic-simulation/definition/dataloader/dsl/TraverseContext.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ValueParser.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

namespace ast = ovdl::v2script::ast;

namespace {
	struct RealData {
		template<typename T>
		ValueParser<T> parser_for() const {
			return ValueParser<T> {};
		}
	};

	struct Fixture {
		dsl::TraverseContext ctx { nullptr };
		TestAst ast;
		RealData data;
	};

	template<typename V>
	std::string record_value(V&& value) {
		using Decayed = std::decay_t<V>;
		if constexpr (std::same_as<Decayed, bool>) {
			return value ? "true" : "false";
		} else if constexpr (std::same_as<Decayed, ovdl::symbol<>>) {
			return std::string { value.view() };
		} else {
			return std::string { std::string_view { value } };
		}
	}

	struct RecFlat {
		std::vector<std::string>* recorded;

		template<typename TraverseData, typename Node, typename Sink>
		auto event_sink(dsl::TraverseContext& ctx, TraverseData& data, Node const* node, Sink&& sink) {
			return dsl::visit_flat(
				ctx, data, node,
				[this, sink = OV_FWD(sink)](dsl::TraverseContext& c, TraverseData& d, ast::FlatValue const* fv) {
					std::string text(fv->value().view());
					recorded->emplace_back(text);
					return sink(c, d, fv, text);
				}
			);
		}
	};
}

TEST_CASE("symbol sinks the raw interned symbol zero-copy") {
	Fixture f;
	std::vector<ovdl::symbol<>> sunk;
	std::vector<ast::Node const*> nodes;
	auto sink = [&sunk, &nodes](auto&, auto&, ast::Node const* node, ovdl::symbol<> sym) {
		sunk.push_back(sym);
		nodes.push_back(node);
		return true;
	};

	auto* ident = f.ast.create_identifier("hello");
	CHECK(dsl::symbol.event_sink(f.ctx, f.data, ident, sink));
	REQUIRE(sunk.size() == 1);
	CHECK(sunk[0] == ident->value());
	CHECK(std::string(sunk[0].view()) == "hello");
	CHECK(nodes[0] == ident);

	auto* str = f.ast.create_string("some string");
	CHECK(dsl::symbol.event_sink(f.ctx, f.data, str, sink));
	REQUIRE(sunk.size() == 2);
	CHECK(sunk[1] == str->value());
	CHECK(std::string(sunk[1].view()) == "some string");
	CHECK(nodes[1] == str);

	ast::Value const* abstract = f.ast.create_identifier("again");
	CHECK(dsl::symbol.event_sink(f.ctx, f.data, abstract, sink));
	REQUIRE(sunk.size() == 3);
	CHECK(std::string(sunk[2].view()) == "again");

	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("symbol matches any flat-value node; wrong node kinds report EXPECT_NODE_FLAT_VALUE") {
	Fixture f;

	auto* ident = f.ast.create_identifier("alpha");
	CHECK(dsl::symbol.event_match(f.ctx, f.data, ident));
	CHECK(dsl::symbol.event_process(f.ctx, f.data, ident));
	CHECK(collect(f.ctx.diagnostic).empty());

	auto* str = f.ast.create_string("beta");
	CHECK(dsl::symbol.event_match(f.ctx, f.data, str));
	CHECK(dsl::symbol.event_process(f.ctx, f.data, str));
	CHECK(collect(f.ctx.diagnostic).empty());

	auto* list_node = f.ast.create_list({});
	CHECK_FALSE(dsl::symbol.event_match(f.ctx, f.data, list_node));
	CHECK_FALSE(dsl::symbol.event_process(f.ctx, f.data, list_node));
	bool sunk = false;
	CHECK_FALSE(dsl::symbol.event_sink(f.ctx, f.data, list_node, [&](auto&, auto&, ast::Node const*, auto&&...) {
		sunk = true;
		return true;
	}));
	CHECK_FALSE(sunk);

	auto* null_node = f.ast.create<ast::NullValue>();
	CHECK_FALSE(dsl::symbol.event_match(f.ctx, f.data, null_node));
	CHECK_FALSE(dsl::symbol.event_process(f.ctx, f.data, null_node));
	CHECK_FALSE(dsl::symbol.event_sink(f.ctx, f.data, null_node, [&](auto&, auto&, ast::Node const*, auto&&...) {
		sunk = true;
		return true;
	}));
	CHECK_FALSE(sunk);

	CHECK(count_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FLAT_VALUE) == 6);
	DiagnosticItem const* item = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FLAT_VALUE);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_has(*item, "Expected a flat value"));
}

TEST_CASE("symbol_as<bool> parses the flat value into T") {
	Fixture f;
	std::vector<bool> parsed;
	auto sink = [&parsed](auto&, auto&, ast::Node const*, bool value) {
		parsed.push_back(value);
		return true;
	};

	auto* yes = f.ast.create_identifier("yes");
	CHECK(dsl::symbol_as<bool>.event_sink(f.ctx, f.data, yes, sink));
	auto* no = f.ast.create_identifier("no");
	CHECK(dsl::symbol_as<bool>.event_sink(f.ctx, f.data, no, sink));

	ast::Value const* abstract = f.ast.create_identifier("yes");
	CHECK(dsl::symbol_as<bool>.event_sink(f.ctx, f.data, abstract, sink));

	REQUIRE(parsed.size() == 3);
	CHECK(parsed[0]);
	CHECK(!parsed[1]);
	CHECK(parsed[2]);
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("symbol_as<bool> rejects a non-key symbol") {
	Fixture f;
	std::vector<bool> parsed;
	auto sink = [&parsed](auto&, auto&, ast::Node const*, bool value) {
		parsed.push_back(value);
		return true;
	};

	auto* maybe = f.ast.create_identifier("maybe");
	CHECK_FALSE(dsl::symbol_as<bool>.event_sink(f.ctx, f.data, maybe, sink));
	CHECK(parsed.empty());

	DiagnosticItem const* item = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_VALUE);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_has(*item, "Expected values:"));
}

TEST_CASE("symbol = { list } parsed T arrives first, then the list values") {
	std::vector<std::string> recorded;
	std::vector<std::string> func_values;
	int fired = 0;
	auto func = [&func_values, &fired](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(record_value(values)), ...);
		return true;
	};

	TestAst ast;
	auto list_rule = dsl::list(dsl::silence_unknown, (dsl::expect<"val"> = RecFlat { &recorded })).sink(func);
	auto rule = dsl::assignment(dsl::_symbol<bool> {}, std::move(list_rule));
	ast::AssignStatement* stmt =
		ast.create<ast::AssignStatement>(ast.create_identifier("yes"), ast.create_list({ ast.create_assign("val", "one") }));

	auto ctx = dsl::Traverse(rule)(stmt);

	REQUIRE(fired == 1);
	REQUIRE(func_values.size() == 2);
	CHECK(func_values[0] == "true");
	CHECK(func_values[1] == "one");
	REQUIRE(recorded.size() == 1);
	CHECK(recorded[0] == "one");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("symbol = { list } with an unparsable left symbol fails the sink continuation") {
	std::vector<std::string> recorded;
	std::vector<std::string> func_values;
	int fired = 0;
	auto func = [&func_values, &fired](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(record_value(values)), ...);
		return true;
	};

	TestAst ast;
	auto list_rule = dsl::list(dsl::silence_unknown, (dsl::expect<"val"> = RecFlat { &recorded })).sink(func);
	auto rule = dsl::assignment(dsl::_symbol<bool> {}, std::move(list_rule));
	ast::AssignStatement* stmt =
		ast.create<ast::AssignStatement>(ast.create_identifier("maybe"), ast.create_list({ ast.create_assign("val", "one") }));

	auto ctx = dsl::Traverse(rule)(stmt);

	CHECK(fired == 0);
	CHECK(func_values.empty());
	REQUIRE(recorded.size() == 1);
	CHECK(recorded[0] == "one");

	DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_VALUE);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_has(*item, "Expected values:"));
}

TEST_CASE("expect<\"k\"> = symbol composed inside a sink list traverses zero-copy") {
	std::vector<std::string> func_values;
	int fired = 0;
	auto func = [&func_values, &fired](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(record_value(values)), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "hello"), ast.create_assign("beta", "world") });

	auto rule = dsl::list((dsl::expect<"alpha"> = dsl::symbol), (dsl::expect<"beta"> = dsl::symbol)).sink(func);
	auto ctx = dsl::Traverse(rule)(root);

	CHECK(fired == 1);
	REQUIRE(func_values.size() == 2);
	CHECK(func_values[0] == "hello");
	CHECK(func_values[1] == "world");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("expect<\"k\"> = symbol_as<bool> composed inside a sink list traverses") {
	std::vector<std::string> func_values;
	int fired = 0;
	auto func = [&func_values, &fired](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(record_value(values)), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "yes"), ast.create_assign("beta", "no") });

	auto rule =
		dsl::list((dsl::expect<"alpha"> = dsl::symbol_as<bool>), (dsl::expect<"beta"> = dsl::symbol_as<bool>)).sink(func);
	auto ctx = dsl::Traverse(rule)(root);

	CHECK(fired == 1);
	REQUIRE(func_values.size() == 2);
	CHECK(func_values[0] == "true");
	CHECK(func_values[1] == "false");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("symbol_as<bool> under a real parser consumes the prepared wrapper parser") {
	TestParser parser { "alpha = yes\nbeta = no\n" };
	REQUIRE(parser.parsed());

	std::vector<std::string> func_values;
	int fired = 0;
	auto func = [&func_values, &fired](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(record_value(values)), ...);
		return true;
	};

	auto rule =
		dsl::list((dsl::expect<"alpha"> = dsl::symbol_as<bool>), (dsl::expect<"beta"> = dsl::symbol_as<bool>)).sink(func);
	auto ctx = dsl::Traverse(rule)(*parser.parser(), parser.root());

	CHECK(fired == 1);
	REQUIRE(func_values.size() == 2);
	CHECK(func_values[0] == "true");
	CHECK(func_values[1] == "false");
	CHECK(collect(ctx.diagnostic).empty());
}
