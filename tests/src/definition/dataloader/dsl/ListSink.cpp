#include "openvic-simulation/definition/dataloader/dsl/ListSink.hpp"

#include <string>
#include <string_view>
#include <vector>

#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Key.hpp"
#include "openvic-simulation/definition/dataloader/dsl/List.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ListOptions.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Traverse.hpp"
#include "openvic-simulation/definition/dataloader/dsl/TraverseContext.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

namespace ast = ovdl::v2script::ast;

namespace {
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

TEST_CASE("required rule on an empty tree fires EXPECT_KEY") {
	std::vector<std::string> recorded;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({});

	auto list_rule = dsl::list(dsl::silence_unknown, (dsl::expect<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_KEY);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*item, "Expected key: alpha"));
	CHECK(count_code(ctx.diagnostic, diagnostic::code_type::EXPECT_KEY) == 1);

	CHECK(fired == 0);
	CHECK(recorded.empty());
}

TEST_CASE("optional-only rules on an empty tree succeed with no values") {
	std::vector<std::string> recorded;
	int fired = 0;
	std::vector<std::string> func_values;
	auto func = [&fired, &func_values](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({});

	auto list_rule = dsl::list((dsl::optional<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	CHECK(collect(ctx.diagnostic).empty());
	CHECK(fired == 1);
	CHECK(func_values.empty());
	CHECK(recorded.empty());
}

TEST_CASE("the accumulated tuple follows rule order") {
	std::vector<std::string> alpha_vals;
	std::vector<std::string> beta_vals;
	int fired = 0;
	std::vector<std::string> func_values;
	ast::Node const* node_seen = nullptr;
	auto func = [&fired, &func_values, &node_seen](auto&, auto&, ast::Node const* node_arg, auto... values) {
		++fired;
		node_seen = node_arg;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("beta", "B1"),
			ast.create_assign("alpha", "A1"),
		}
	);

	auto list_rule = dsl::list(
						 dsl::silence_unknown, (dsl::expect<"alpha"> = RecFlat { &alpha_vals }),
						 (dsl::expect<"beta"> = RecFlat { &beta_vals })
	)
						 .sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	REQUIRE(alpha_vals.size() == 1);
	CHECK(alpha_vals[0] == "A1");
	REQUIRE(beta_vals.size() == 1);
	CHECK(beta_vals[0] == "B1");

	CHECK(fired == 1);
	REQUIRE(func_values.size() == 2);
	CHECK(func_values[0] == "A1");
	CHECK(func_values[1] == "B1");

	CHECK(node_seen == nullptr);
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("a rejected duplicate key is reported at ERROR and not sunk") {
	std::vector<std::string> recorded;
	std::vector<std::string> func_values;
	int fired = 0;
	auto func = [&fired, &func_values](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "one"), ast.create_assign("alpha", "two") });

	auto list_rule = dsl::list(dsl::expect<"alpha"> = RecFlat { &recorded }).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	REQUIRE(recorded.size() == 1);
	CHECK(recorded[0] == "one");

	DiagnosticItem const* duplicate = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY);
	REQUIRE(duplicate != nullptr);
	CHECK(duplicate->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*duplicate, "Duplicate key with value: [alpha, two]"));
	CHECK(count_primaries(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY) == 1);
	CHECK(count_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY) == 2);

	CHECK(primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_KEY) == nullptr);
	CHECK(primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY) == nullptr);
	CHECK(collect(ctx.diagnostic).size() == 2);

	CHECK(fired == 1);
	REQUIRE(func_values.size() == 1);
	CHECK(func_values[0] == "one");
}

TEST_CASE("an optional key rejects duplicates too") {
	std::vector<std::string> recorded;
	std::vector<std::string> func_values;
	int fired = 0;
	auto func = [&fired, &func_values](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "one"), ast.create_assign("alpha", "two") });

	auto list_rule = dsl::list(dsl::optional<"alpha"> = RecFlat { &recorded }).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	REQUIRE(recorded.size() == 1);
	CHECK(recorded[0] == "one");

	DiagnosticItem const* duplicate = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY);
	REQUIRE(duplicate != nullptr);
	CHECK(duplicate->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*duplicate, "Duplicate key with value: [alpha, two]"));
	CHECK(count_primaries(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY) == 1);

	CHECK(primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_KEY) == nullptr);

	CHECK(fired == 1);
	REQUIRE(func_values.size() == 1);
	CHECK(func_values[0] == "one");
}

TEST_CASE("a zero-rule list .sink(func) compiles, fires once with the root, reports nothing") {
	int fired = 0;
	ast::Node const* node_seen = nullptr;
	std::vector<std::string> func_values;
	auto func = [&fired, &node_seen, &func_values](auto&, auto&, ast::Node const* node_arg, auto... values) {
		++fired;
		node_seen = node_arg;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_value_statement("lonely"),
		}
	);

	auto list_rule = dsl::list().sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	CHECK(fired == 1);
	CHECK(node_seen == root);
	CHECK(func_values.empty());
	CHECK(collect(ctx.diagnostic).empty());
}
