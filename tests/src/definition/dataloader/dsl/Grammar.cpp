#include "openvic-simulation/definition/dataloader/dsl/Grammar.hpp"

#include <string_view>
#include <type_traits>
#include <vector>

#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Process.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Sink.hpp"
#include "openvic-simulation/definition/dataloader/dsl/TraverseContext.hpp"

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
		dsl::fake_data data;
	};

}

TEST_CASE("visit_flat happy path forwards FlatValue nodes and never fires the fallback") {
	Fixture f;
	auto* node = f.ast.create_identifier("target");

	bool called = false;
	ast::FlatValue const* forwarded = nullptr;
	bool result = dsl::visit_flat(
		f.ctx, f.data, node, [&called, &forwarded](dsl::TraverseContext&, dsl::fake_data&, ast::FlatValue const* v) {
			called = true;
			forwarded = v;
			return true;
		}
	);

	CHECK(result);
	CHECK(called);
	CHECK(forwarded == node);
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("visit_flat negative matrix reports exactly one C0101 error per wrong kind") {
	auto run_case = [](ast::Node const* node) {
		Fixture f;
		bool called = false;
		bool result = dsl::visit_flat(f.ctx, f.data, node, [&called](auto&, auto&, auto const*) {
			called = true;
			return true;
		});
		CHECK(!called);
		CHECK(!result);

		auto const items = collect(f.ctx.diagnostic);
		REQUIRE(items.size() == 1);
		CHECK(items[0]->is_primary());
		CHECK(items[0]->level() == DiagnosticLevel::ERROR);
		CHECK(code_is(*items[0], diagnostic::code_type::EXPECT_NODE_FLAT_VALUE));
		CHECK(msg_has(*items[0], "Expected a flat value"));
	};

	TestAst ast;
	run_case(ast.create_root());	run_case(ast.create_list({}));	run_case(ast.create_assign("k", "v"));	run_case(ast.create_value_statement("bare"));}

TEST_CASE("visit_assign negative matrix reports exactly one C0102 error per wrong kind") {
	auto run_case = [](ast::Node const* node) {
		Fixture f;
		bool called = false;
		bool result = dsl::visit_assign(f.ctx, f.data, node, [&called](auto&, auto&, auto const*) {
			called = true;
			return true;
		});
		CHECK(!called);
		CHECK(!result);

		auto const items = collect(f.ctx.diagnostic);
		REQUIRE(items.size() == 1);
		CHECK(items[0]->is_primary());
		CHECK(items[0]->level() == DiagnosticLevel::ERROR);
		CHECK(code_is(*items[0], diagnostic::code_type::EXPECT_NODE_ASSIGN_STATEMENT));
		CHECK(msg_has(*items[0], "assign statement"));
	};

	TestAst ast;
	run_case(ast.create_root());	run_case(ast.create_list({}));	run_case(ast.create_identifier("x"));	run_case(ast.create_value_statement("bare"));}

TEST_CASE("visit_list_or_tree negative matrix reports exactly one C0100 error per wrong kind") {
	auto run_case = [](ast::Node const* node) {
		Fixture f;
		bool called = false;
		bool result = dsl::visit_list_or_tree(f.ctx, f.data, node, [&called](auto&, auto&, auto const*) {
			called = true;
			return true;
		});
		CHECK(!called);
		CHECK(!result);

		auto const items = collect(f.ctx.diagnostic);
		REQUIRE(items.size() == 1);
		CHECK(items[0]->is_primary());
		CHECK(items[0]->level() == DiagnosticLevel::ERROR);
		CHECK(code_is(*items[0], diagnostic::code_type::EXPECT_NODE_FILE_TREE_OR_LIST_VALUE));
		CHECK(msg_has(*items[0], "Expected a file tree or list value"));
	};

	TestAst ast;
	run_case(ast.create_assign("k", "v"));	run_case(ast.create_identifier("x"));	run_case(ast.create_value_statement("bare"));}

TEST_CASE("custom fallbacks are invoked exactly once and their result is returned verbatim") {
	Fixture f;
	auto* wrong_node = f.ast.create_value_statement("bare");

	int flat_fallback_calls = 0;
	int flat_result = dsl::visit_flat(
		f.ctx, f.data, wrong_node,
		[](auto&, auto&, auto const*) {
			return true;
		},
		[&flat_fallback_calls] {
			++flat_fallback_calls;
			return 7;
		}
	);
	CHECK(flat_result == 7);
	CHECK(flat_fallback_calls == 1);
	CHECK(collect(f.ctx.diagnostic).size() == 1);

	f.ctx.diagnostic.clear();
	int assign_fallback_calls = 0;
	bool assign_result = dsl::visit_assign(
		f.ctx, f.data, f.ast.create_list({}),
		[](auto&, auto&, auto const*) {
			return true;
		},
		[&assign_fallback_calls] {
			++assign_fallback_calls;
			return false;
		}
	);
	CHECK(!assign_result);
	CHECK(assign_fallback_calls == 1);

	f.ctx.diagnostic.clear();
	int tree_fallback_calls = 0;
	bool tree_result = dsl::visit_list_or_tree(
		f.ctx, f.data, f.ast.create_identifier("x"),
		[](auto&, auto&, auto const*) {
			return true;
		},
		[&tree_fallback_calls] {
			++tree_fallback_calls;
			return true;
		}
	);
	CHECK(tree_result);
	CHECK(tree_fallback_calls == 1);

	f.ctx.diagnostic.clear();
	bool untouched = false;
	dsl::visit_flat(
		f.ctx, f.data, f.ast.create_identifier("ok"),
		[](auto&, auto&, auto const*) {
			return true;
		},
		[&untouched] {
			untouched = true;
			return true;
		}
	);
	CHECK(!untouched);
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("visit_assign and visit_list_or_tree happy paths forward their kinds") {
	Fixture f;

	auto* assign = f.ast.create_assign("key", "value");
	bool assign_called = false;
	ast::AssignStatement const* assign_forwarded = nullptr;
	bool assign_result = dsl::visit_assign(
		f.ctx, f.data, assign, [&assign_called, &assign_forwarded](auto&, auto&, ast::AssignStatement const* v) {
			assign_called = true;
			assign_forwarded = v;
			return true;
		}
	);
	CHECK(assign_result);
	CHECK(assign_called);
	CHECK(assign_forwarded == assign);

	auto* tree = f.ast.create_file_tree({ f.ast.create_value_statement("stmt") });
	size_t tree_calls = 0;
	bool tree_result = dsl::visit_list_or_tree(f.ctx, f.data, tree, [&tree_calls](auto&, auto&, auto const*) {
		++tree_calls;
		return true;
	});
	CHECK(tree_result);
	CHECK(tree_calls == 1);

	auto* list = f.ast.create_list({});
	bool list_result = dsl::visit_list_or_tree(f.ctx, f.data, list, [&tree_calls](auto&, auto&, auto const*) {
		++tree_calls;
		return true;
	});
	CHECK(list_result);
	CHECK(tree_calls == 2);
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("process_event wraps a functor, forwards all three arguments, returns its result") {
	Fixture f;
	auto* node = f.ast.create_identifier("x");

	bool seen_node = false;
	auto counter = [&seen_node, node](auto&, auto&, auto const* n) {
		seen_node = (n == node);
		return true;
	};
	auto rule = dsl::process_event(counter);

	static_assert(dsl::process_rule<decltype(rule)>);

	CHECK(rule.event_process(f.ctx, f.data, node));
	CHECK(seen_node);

	auto falsifier = [](auto&, auto&, auto const*) {
		return false;
	};
	auto falsifier_rule = dsl::process_event(falsifier);
	static_assert(dsl::process_rule<decltype(falsifier_rule)>);
	CHECK(!falsifier_rule.event_process(f.ctx, f.data, node));

	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("sink_event forwards the sink through and propagates the sink's result") {
	Fixture f;
	auto* node = f.ast.create_identifier("x");

	auto inner_sink = [node](auto&, auto&, auto const* n, int extra) {
		CHECK(n == node);
		CHECK(extra == 42);
		return true;
	};

	auto forwarding = [](auto& ctx, auto& data, auto const* n, auto&& sink) {
		return sink(ctx, data, n, 42);
	};
	auto rule = dsl::sink_event(forwarding);

	static_assert(dsl::event_sink_function<decltype(forwarding)>);
	static_assert(dsl::sink_rule<decltype(rule)>);

	auto void_forwarding = [](auto& ctx, auto& data, auto const* n, auto&& sink) {
		sink(ctx, data, n, 42); // returns void -> not convertible to bool
	};
	static_assert(!dsl::event_sink_function<decltype(void_forwarding)>);

	CHECK(rule.event_sink(f.ctx, f.data, node, inner_sink));

	auto rejecting = [](auto& ctx, auto& data, auto const* n, auto&& sink) {
		return sink(ctx, data, n, 0);
	};
	auto rejecting_rule = dsl::sink_event(rejecting);
	auto false_sink = [](auto&, auto&, auto const*, int) {
		return false;
	};
	CHECK(!rejecting_rule.event_sink(f.ctx, f.data, node, false_sink));

	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("fake_data and default_visit_fallback pin the compile-time contracts") {
	auto sink_shaped = [](auto&, auto&, auto const*, auto&&...) {
		return true;
	};
	// event_sink_function/sink_rule expect the wrapper shape: (ctx, data, node, sink).
	auto event_shaped = [](auto& ctx, auto& data, auto const* n, auto&& sink) {
		return sink(ctx, data, n);
	};
	auto process_shaped = [](auto&, auto&, auto const*) {
		return true;
	};

	static_assert(dsl::invocable_sink_with<decltype(sink_shaped), dsl::fake_data>);
	static_assert(dsl::invocable_sink_with<decltype(sink_shaped), dsl::fake_data, int, std::string_view>);
	static_assert(dsl::invocable_r<decltype(process_shaped), bool, dsl::TraverseContext&, dsl::fake_data&, ast::Node const*>);
	static_assert(dsl::event_sink_function<decltype(event_shaped)>);
	static_assert(dsl::process_rule<decltype(dsl::process_event(process_shaped))>);
	static_assert(dsl::sink_rule<decltype(dsl::sink_event(event_shaped))>);
	static_assert(dsl::rule<decltype(dsl::process_event(process_shaped))>);
	static_assert(!dsl::required_rule<int>);
	static_assert(!dsl::no_stop_rule<int>);

	static_assert(std::is_same_v<decltype(dsl::default_visit_fallback()), std::false_type>);
	CHECK(!dsl::default_visit_fallback());
}
