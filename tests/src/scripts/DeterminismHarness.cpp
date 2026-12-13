#include "openvic-simulation/scripts/ConditionScript.hpp"
#include "openvic-simulation/scripts/EffectScript.hpp"
#include "openvic-simulation/scripts/ScriptCodeGenerator.hpp"

#include <filesystem>
#include <string_view>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <dryad/node.hpp>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

#include "openvic-simulation/DefinitionManager.hpp"

using namespace OpenVic;

namespace {
	std::filesystem::path fixture_path(std::string_view name) {
		return std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "scripts" / name;
	}

	ast::NodeCPtr fixture_body(ovdl::v2script::Parser& parser) {
		const ast::FileTree* file_tree = parser.get_file_node();
		if (file_tree == nullptr) {
			return nullptr;
		}
		ast::NodeCPtr result = nullptr;
		for (ast::Statement const* statement : file_tree->statements()) {
			dryad::visit_node(
				statement,
				[&result](ast::AssignStatement const* assign) {
					result = assign->right();
				},
				[](ast::ValueStatement const*) {}
			);
		}
		return result;
	}

	memory::string generate_fixture_condition(DefinitionManager& definition_manager, std::string_view fixture) {
		using enum scope_type_t;

		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_file(fixture_path(fixture));
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = fixture_body(parser);
		REQUIRE(body != nullptr);

		ConditionScript script { COUNTRY, COUNTRY, NO_SCOPE };
		auto expect_script = script.expect_script();
		REQUIRE(expect_script(body));
		REQUIRE(script.parse_script(false, definition_manager));

		ScriptEvaluationContext const context {};
		// Two native evaluations must agree (no float state, no unordered iteration in the walk).
		CHECK(script.evaluate(context) == script.evaluate(context));

		return ScriptCodeGenerator::generate_condition(script.get_condition_root());
	}

	memory::string generate_fixture_effect(DefinitionManager& definition_manager, std::string_view fixture) {
		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_file(fixture_path(fixture));
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = fixture_body(parser);
		REQUIRE(body != nullptr);

		EffectScript script {};
		auto expect_script = script.expect_script();
		REQUIRE(expect_script(body));
		REQUIRE(script.parse_script(false, definition_manager));

		return ScriptCodeGenerator::generate_effect_script(script.get_effect_root());
	}
}

TEST_CASE("Stage X: trigger fixture evaluates natively and generates stably", "[StageX]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));

	const memory::string first = generate_fixture_condition(definition_manager, "triggers.txt");
	const memory::string second = generate_fixture_condition(definition_manager, "triggers.txt");

	CHECK_FALSE(first.empty());
	// Two independent parse+generate runs must be byte-identical (self-diff).
	CHECK(first == second);
	// The fixture exercises groups and scope links, which the generator must not drop.
	CHECK(first.find("OV.scope(\"any_greater_power\"") != memory::string::npos);
	CHECK(first.find("!(OV.c(\"war\", true))") != memory::string::npos);
	CHECK(first.find("OV.c(\"prestige\", OV.fx(1638400))") != memory::string::npos);
}

TEST_CASE("Stage X: effect fixture generates stably", "[StageX]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));
	REQUIRE(definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager));

	const memory::string first = generate_fixture_effect(definition_manager, "effects.txt");
	const memory::string second = generate_fixture_effect(definition_manager, "effects.txt");

	CHECK_FALSE(first.empty());
	CHECK(first == second);
	CHECK(first.find("OV.e(\"set_country_flag\", \"test_flag\")") != memory::string::npos);
	CHECK(first.find("OV.eScope(\"any_owned_province\"") != memory::string::npos);
	CHECK(first.find("\"duration\", 730") != memory::string::npos);
	CHECK(first.find("OV.e(\"set_variable\", \"which\", \"test_variable\", \"value\", 5)") != memory::string::npos);
}

TEST_CASE("Stage X: trace mode does not change evaluation results", "[StageX]") {
	using enum scope_type_t;

	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));

	ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_file(fixture_path("triggers.txt"));
	REQUIRE(parser.simple_parse());
	ast::NodeCPtr const body = fixture_body(parser);
	REQUIRE(body != nullptr);

	ConditionScript script { COUNTRY, COUNTRY, NO_SCOPE };
	auto expect_script = script.expect_script();
	REQUIRE(expect_script(body));
	REQUIRE(script.parse_script(false, definition_manager));

	ScriptEvaluationContext quiet {};
	ScriptEvaluationContext traced {};
	traced.trace = true;
	CHECK(script.evaluate(quiet) == script.evaluate(traced));
}
