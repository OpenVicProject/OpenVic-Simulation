#include "openvic-simulation/definition/dataloader/dsl/List.hpp"

#include <string>
#include <string_view>
#include <vector>

#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Key.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ListOptions.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ListSink.hpp"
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
					// forward the value downstream (sink-chain convention: node, then values)
					return sink(c, d, fv, text);
				}
			);
		}
	};

	struct ManyProcRule {
		std::vector<std::string>* occurrences;

		template<typename TraverseData, typename Node>
		std::true_type event_process(dsl::TraverseContext& ctx, TraverseData& data, Node const* node) {
			dsl::visit_flat(ctx, data, node, [this](dsl::TraverseContext&, TraverseData&, ast::FlatValue const* fv) {
				occurrences->emplace_back(std::string(fv->value().view()));
				return true;
			});
			return {};
		}
	};
}

TEST_CASE("only the first matching rule fires") {
	std::vector<std::string> first_hits;
	std::vector<std::string> second_hits;
	int fired = 0;
	std::vector<std::string> func_values;
	auto func = [&fired, &func_values](auto&, auto&, auto const* node_arg, auto... values) {
		++fired;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "one") });

	auto list_rule = dsl::list(
						 dsl::silence_unknown, (dsl::expect<"alpha"> = RecFlat { &first_hits }),
						 (dsl::optional<"alpha"> = RecFlat { &second_hits })
	)
						 .sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	REQUIRE(first_hits.size() == 1);
	CHECK(first_hits[0] == "one");
	CHECK(second_hits.empty());
	CHECK(fired == 1);
	REQUIRE(func_values.size() == 1);
	CHECK(func_values[0] == "one");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("a statement falls through to the next matching rule") {
	std::vector<std::string> alpha_vals;
	std::vector<std::string> beta_vals;
	int fired = 0;
	std::vector<std::string> func_values;
	auto func = [&fired, &func_values](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_assign("beta", "two"),
		}
	);

	auto list_rule = dsl::list(
						 dsl::silence_unknown, (dsl::optional<"alpha"> = RecFlat { &alpha_vals }),
						 (dsl::optional<"beta"> = RecFlat { &beta_vals })
	)
						 .sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	REQUIRE(alpha_vals.size() == 1);
	CHECK(alpha_vals[0] == "one");
	REQUIRE(beta_vals.size() == 1);
	CHECK(beta_vals[0] == "two");
	CHECK(fired == 1);
	REQUIRE(func_values.size() == 2);
	CHECK(func_values[0] == "one");
	CHECK(func_values[1] == "two");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("a statement matching no rule reports FOUND_UNKNOWN_KEY at the default WARN level") {
	std::vector<std::string> recorded;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("beta", "one") });

	auto list_rule = dsl::list((dsl::expect<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	DiagnosticItem const* unknown = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY);
	REQUIRE(unknown != nullptr);
	CHECK(unknown->level() == DiagnosticLevel::WARN);
	CHECK(msg_has(*unknown, "Unknown key"));
	CHECK(count_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY) == 1);

	CHECK(primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_KEY) != nullptr);
	CHECK(fired == 0);
	CHECK(recorded.empty());
}

TEST_CASE("error_for_unknown raises the unknown-key diagnostic to ERROR") {
	std::vector<std::string> recorded;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("beta", "one") });

	auto list_rule = dsl::list(dsl::error_for_unknown, (dsl::expect<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	DiagnosticItem const* unknown = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY);
	REQUIRE(unknown != nullptr);
	CHECK(unknown->level() == DiagnosticLevel::ERROR);
	CHECK(msg_has(*unknown, "Unknown key"));
	CHECK(count_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY) == 1);
	CHECK(fired == 0);
	CHECK(recorded.empty());
}

TEST_CASE("silence_unknown suppresses the unknown-key diagnostic entirely") {
	std::vector<std::string> recorded;
	int fired = 0;
	std::vector<std::string> func_values;
	auto func = [&fired, &func_values](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("beta", "one") });

	auto list_rule = dsl::list(dsl::silence_unknown, (dsl::optional<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	CHECK(collect(ctx.diagnostic).empty());
	CHECK(fired == 1);
	CHECK(func_values.empty());
	CHECK(recorded.empty());
}

TEST_CASE("a later option tag wholly clobbers the options of an earlier one") {
	std::vector<std::string> recorded;
	int fired = 0;
	std::vector<std::string> func_values;
	auto func = [&fired, &func_values](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_assign("alpha", "two"),
			ast.create_assign("beta", "three"),
		}
	);

	auto list_rule = dsl::list(
						 dsl::set_list_options<{ .unknown_log_level = DiagnosticLevel::ERROR,
												 .duplicate_log_level = DiagnosticLevel::INFO }>,
						 dsl::warn_for_unknown, (dsl::expect<"alpha"> = RecFlat { &recorded })
	)
						 .sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	DiagnosticItem const* duplicate = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY);
	REQUIRE(duplicate != nullptr);
	CHECK(duplicate->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*duplicate, "Duplicate key with value: [alpha, two]"));
	CHECK(count_primaries(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY) == 1);

	DiagnosticItem const* unknown = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY);
	REQUIRE(unknown != nullptr);
	CHECK(unknown->level() == DiagnosticLevel::WARN);
	CHECK(msg_has(*unknown, "Unknown key"));
	CHECK(count_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY) == 1);

	REQUIRE(recorded.size() == 1);
	CHECK(recorded[0] == "one");
	CHECK(fired == 1);
	REQUIRE(func_values.size() == 1);
	CHECK(func_values[0] == "one");
}

TEST_CASE("an empty rule list in process mode reports every statement unknown") {
	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_value_statement("lonely"),
		}
	);

	auto list_rule = dsl::list();
	auto ctx = dsl::Traverse(list_rule)(root);

	DiagnosticItem const* unknown_key = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY);
	REQUIRE(unknown_key != nullptr);
	CHECK(unknown_key->level() == DiagnosticLevel::WARN);
	CHECK(msg_is(*unknown_key, "Unknown key with value: [alpha, one]"));
	CHECK(count_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY) == 1);

	DiagnosticItem const* unknown_node = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_NODE);
	REQUIRE(unknown_node != nullptr);
	CHECK(unknown_node->level() == DiagnosticLevel::WARN);
	CHECK(msg_is(*unknown_node, "Unknown node: value statement"));
	CHECK(count_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_NODE) == 1);
}

TEST_CASE("a nested list value is reached through the visit_list_or_tree recursion") {
	std::vector<std::string> hits;

	TestAst ast;
	ast::ListValue* inner = ast.create_list(
		{
			ast.create_assign("alpha", "in1"),
			ast.create_assign("alpha", "in2"),
		}
	);

	auto list_rule = dsl::list((dsl::many<"alpha"> = ManyProcRule { &hits }));
	dsl::Traverse(list_rule)(inner);

	REQUIRE(hits.size() == 2);
	CHECK(hits[0] == "in1");
	CHECK(hits[1] == "in2");
}

TEST_CASE("a list rule driven on the wrong node kind reports exactly one 0xC0100") {
	dsl::TraverseContext ctx { nullptr };
	dsl::fake_data data;
	TestAst ast;
	std::vector<std::string> recorded;

	auto list_rule = dsl::list((dsl::expect<"alpha"> = RecFlat { &recorded }));

	auto result = list_rule.event_process(ctx, data, ast.create_identifier("x"));
	CHECK_FALSE(static_cast<bool>(result));

	auto items = collect(ctx.diagnostic);
	REQUIRE(items.size() == 1);
	CHECK(code_is(*items[0], diagnostic::code_type::EXPECT_NODE_FILE_TREE_OR_LIST_VALUE));
	CHECK(items[0]->level() == DiagnosticLevel::ERROR);
	CHECK(msg_has(*items[0], "file tree or list value"));
	CHECK(recorded.empty());
}

TEST_CASE("process mode honours the rule duplicate policy") {
	std::vector<std::string> strict_hits;
	std::vector<std::string> allowed_hits;

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "one"), ast.create_assign("alpha", "two") });

	auto strict_rule = dsl::list((dsl::expect<"alpha"> = ManyProcRule { &strict_hits }));
	dsl::Traverse(strict_rule)(root);

	REQUIRE(strict_hits.size() == 1);
	CHECK(strict_hits[0] == "one");

	auto allowed_rule = dsl::list((dsl::many<"alpha"> = ManyProcRule { &allowed_hits }));
	dsl::Traverse(allowed_rule)(root);

	REQUIRE(allowed_hits.size() == 2);
	CHECK(allowed_hits[0] == "one");
	CHECK(allowed_hits[1] == "two");
}

TEST_CASE("process mode reports strict duplicates") {
	std::vector<std::string> strict_hits;
	std::vector<std::string> many_hits;

	TestAst strict_ast;
	ast::FileTree* strict_root = strict_ast.create_file_tree(
		{
			strict_ast.create_assign("alpha", "one"),
			strict_ast.create_assign("alpha", "two"),
		}
	);

	auto strict_rule = dsl::list((dsl::expect<"alpha"> = ManyProcRule { &strict_hits }));
	auto ctx = dsl::Traverse(strict_rule)(strict_root);

	DiagnosticItem const* duplicate = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY);
	REQUIRE(duplicate != nullptr);
	CHECK(duplicate->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*duplicate, "Duplicate key with value: [alpha, two]"));
	CHECK(count_primaries(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY) == 1);
	CHECK(count_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY) == 2);

	TestAst many_ast;
	ast::FileTree* many_root = many_ast.create_file_tree(
		{
			many_ast.create_assign("alpha", "one"),
			many_ast.create_assign("alpha", "two"),
		}
	);
	auto many_rule = dsl::list((dsl::many<"alpha"> = ManyProcRule { &many_hits }));
	auto many_ctx = dsl::Traverse(many_rule)(many_root);

	CHECK(collect(many_ctx.diagnostic).empty());
	REQUIRE(many_hits.size() == 2);
}
