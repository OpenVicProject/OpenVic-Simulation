#include "openvic-simulation/scripts/ScriptCodeGenerator.hpp"
#include "openvic-simulation/scripts/ConditionScript.hpp"
#include "openvic-simulation/scripts/EffectScript.hpp"

#include <string_view>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <dryad/node.hpp>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

#include "openvic-simulation/DefinitionManager.hpp"

using namespace OpenVic;

namespace {
	ast::NodeCPtr stage_c_body(ovdl::v2script::Parser& parser) {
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
}

TEST_CASE("ScriptCodeGenerator emits condition expressions", "[StageC]") {
	using enum scope_type_t;

	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));

	const auto generate = [&definition_manager](std::string_view text) -> memory::string {
		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(text);
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = stage_c_body(parser);
		REQUIRE(body != nullptr);

		ConditionScript script { COUNTRY, COUNTRY, NO_SCOPE };
		auto expect_script = script.expect_script();
		REQUIRE(expect_script(body));
		REQUIRE(script.parse_script(false, definition_manager));
		return ScriptCodeGenerator::generate_condition(script.get_condition_root());
	};

	CHECK(generate("trigger = { war = no }") == "(OV.c(\"war\", false))");
	CHECK(generate("trigger = { year = 1880 }") == "(OV.c(\"year\", 1880))");
	CHECK(generate("trigger = { NOT = { war = no } }") == "(!(OV.c(\"war\", false)))");
	CHECK(
		generate("trigger = { OR = { war = no civilized = yes } }")
		== "((OV.c(\"war\", false) || OV.c(\"civilized\", true)))"
	);
	CHECK(
		generate("trigger = { any_greater_power = { war = no } }")
		== "(OV.scope(\"any_greater_power\", (scope) => OV.c(\"war\", false)))"
	);
	CHECK(generate("trigger = { government = democracy }") == "(OV.c(\"government\", \"democracy\"))");
	CHECK(generate("trigger = { prestige = 10 }") == "(OV.c(\"prestige\", OV.fx(655360)))");
}

TEST_CASE("ScriptCodeGenerator emits effect statements", "[StageC]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));
	REQUIRE(definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager));

	ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(
		"effect = { set_country_flag = test_flag add_country_modifier = { name = x duration = 30 } "
		"hidden_effect = { set_global_flag = y } }"
	);
	REQUIRE(parser.simple_parse());
	ast::NodeCPtr const body = stage_c_body(parser);
	REQUIRE(body != nullptr);

	EffectScript script {};
	auto expect_script = script.expect_script();
	REQUIRE(expect_script(body));
	REQUIRE(script.parse_script(false, definition_manager));

	CHECK(
		ScriptCodeGenerator::generate_effect_script(script.get_effect_root())
		== "OV.e(\"set_country_flag\", \"test_flag\");\n"
		   "OV.e(\"add_country_modifier\", \"name\", \"x\", \"duration\", 30);\n"
		   "OV.e(\"set_global_flag\", \"y\");\n"
	);
}

TEST_CASE("ScriptCodeGenerator emits scope effects with limit guards", "[StageC]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));
	REQUIRE(definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager));

	ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(
		"effect = { any_pop = { limit = { always = yes } set_province_flag = z } }"
	);
	REQUIRE(parser.simple_parse());
	ast::NodeCPtr const body = stage_c_body(parser);
	REQUIRE(body != nullptr);

	EffectScript script {};
	auto expect_script = script.expect_script();
	REQUIRE(expect_script(body));
	REQUIRE(script.parse_script(false, definition_manager));

	CHECK(
		ScriptCodeGenerator::generate_effect_script(script.get_effect_root())
		== "OV.eScope(\"any_pop\", (scope) => {\n"
		   "  if ((OV.c(\"always\", true))) {\n"
		   "  OV.e(\"set_province_flag\", \"z\");\n"
		   "  }\n"
		   "});\n"
	);
}
