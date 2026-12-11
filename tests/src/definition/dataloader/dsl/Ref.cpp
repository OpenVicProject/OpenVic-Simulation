#include "openvic-simulation/definition/dataloader/dsl/Ref.hpp"

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Grammar.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Key.hpp"
#include "openvic-simulation/definition/dataloader/dsl/List.hpp"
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
					return sink(c, d, fv, text);
				}
			);
		}
	};
}

TEST_CASE("ref(vector).emplace_back appends one pair per statement, in rule order") {
	std::vector<std::pair<std::string, std::string>> pairs;
	std::vector<std::string> alpha_vals;
	std::vector<std::string> beta_vals;

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("beta", "B"),
			ast.create_assign("alpha", "A"),
		}
	);

	auto rule = dsl::ref(pairs).emplace_back(
		(dsl::expect<"alpha"> = RecFlat { &alpha_vals }), (dsl::expect<"beta"> = RecFlat { &beta_vals })
	);
	auto ctx = dsl::Traverse(rule)(root);

	REQUIRE(pairs.size() == 1);
	CHECK(pairs[0].first == "A");
	CHECK(pairs[0].second == "B");
	REQUIRE(alpha_vals.size() == 1);
	CHECK(alpha_vals[0] == "A");
	REQUIRE(beta_vals.size() == 1);
	CHECK(beta_vals[0] == "B");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("ref(T).construct() overwrites the target instead of merging") {
	std::string t = "old";
	std::vector<std::string> recorded;

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "new") });

	auto rule = dsl::ref(t).construct((dsl::expect<"alpha"> = RecFlat { &recorded }));
	auto ctx = dsl::Traverse(rule)(root);

	CHECK(t == "new");
	REQUIRE(recorded.size() == 1);
	CHECK(recorded[0] == "new");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("ref(T).sink() forwards T const& as an extra sink argument") {
	std::string stored = "stored";
	int fired = 0;
	std::vector<std::string> arg_log;
	auto func = [&fired, &arg_log](auto&, auto&, auto const*, auto... extra) {
		++fired;
		(arg_log.emplace_back(extra), ...);
		return true;
	};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "one") });

	auto rule = dsl::list(dsl::ref(stored).sink()).sink(func);
	auto ctx = dsl::Traverse(rule)(root);

	CHECK(fired == 1);
	REQUIRE(arg_log.size() == 1);
	CHECK(arg_log[0] == "stored");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("ref(map).try_emplace inserts key and mapped value from the rule values") {
	std::map<std::string, std::string> map;
	std::vector<std::string> key_vals;
	std::vector<std::string> val_vals;

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_assign("beta", "two"),
		}
	);

	auto rule = dsl::ref(map).try_emplace(
		(dsl::expect<"alpha"> = RecFlat { &key_vals }), (dsl::expect<"beta"> = RecFlat { &val_vals })
	);
	auto ctx = dsl::Traverse(rule)(root);

	REQUIRE(map.size() == 1);
	CHECK(map.at("one") == "two");
	REQUIRE(key_vals.size() == 1);
	CHECK(key_vals[0] == "one");
	REQUIRE(val_vals.size() == 1);
	CHECK(val_vals[0] == "two");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("ref(map).try_emplace on an existing key reports C0402") {
	std::map<std::string, std::string> map { { "dup", "original" } };
	std::vector<std::string> key_vals;
	std::vector<std::string> val_vals;

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "dup"),
			ast.create_assign("beta", "replacement"),
		}
	);

	auto rule = dsl::ref(map).try_emplace(
		(dsl::expect<"alpha"> = RecFlat { &key_vals }), (dsl::expect<"beta"> = RecFlat { &val_vals })
	);
	auto ctx = dsl::Traverse(rule)(root);

	REQUIRE(map.size() == 1);
	CHECK(map.at("dup") == "original");

	DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::FOUND_DUPLICATE_MAP_KEY);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::WARN);
	CHECK(msg_has(*item, "Duplicate map key failed"));
}

TEST_CASE("ref(container).emplace constructs value_type from the rule values") {
	std::set<std::pair<std::string, std::string>> entries;
	std::vector<std::string> key_vals;
	std::vector<std::string> val_vals;

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "one"),
			ast.create_assign("beta", "two"),
		}
	);

	auto rule = dsl::ref(entries).emplace(
		(dsl::expect<"alpha"> = RecFlat { &key_vals }), (dsl::expect<"beta"> = RecFlat { &val_vals })
	);
	auto ctx = dsl::Traverse(rule)(root);

	REQUIRE(entries.size() == 1);
	CHECK(entries.count({ "one", "two" }) == 1);
	REQUIRE(key_vals.size() == 1);
	CHECK(key_vals[0] == "one");
	REQUIRE(val_vals.size() == 1);
	CHECK(val_vals[0] == "two");
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("ref(T).setter() composed inside a list") {
	fixed_point_t value {};

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("alpha", "1.5"),
			ast.create_assign("alpha", "-2.25"),
		}
	);

	auto rule = dsl::list(dsl::many<"alpha"> = dsl::ref(value).setter());
	auto ctx = dsl::Traverse(rule)(root);

	CHECK(value.get_raw_value() == -(9ll << 16) / 4);
	CHECK(collect(ctx.diagnostic).empty());
}
