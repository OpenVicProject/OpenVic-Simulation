#include "openvic-simulation/definition/dataloader/dsl/Assignment.hpp"

#include <string>
#include <string_view>
#include <vector>

#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Grammar.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Key.hpp"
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
				[this, sink = OV_FWD(sink)](dsl::TraverseContext& c, TraverseData& d, ast::FlatValue const* fv) mutable {
					std::string text(fv->value().view());
					recorded->emplace_back(text);
					return sink(c, d, fv, text);
				}
			);
		}
	};

	struct Fixture {
		dsl::TraverseContext ctx { nullptr };
		TestAst ast;
		dsl::fake_data data;
	};
} // namespace

TEST_CASE("_assign sinks through the left rule when only the left rule is a sink rule") {
	std::vector<std::string> left_vals;
	std::vector<std::string> right_vals;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	Fixture f;
	ast::AssignStatement* stmt = f.ast.create_assign("alpha", "one");

	auto rule = dsl::assignment(RecFlat { &left_vals }, dsl::expect<"alpha">);
	rule.event_sink(f.ctx, f.data, stmt, func);

	REQUIRE(left_vals.size() == 1);
	CHECK(left_vals[0] == "alpha");
	CHECK(right_vals.empty());
	CHECK(fired == 1);
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("_assign sinks through the right rule when only the right rule is a sink rule") {
	std::vector<std::string> left_vals;
	std::vector<std::string> right_vals;
	int fired = 0;
	auto func = [&fired](auto&, auto&, auto const*, auto...) {
		++fired;
		return true;
	};

	Fixture f;
	ast::AssignStatement* stmt = f.ast.create_assign("alpha", "one");

	auto rule = dsl::assignment(dsl::expect<"alpha">, RecFlat { &right_vals });
	rule.event_sink(f.ctx, f.data, stmt, func);

	CHECK(left_vals.empty());
	REQUIRE(right_vals.size() == 1);
	CHECK(right_vals[0] == "one");
	CHECK(fired == 1);
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("_assign propagates rule_is_required from its left rule") {
	static_assert(dsl::rule_is_required<decltype(dsl::expect<"k"> = RecFlat { nullptr })>::value);
	static_assert(!dsl::rule_is_required<decltype(dsl::optional<"k"> = RecFlat { nullptr })>::value);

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
	CHECK(msg_has(*item, "alpha"));
	CHECK(fired == 0);
	CHECK(recorded.empty());
}

TEST_CASE("_assign sinks through both rules, left value first") {
	std::vector<std::string> left_vals;
	std::vector<std::string> right_vals;
	std::vector<std::string> sink_args;
	int fired = 0;
	auto func = [&fired, &sink_args](auto&, auto&, auto const*, auto... args) {
		++fired;
		(sink_args.emplace_back(args), ...);
		return true;
	};

	Fixture f;
	ast::AssignStatement* stmt = f.ast.create_assign("alpha", "one");

	auto rule = dsl::assignment(RecFlat { &left_vals }, RecFlat { &right_vals });
	rule.event_sink(f.ctx, f.data, stmt, func);

	CHECK(fired == 1);
	REQUIRE(left_vals.size() == 1);
	REQUIRE(right_vals.size() == 1);
	CHECK(left_vals[0] == "alpha");
	CHECK(right_vals[0] == "one");
	REQUIRE(sink_args.size() == 2);
	CHECK(sink_args[0] == "alpha");
	CHECK(sink_args[1] == "one");
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("_assign on a non-assign node reports the visit_assign fallback diagnostic") {
	std::vector<std::string> recorded;
	Fixture f;
	ast::ValueStatement* stmt = f.ast.create_value_statement("alpha = one");

	auto rule = dsl::assignment(dsl::expect<"alpha">, RecFlat { &recorded });
	auto matched = rule.event_match(f.ctx, f.data, stmt);

	CHECK_FALSE(matched);
	CHECK(recorded.empty());

	DiagnosticItem const* item = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_ASSIGN_STATEMENT);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_has(*item, "assign statement"));
}
