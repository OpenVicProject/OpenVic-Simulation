#include "openvic-simulation/definition/dataloader/dsl/Traverse.hpp"

#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Key.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

namespace ast = ovdl::v2script::ast;

namespace {
	struct CallLog {
		std::vector<std::string> calls;
	};

	struct RecordingRule {
		CallLog* log;

		std::tuple<> event_generate_parsers(dsl::TraverseContext&) {
			log->calls.emplace_back("generate_parsers");
			return {};
		}

		void event_prepare(dsl::TraverseContext&) {
			log->calls.emplace_back("prepare");
		}

		template<typename TraverseData, typename Node>
		std::true_type event_process(dsl::TraverseContext&, TraverseData&, Node const*) {
			log->calls.emplace_back("process");
			return {};
		}
	};

	struct AlphaRule {
		CallLog* log;

		std::tuple<> event_generate_parsers(dsl::TraverseContext&) {
			return {};
		}

		template<typename TraverseData, typename Node>
		std::true_type event_process(dsl::TraverseContext&, TraverseData&, Node const*) {
			log->calls.emplace_back("alpha");
			return {};
		}
	};

	struct BetaRule {
		CallLog* log;

		std::tuple<> event_generate_parsers(dsl::TraverseContext&) {
			return {};
		}

		template<typename TraverseData, typename Node>
		std::true_type event_process(dsl::TraverseContext&, TraverseData&, Node const*) {
			log->calls.emplace_back("beta");
			return {};
		}
	};

	static_assert(!dsl::Traverse_t<void>::has_tree_rule);
	static_assert(dsl::Traverse_t<AlphaRule>::has_tree_rule);

	struct ParserForObservation {
		bool generated_yes_interned = false;
		bool generated_no_interned = false;
		bool fallback_yes_interned = true;
	};

	struct PreparedParserRule {
		ParserForObservation* obs;

		std::tuple<ValueParser<bool>> event_generate_parsers(dsl::TraverseContext& ctx) {
			ValueParser<bool> prepared {};
			prepared.make_preparation(ctx);
			return std::tuple<ValueParser<bool>> { OV_MOV(prepared) };
		}

		template<typename TraverseData, typename Node>
		std::true_type event_process(dsl::TraverseContext&, TraverseData& data, Node const*) {
			auto generated = data.template parser_for<bool>();
			obs->generated_yes_interned = bool(generated.symbols[0]);
			obs->generated_no_interned = bool(generated.symbols[1]);
			return {};
		}
	};

	struct DefaultParserRule {
		ParserForObservation* obs;

		void event_generate_parsers(dsl::TraverseContext&) {}

		template<typename TraverseData, typename Node>
		std::true_type event_process(dsl::TraverseContext&, TraverseData& data, Node const*) {
			auto fallback = data.template parser_for<bool>();
			obs->fallback_yes_interned = bool(fallback.symbols[0]);
			return {};
		}
	};

	struct KeyStats {
		int statements = 0;
		int matched = 0;
	};

	struct KeyMatchRule {
		KeyStats* stats;
		dsl::_key<"hello", dsl::_kexpect> key;

		void event_generate_parsers(dsl::TraverseContext&) {}

		template<typename TraverseData, typename Node>
		std::true_type event_process(dsl::TraverseContext& ctx, TraverseData& data, Node const* node) {
			key.event_prepare(ctx);
			dsl::visit_list_or_tree(
				ctx, data, node,
				[this](auto& ctx, auto& data, auto const* tree) {
					for (ast::Statement const* statement : tree->statements()) {
						++stats->statements;
						dsl::visit_assign(
							ctx, data, statement,
							[this](auto& ctx, auto& data, auto const* assign) {
								if (key.event_match(ctx, data, assign->left())) {
									++stats->matched;
								}
							},
							[] {}
						);
					}
				},
				[] {}
			);
			return {};
		}
	};

	struct TreeOnlyRule {
		std::tuple<> event_generate_parsers(dsl::TraverseContext&) {
			return {};
		}

		template<typename TraverseData, typename Node>
		std::true_type event_process(dsl::TraverseContext& ctx, TraverseData& data, Node const* node) {
			dsl::visit_list_or_tree(ctx, data, node, [](auto&, auto&, auto const*) {}, [] {});
			return {};
		}
	};

	struct FailingRule {
		std::tuple<> event_generate_parsers(dsl::TraverseContext&) {
			return {};
		}

		template<typename TraverseData, typename Node>
		std::false_type event_process(dsl::TraverseContext& ctx, TraverseData& data, Node const* node) {
			diagnostic::type_conversion_failed(ctx, node, "test_target");
			return {};
		}
	};

}

TEST_CASE("the seed composes exactly one rule; independent traversals run independently") {
	CallLog log;

	auto composed = dsl::Traverse(BetaRule { &log });

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree({ ast.create_assign("hello", "world") });
	composed(root);

	CHECK(log.calls.size() == 1);
	CHECK(log.calls[0] == "beta");

	auto other = dsl::Traverse(AlphaRule { &log });
	other(ast.tree.root());

	CHECK(log.calls.size() == 2);
	CHECK(log.calls[1] == "alpha");
}

TEST_CASE("tree rules run generate_parsers, prepare, and process once each, in order") {
	CallLog log;

	TestAst ast;
	dsl::Traverse(RecordingRule { &log })(ast.create_file_tree({ ast.create_assign("hello", "world") }));

	REQUIRE(log.calls.size() == 3);
	CHECK(log.calls[0] == "generate_parsers");
	CHECK(log.calls[1] == "prepare");
	CHECK(log.calls[2] == "process");
}

TEST_CASE("parser_for returns the prepared generated parser, and an unprepared default when absent") {
	TestParser parser { "yes = thing\nno = other\n" };
	REQUIRE(parser.parsed());

	ParserForObservation obs;
	dsl::Traverse(PreparedParserRule { &obs })(*parser.parser(), parser.root());

	CHECK(obs.generated_yes_interned);
	CHECK(obs.generated_no_interned);

	ParserForObservation obs2;
	dsl::Traverse(DefaultParserRule { &obs2 })(*parser.parser(), parser.root());
	CHECK(!obs2.fallback_yes_interned);
}

TEST_CASE("the parser-less entry matches _key by text comparison") {
	KeyStats stats;

	TestAst ast;
	ast::FileTree* root = ast.create_file_tree(
		{
			ast.create_assign("hello", "world"),
			ast.create_assign("other", "thing"),
		}
	);
	auto ctx = dsl::Traverse(KeyMatchRule { &stats })(root);

	CHECK(stats.statements == 2);
	CHECK(stats.matched == 1);
	CHECK(!ctx.find_intern("hello"));
}

TEST_CASE("the parser-backed entry matches interned _key symbols") {
	TestParser parser { "hello = world\nother = thing\n" };
	REQUIRE(parser.parsed());

	KeyStats stats;
	auto ctx = dsl::Traverse(KeyMatchRule { &stats })(*parser.parser(), parser.root());

	CHECK(stats.statements == 2);
	CHECK(stats.matched == 1);
	CHECK(bool(ctx.find_intern("hello")));

	KeyStats stats2;
	auto ctx2 = dsl::Traverse(KeyMatchRule { &stats2 })(*parser.parser());

	CHECK(stats2.statements == 2);
	CHECK(stats2.matched == 1);
}

TEST_CASE("a tree rule on a non-tree node reports exactly one expectation diagnostic") {
	TestAst ast;

	auto ctx = dsl::Traverse(TreeOnlyRule {})(ast.create_identifier("x"));

	DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::EXPECT_NODE_FILE_TREE_OR_LIST_VALUE);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*item, "Expected a file tree or list value, found identifier value"));

	CHECK(collect(ctx.diagnostic).size() == 1);
}

TEST_CASE("a failing rule reports through the bag; its false return is discarded") {
	TestAst ast;

	auto ctx = dsl::Traverse(FailingRule {})(ast.create_value_statement("bare"));

	DiagnosticItem const* item = primary_with_code(ctx.diagnostic, diagnostic::code_type::TYPE_CONVERSION_FAIL);
	REQUIRE(item != nullptr);
	CHECK(item->level() == DiagnosticLevel::ERROR);
	CHECK(msg_is(*item, "Could not convert to type test_target"));

	CHECK(collect(ctx.diagnostic).size() == 1);
}
