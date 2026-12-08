#include "openvic-simulation/definition/dataloader/dsl/As.hpp"

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include <type_safe/output_parameter.hpp>

#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Assignment.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Key.hpp"
#include "openvic-simulation/definition/dataloader/dsl/List.hpp"
#include "openvic-simulation/definition/dataloader/dsl/ListSink.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Symbol.hpp"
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

	enum class Level : std::uint8_t { low = 0, high = 1 };

	struct SetThenFail {
		template<typename TraverseData, typename Node>
		bool parse(dsl::TraverseContext&, TraverseData&, Node const*, type_safe::output_parameter<bool> out) const {
			out = true;
			return false;
		}
	};

	struct SetThenFailData {
		template<typename T>
		SetThenFail parser_for() const {
			return {};
		}
	};

	struct RecordingAs {
		int* generate_calls;

		auto event_generate_parsers(dsl::TraverseContext&) {
			++*generate_calls;
			return ValueParser<type_safe::output_parameter<bool>> {};
		}

		template<typename TraverseData, typename Node, typename Sink>
		bool event_sink(dsl::TraverseContext& ctx, TraverseData& data, Node const* node, Sink&& sink) const
		requires dsl::invocable_sink_with<Sink, TraverseData, bool>
		{
			return dsl::as<bool>.event_sink(ctx, data, node, OV_FWD(sink));
		}
	};

	struct BoolCollector {
		std::vector<bool>* parsed;
		int* fired;
		bool operator()(auto&, auto&, auto const*, auto... values) const {
			++*fired;
			(parsed->push_back(values), ...);
			return true;
		}
	};

	struct RawnCollector {
		std::vector<std::int64_t>* raws;
		int* fired;
		bool operator()(auto&, auto&, auto const*, auto... values) const {
			++*fired;
			(raws->push_back(values.get_raw_value()), ...);
			return true;
		}
	};

	struct SameTypeAssignDriver {
		std::vector<std::pair<bool, bool>> results;
		dsl::_assign<dsl::_symbol<bool>, dsl::_as<bool>> assign;

		auto event_generate_parsers(dsl::TraverseContext& ctx) {
			return assign.event_generate_parsers(ctx);
		}

		template<typename TraverseData, typename Node>
		bool event_process(dsl::TraverseContext& ctx, TraverseData& data, Node const* node) {
			return assign.event_sink(ctx, data, node, [this](auto&, auto&, auto const*, auto lhs, auto rhs) {
				results.emplace_back(lhs, rhs);
				return true;
			});
		}
	};
}

namespace OpenVic::dataloader {
	template<>
	struct ValueParser<Level> : ValueMapper<Level, KV<"low", Level::low>, KV<"high", Level::high>> {};
}

TEST_CASE("as<bool> sinks the parsed value from a flat-value node") {
	Fixture f;
	std::vector<bool> parsed;
	auto sink = [&parsed](auto&, auto&, ast::Node const*, bool value) {
		parsed.push_back(value);
		return true;
	};

	auto* yes = f.ast.create_identifier("yes");
	CHECK(dsl::as<bool>.event_sink(f.ctx, f.data, yes, sink));
	auto* no = f.ast.create_identifier("no");
	CHECK(dsl::as<bool>.event_sink(f.ctx, f.data, no, sink));

	ast::Value const* abstract = f.ast.create_identifier("yes");
	CHECK(dsl::as<bool>.event_sink(f.ctx, f.data, abstract, sink));

	REQUIRE(parsed.size() == 3);
	CHECK(parsed[0]);
	CHECK(!parsed[1]);
	CHECK(parsed[2]);
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("as<fixed_point_t> sinks the parsed raw fixed-point value") {
	Fixture f;
	std::vector<std::int64_t> raws;
	auto sink = [&raws](auto&, auto&, ast::Node const*, fixed_point_t value) {
		raws.push_back(value.get_raw_value());
		return true;
	};

	auto* one_and_half = f.ast.create_identifier("1.5");
	CHECK(dsl::as<fixed_point_t>.event_sink(f.ctx, f.data, one_and_half, sink));
	auto* negative = f.ast.create_identifier("-2.25");
	CHECK(dsl::as<fixed_point_t>.event_sink(f.ctx, f.data, negative, sink));

	REQUIRE(raws.size() == 2);
	CHECK(raws[0] == (3ll << 16) / 2);
	CHECK(raws[1] == -(9ll << 16) / 4);
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("as<Level> with a test-local ValueMapper registration parses its keys") {
	Fixture f;
	std::vector<int> levels;
	auto sink = [&levels](auto&, auto&, ast::Node const*, Level value) {
		levels.push_back(static_cast<int>(value));
		return true;
	};

	auto* low = f.ast.create_identifier("low");
	CHECK(dsl::as<Level>.event_sink(f.ctx, f.data, low, sink));
	auto* high = f.ast.create_identifier("high");
	CHECK(dsl::as<Level>.event_sink(f.ctx, f.data, high, sink));

	REQUIRE(levels.size() == 2);
	CHECK(levels[0] == static_cast<int>(Level::low));
	CHECK(levels[1] == static_cast<int>(Level::high));
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("as<T> on a non-flat node (list, null) reports EXPECT_NODE_FLAT_VALUE and never sinks") {
	Fixture f;
	bool sunk = false;
	auto sink = [&sunk](auto&, auto&, ast::Node const*, auto&&...) {
		sunk = true;
		return true;
	};

	auto* list_node = f.ast.create_list({});
	CHECK_FALSE(dsl::as<bool>.event_sink(f.ctx, f.data, list_node, sink));
	CHECK_FALSE(sunk);

	auto* null_node = f.ast.create<ast::NullValue>();
	CHECK_FALSE(dsl::as<fixed_point_t>.event_sink(f.ctx, f.data, null_node, sink));
	CHECK_FALSE(sunk);

	DiagnosticItem const* item = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FLAT_VALUE);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_has(*item, "Expected a flat value"));
	CHECK(count_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FLAT_VALUE) == 2);
}

TEST_CASE("an unparsable flat value under as<bool> propagates EXPECT_VALUE and no sink") {
	Fixture f;
	std::vector<bool> parsed;
	auto sink = [&parsed](auto&, auto&, ast::Node const*, bool value) {
		parsed.push_back(value);
		return true;
	};

	auto* maybe = f.ast.create_identifier("maybe");
	CHECK_FALSE(dsl::as<bool>.event_sink(f.ctx, f.data, maybe, sink));
	CHECK(parsed.empty());

	DiagnosticItem const* item = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::EXPECT_VALUE);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_has(*item, "Expected values:"));
}

TEST_CASE("an unparsable flat value under as<fixed_point_t> propagates TYPE_CONVERSION_FAIL") {
	Fixture f;
	std::vector<std::int64_t> raws;
	auto sink = [&raws](auto&, auto&, ast::Node const*, fixed_point_t value) {
		raws.push_back(value.get_raw_value());
		return true;
	};

	auto* abc = f.ast.create_identifier("abc");
	CHECK_FALSE(dsl::as<fixed_point_t>.event_sink(f.ctx, f.data, abc, sink));
	CHECK(raws.empty());

	DiagnosticItem const* item = primary_with_code(f.ctx.diagnostic, diagnostic::code_type::TYPE_CONVERSION_FAIL);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*item, "Could not convert to type OpenVic::fixed_point_t"));
}

TEST_CASE("expect<\"k\"> = as<bool> composed inside a sink list traverses") {
	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "yes") });

	std::vector<bool> parsed;
	int fired = 0;
	auto rule = dsl::list((dsl::expect<"alpha"> = dsl::as<bool>)).sink(BoolCollector { &parsed, &fired });
	auto ctx = dsl::Traverse(rule)(root);

	CHECK(fired == 1);
	REQUIRE(parsed.size() == 1);
	CHECK(parsed[0]);
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("expect<\"k\"> = as<fixed_point_t> composed inside a sink list traverses") {
	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("alpha", "1.5") });

	std::vector<std::int64_t> raws;
	int fired = 0;
	auto rule = dsl::list((dsl::expect<"alpha"> = dsl::as<fixed_point_t>)).sink(RawnCollector { &raws, &fired });
	auto ctx = dsl::Traverse(rule)(root);

	CHECK(fired == 1);
	REQUIRE(raws.size() == 1);
	CHECK(raws[0] == (3ll << 16) / 2);
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("composed as<bool> under a real parser consumes the prepared parser") {
	TestParser parser { "alpha = yes\n" };
	REQUIRE(parser.parsed());

	std::vector<bool> parsed;
	int fired = 0;
	auto rule = dsl::list((dsl::expect<"alpha"> = dsl::as<bool>)).sink(BoolCollector { &parsed, &fired });
	auto ctx = dsl::Traverse(rule)(*parser.parser(), parser.root());

	CHECK(fired == 1);
	REQUIRE(parsed.size() == 1);
	CHECK(parsed[0]);
	CHECK(collect(ctx.diagnostic).empty());
}

TEST_CASE("as<bool> honours parse()'s false even when a value was set") {
	SetThenFailData data;
	bool sunk = false;
	auto sink = [&sunk](auto&, auto&, ast::Node const*, auto&&...) {
		sunk = true;
		return true;
	};

	Fixture f;
	auto* yes = f.ast.create_identifier("yes");
	CHECK_FALSE(dsl::as<bool>.event_sink(f.ctx, data, yes, sink));
	CHECK_FALSE(sunk);
	CHECK(collect(f.ctx.diagnostic).empty());
}

TEST_CASE("a rule contributing only already-seen parser types still has its side effects applied") {
	Fixture f;
	int calls = 0;
	auto rule = dsl::list((dsl::expect<"alpha"> = RecordingAs { &calls }), (dsl::expect<"beta"> = RecordingAs { &calls }));
	auto parsers = rule.event_generate_parsers(f.ctx);
	CHECK(calls == 2);
	static_assert(std::tuple_size_v<decltype(parsers)> == 1);
}

TEST_CASE("_assign with both sides returning the same parser type compiles and resolves") {
	SameTypeAssignDriver driver;
	TestAst ast;
	ast::AssignStatement* stmt = ast.create_assign("yes", "no");

	auto ctx = dsl::Traverse(driver)(stmt);

	REQUIRE(driver.results.size() == 1);
	CHECK(driver.results[0].first);
	CHECK(!driver.results[0].second);
	CHECK(collect(ctx.diagnostic).empty());
}
