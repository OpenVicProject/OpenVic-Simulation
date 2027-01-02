#include "openvic-simulation/definition/dataloader/dsl/ValueParser.hpp"

#include <cstdint>
#include <string_view>
#include <type_traits>
#include <vector>

#include <openvic-dataloader/detail/SymbolIntern.hpp>

#include <type_safe/optional_ref.hpp>
#include <type_safe/output_parameter.hpp>

#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Traverse.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

namespace ast = ovdl::v2script::ast;

namespace {
	struct VoidGenRule {
		void event_generate_parsers(dsl::TraverseContext&) {}

		template<typename TraverseData, typename Node>
		std::true_type event_process(dsl::TraverseContext&, TraverseData&, Node const*) {
			return {};
		}
	};

	using StackData = dsl::Traverse_t<VoidGenRule>::TraverseStackData;

	dsl::TraverseContext make_ctx(ovdl::v2script::Parser const* parser) {
		return dsl::TraverseContext { DiagnosticBag { parser } };
	}

	bool has_code(DiagnosticBag const& bag, diagnostic::code_type::code_type_t code) {
		return primary_with_code(bag, code) != nullptr;
	}
}

TEST_CASE("ValueParser<ovdl::symbol<>> always succeeds on flat value nodes") {
	TestAst ast;
	auto ctx = make_ctx(nullptr);
	StackData data;
	ValueParser<ovdl::symbol<>> parser;

	auto* ident = ast.create_identifier("hello");
	ovdl::symbol<> sym;
	CHECK(parser.parse(ctx, data, ident, type_safe::opt_ref(sym)));
	CHECK(sym == ident->value());
	CHECK(sym.view() == "hello");

	auto* str = ast.create_string("world");
	ovdl::symbol<> sym_str;
	CHECK(parser.parse(ctx, data, str, type_safe::opt_ref(sym_str)));
	CHECK(sym_str == str->value());

	auto* list_node = ast.create_list({});
	ovdl::symbol<> sym_list;
	CHECK_FALSE(parser.parse(ctx, data, list_node, type_safe::opt_ref(sym_list)));
	CHECK(!sym_list);

	DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FLAT_VALUE);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(item->message() == "Expected a flat value, found list value");
	CHECK(collect(ctx.diagnostic).size() == 1);
}

TEST_CASE("ValueParser<std::string_view> passes the symbol view through") {
	TestAst ast;
	auto ctx = make_ctx(nullptr);
	StackData data;
	ValueParser<std::string_view> parser;

	auto* ident = ast.create_identifier("hello");
	std::string_view sv;
	CHECK(parser.parse(ctx, data, ident, type_safe::opt_ref(sv)));
	CHECK(sv == "hello");

	auto* str = ast.create_string("some string");
	std::string_view sv_str;
	CHECK(parser.parse(ctx, data, str, type_safe::opt_ref(sv_str)));
	CHECK(sv_str == "some string");

	auto* list_node = ast.create_list({});
	std::string_view sv_list;
	CHECK_FALSE(parser.parse(ctx, data, list_node, type_safe::opt_ref(sv_list)));
	CHECK(sv_list.empty());
	CHECK(has_code(ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FLAT_VALUE));
}
TEST_CASE("ValueParser<fixed_point_t> parses well-formed numbers and rejects garbage") {
	TestAst ast;
	StackData data;

	struct ValidCase {
		std::string_view text;
		std::int64_t raw;
	};
	const ValidCase valid_cases[] = {
		{ "0", 0 },			 { "1", 1ll << 16 },  { "1.5", (3ll << 16) / 2 }, { "-2.25", -(9ll << 16) / 4 },
		{ "3f", 3ll << 16 }, { "3F", 3ll << 16 },
		{ "1.02", 66846 },	  // 1 + 2/100
		{ "-3.5f", -(7ll << 16) / 2 }, { "42", 42ll << 16 },
	};
	for (ValidCase const& valid_case : valid_cases) {
		auto ctx = make_ctx(nullptr);
		auto* ident = ast.create_identifier(valid_case.text);
		fixed_point_t result;
		ValueParser<fixed_point_t> parser;
		const bool parsed = parser.parse(ctx, data, ident, type_safe::opt_ref(result));
		CHECK(parsed);
		CHECK(result.get_raw_value() == valid_case.raw);
		CHECK(collect(ctx.diagnostic).empty());
	}

	const std::string_view invalid_cases[] = { "abc", "", "1..2", "-.5x" };
	for (std::string_view invalid : invalid_cases) {
		auto ctx = make_ctx(nullptr);
		auto* ident = ast.create_identifier(invalid);
		fixed_point_t result;
		ValueParser<fixed_point_t> parser;
		const bool parsed = parser.parse(ctx, data, ident, type_safe::opt_ref(result));
		CHECK_FALSE(parsed);

		DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::TYPE_CONVERSION_FAIL);
		REQUIRE(item != nullptr);
		CHECK(item->level() == DiagnosticLevel::ERROR);
		CHECK(item->message() == "Could not convert to type OpenVic::fixed_point_t");
		CHECK(collect(ctx.diagnostic).size() == 1);
	}
}

TEST_CASE("ValueParser<fixed_point_t> truncates excessive-precision fractions deterministically") {
	TestAst ast;
	StackData data;

	struct TruncCase {
		std::string_view text;
		std::int64_t raw;
	};
	const TruncCase trunc_cases[] = {
		{ "1.00000000000000005", 1ll << 16 },
		{ "1.99999999999999999", (1ll << 16) + 65535 },
	};
	for (TruncCase const& trunc_case : trunc_cases) {
		auto ctx = make_ctx(nullptr);
		auto* ident = ast.create_identifier(trunc_case.text);
		fixed_point_t result;
		ValueParser<fixed_point_t> parser;
		CHECK(parser.parse(ctx, data, ident, type_safe::opt_ref(result)));
		CHECK(result.get_raw_value() == trunc_case.raw);
		CHECK(collect(ctx.diagnostic).empty());
	}
}

TEST_CASE("ValueParser<bool> accepts only yes/no, parser-less") {
	TestAst ast;
	StackData data;

	struct BoolCase {
		std::string_view text;
		bool value;
	};
	for (BoolCase const& bool_case : { BoolCase { "yes", true }, BoolCase { "no", false } }) {
		auto ctx = make_ctx(nullptr);
		auto* ident = ast.create_identifier(bool_case.text);
		bool result = !bool_case.value;
		CHECK(ValueParser<bool> {}.parse(ctx, data, ident, type_safe::opt_ref(result)));
		CHECK(result == bool_case.value);
		CHECK(collect(ctx.diagnostic).empty());
	}

	for (std::string_view text : { "true", "1", "TRUE" }) {
		auto ctx = make_ctx(nullptr);
		auto* ident = ast.create_identifier(text);
		bool result = false;
		CHECK_FALSE(ValueParser<bool> {}.parse(ctx, data, ident, type_safe::opt_ref(result)));

		DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_VALUE);
		REQUIRE(item != nullptr);
		CHECK(item->level() == DiagnosticLevel::ERROR);
		CHECK(item->message().find("Expected values:") != std::string_view::npos);
		CHECK(item->message().find("yes") != std::string_view::npos);
		CHECK(item->message().find("no") != std::string_view::npos);
		CHECK(collect(ctx.diagnostic).size() == 1);
	}
}

TEST_CASE("ValueMapper matches interned symbols when a parser is present") {
	TestParser parser { "yes = thing\nno = other\n" };
	REQUIRE(parser.parsed());

	auto ctx = make_ctx(parser.parser());
	StackData data;
	ValueParser<bool> mapper;
	mapper.make_preparation(ctx);
	CHECK(bool(mapper.symbols[0]));
	CHECK(bool(mapper.symbols[1]));

	auto flat_value_of = [](ast::Statement const* statement) -> ast::FlatValue const* {
		const auto* assign = dryad::node_try_cast<ast::AssignStatement>(statement);
		return assign == nullptr ? nullptr : dryad::node_try_cast<ast::FlatValue>(assign->left());
	};

	ast::Node const* yes_node = nullptr;
	ast::Node const* no_node = nullptr;
	for (ast::Statement const* statement : parser.root()->statements()) {
		auto const* fv = flat_value_of(statement);
		REQUIRE(fv != nullptr);
		if (fv->value().view() == "yes") {
			yes_node = fv;
		} else if (fv->value().view() == "no") {
			no_node = fv;
		}
	}
	REQUIRE(yes_node != nullptr);
	REQUIRE(no_node != nullptr);

	bool result = false;
	CHECK(mapper.parse(ctx, data, yes_node, type_safe::opt_ref(result)));
	CHECK(result);
	CHECK(mapper.parse(ctx, data, no_node, type_safe::opt_ref(result)));
	CHECK(!result);

	TestParser parser2 { "maybe = thing\n" };
	REQUIRE(parser2.parsed());
	auto ctx2 = make_ctx(parser2.parser());
	StackData data2;
	ValueParser<bool> mapper2;
	mapper2.make_preparation(ctx2);
	const ast::AssignStatement* maybe_assign = nullptr;
	for (ast::Statement const* statement : parser2.root()->statements()) {
		maybe_assign = dryad::node_try_cast<ast::AssignStatement>(statement);
		if (maybe_assign != nullptr) {
			break;
		}
	}
	REQUIRE(maybe_assign != nullptr);
	bool result2 = true;
	CHECK_FALSE(mapper2.parse(ctx2, data2, maybe_assign->left(), type_safe::opt_ref(result2)));
	CHECK(result2);
	CHECK(has_code(ctx2.diagnostic, diagnostic::code_type::EXPECT_VALUE));
}

namespace {
	using DupMapper = ValueMapper<int, KV<"dup", 1>, KV<"dup", 2>, KV<"other", 3>>;

	struct TrivialValue {
		int payload;
	};

	struct Tracked {
		int payload = 0;
		static inline int destruction_count = 0;
		~Tracked() {
			++destruction_count;
		}
	};
}

namespace OpenVic::dataloader {
	template<>
	struct ValueParser<TrivialValue> {
		template<typename TraverseData, typename Node>
		bool parse(
			dsl::TraverseContext& ctx, TraverseData& data, Node const* value, type_safe::optional_ref<TrivialValue> in_out
		) const {
			return dsl::visit_flat(
				ctx, data, value, [this, in_out](dsl::TraverseContext& ctx, TraverseData& data, ast::FlatValue const* fv) {
					in_out.value() = TrivialValue { static_cast<int>(fv->value().view().size()) };
					return true;
				}
			);
		}
	};

	template<>
	struct ValueParser<Tracked> {
		template<typename TraverseData, typename Node>
		bool
		parse(dsl::TraverseContext& ctx, TraverseData& data, Node const* value, type_safe::optional_ref<Tracked> in_out) const {
			return dsl::visit_flat(
				ctx, data, value, [this, in_out](dsl::TraverseContext& ctx, TraverseData& data, ast::FlatValue const* fv) {
					in_out.value() = Tracked { static_cast<int>(fv->value().view().size()) };
					return true;
				}
			);
		}
	};
}

TEST_CASE("ValueMapper first-match-wins, no-match reports EXPECT_VALUE (parser-less)") {
	TestAst ast;
	auto ctx = make_ctx(nullptr);
	StackData data;
	DupMapper mapper;

	auto* dup = ast.create_identifier("dup");
	int result = 0;
	CHECK(mapper.parse(ctx, data, dup, type_safe::opt_ref(result)));
	CHECK(result == 1);

	auto* other = ast.create_identifier("other");
	CHECK(mapper.parse(ctx, data, other, type_safe::opt_ref(result)));
	CHECK(result == 3);

	auto* missing = ast.create_identifier("nope");
	int untouched = -1;
	CHECK_FALSE(mapper.parse(ctx, data, missing, type_safe::opt_ref(untouched)));
	CHECK(untouched == -1);
	DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_VALUE);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(item->message().find("Expected values:") != std::string_view::npos);
	CHECK(collect(ctx.diagnostic).size() == 1);
}

TEST_CASE("output_parameter storage and deferred_construction paths") {
	TestAst ast;
	StackData data;

	static_assert(std::is_trivially_default_constructible_v<TrivialValue>);
	static_assert(std::is_trivially_destructible_v<TrivialValue>);
	static_assert(!std::is_trivially_default_constructible_v<fixed_point_t>);
	static_assert(!std::is_trivially_destructible_v<Tracked>);

	{
		auto ctx = make_ctx(nullptr);
		ValueParser<type_safe::output_parameter<TrivialValue>> parser{};
		auto* ident = ast.create_identifier("abc");
		type_safe::deferred_construction<TrivialValue> value;
		CHECK(parser.parse(ctx, data, ident, type_safe::out(value)));
		CHECK(value.has_value());
		CHECK(value.value().payload == 3);
		CHECK(collect(ctx.diagnostic).empty());
	}

	{
		auto ctx = make_ctx(nullptr);
		ValueParser<type_safe::output_parameter<fixed_point_t>> parser{};
		auto* ident = ast.create_identifier("abc");
		type_safe::deferred_construction<fixed_point_t> value;
		CHECK_FALSE(parser.parse(ctx, data, ident, type_safe::out(value)));
		CHECK_FALSE(value.has_value());
		CHECK(has_code(ctx.diagnostic, diagnostic::code_type::TYPE_CONVERSION_FAIL));
	}

	{
		auto ctx = make_ctx(nullptr);
		ValueParser<type_safe::output_parameter<Tracked>> parser{};
		auto* ident = ast.create_identifier("abcd");
		Tracked::destruction_count = 0;
		type_safe::deferred_construction<Tracked> value;
		CHECK(parser.parse(ctx, data, ident, type_safe::out(value)));
		CHECK(Tracked::destruction_count == 2);
		CHECK(value.has_value());
		CHECK(value.value().payload == 4);
	}
}
