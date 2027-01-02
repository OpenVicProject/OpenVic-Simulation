#include "openvic-simulation/definition/dataloader/dsl/Key.hpp"

#include <string>
#include <string_view>
#include <vector>

#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/List.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ListSink.hpp"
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

TEST_CASE("an expected key that is present matches and sinks its value through") {
	std::vector<std::string> recorded;
	int fired = 0;
	std::vector<std::string> func_values;
	auto func = [&fired, &func_values](auto&, auto&, auto const*, auto... values) {
		++fired;
		(func_values.emplace_back(values), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "one") });

	auto list_rule = dsl::list(dsl::silence_unknown, (dsl::expect<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	REQUIRE(recorded.size() == 1);
	CHECK(recorded[0] == "one");
	REQUIRE(func_values.size() == 1);
	CHECK(func_values[0] == "one");
	CHECK(fired == 1);
	CHECK(collect(ctx.diagnostic).empty());
}
TEST_CASE("a missing expected key reports EXPECT_KEY once and the sink is not called") {
	std::vector<std::string> recorded;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("beta", "one") });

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

TEST_CASE("an absent optional key is silent; the other rule still sinks") {
	std::vector<std::string> alpha_vals;
	std::vector<std::string> beta_vals;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("beta", "two") });

	auto list_rule = dsl::list(
						 dsl::silence_unknown, (dsl::optional<"alpha"> = RecFlat { &alpha_vals }),
						 (dsl::expect<"beta"> = RecFlat { &beta_vals })
	)
						 .sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	CHECK(alpha_vals.empty());
	REQUIRE(beta_vals.size() == 1);
	CHECK(beta_vals[0] == "two");
	CHECK(fired == 1);
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("a present optional key matches normally") {
	std::vector<std::string> recorded;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "one") });

	auto list_rule = dsl::list(dsl::silence_unknown, (dsl::optional<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	REQUIRE(recorded.size() == 1);
	CHECK(recorded[0] == "one");
	CHECK(fired == 1);
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("many<> accumulates every occurrence in process mode") {
	std::vector<std::string> occurrences;

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_assign("alpha", "two"),
			ast.create_assign("alpha", "three"),
		}
	);

	auto list_rule = dsl::list((dsl::many<"alpha"> = ManyProcRule { &occurrences }));
	dsl::Traverse(list_rule)(root);

	REQUIRE(occurrences.size() == 3);
	CHECK(occurrences[0] == "one");
	CHECK(occurrences[1] == "two");
	CHECK(occurrences[2] == "three");
}

TEST_CASE("repeated many<> keys are silently allowed") {
	std::vector<std::string> recorded;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_assign("alpha", "two"),
		}
	);

	auto list_rule = dsl::list(dsl::silence_unknown, (dsl::many<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	CHECK(primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY) == nullptr);
	CHECK(count_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY) == 0);
}

TEST_CASE("a repeated expected key reports FOUND_DUPLICATE_KEY at ERROR") {
	std::vector<std::string> recorded;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_assign("alpha", "two"),
		}
	);

	auto list_rule = dsl::list(dsl::silence_unknown, (dsl::expect<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_KEY);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_has(*item, "Duplicate key"));
}

TEST_CASE("parser-less matching compares key text; mismatches take the unknown-key path") {
	std::vector<std::string> recorded;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_assign("beta", "two"),
		}
	);

	auto list_rule = dsl::list((dsl::expect<"alpha"> = RecFlat { &recorded })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(root);

	REQUIRE(recorded.size() == 1);
	CHECK(recorded[0] == "one");
	CHECK(!ctx.find_intern("alpha"));

	DiagnosticItem const* unknown = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_UNKNOWN_KEY);
	REQUIRE(unknown != nullptr);
	CHECK(unknown->level() == DiagnosticLevel::WARN);
	CHECK(msg_has(*unknown, "Unknown key"));
}

TEST_CASE("parser-present matching compares interned symbols") {
	TestParser parser { "alpha = one\nbeta = two\n" };
	REQUIRE(parser.parsed());

	std::vector<std::string> alpha_vals;
	std::vector<std::string> beta_vals;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	auto list_rule =
		dsl::list((dsl::expect<"alpha"> = RecFlat { &alpha_vals }), (dsl::expect<"beta"> = RecFlat { &beta_vals })).sink(func);
	auto ctx = dsl::Traverse(list_rule)(*parser.parser(), parser.root());

	REQUIRE(alpha_vals.size() == 1);
	CHECK(alpha_vals[0] == "one");
	REQUIRE(beta_vals.size() == 1);
	CHECK(beta_vals[0] == "two");
	CHECK(fired == 1);
	CHECK(bool(ctx.find_intern("alpha")));

	CHECK(collect(ctx.diagnostic).empty());
	CHECK(collect(parser.bag()).empty());
}
