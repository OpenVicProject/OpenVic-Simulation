#ifdef OPENVIC_SCRIPTING_QUICKJS

#include "openvic-simulation/scripts/ScriptEngine.hpp"
#include "openvic-simulation/scripts/ConditionScript.hpp"
#include "openvic-simulation/scripts/ScriptCodeGenerator.hpp"
#include "openvic-simulation/scripts/ScriptEvaluationContext.hpp"

#include <string_view>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <dryad/node.hpp>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

#include "openvic-simulation/DefinitionManager.hpp"

using namespace OpenVic;

namespace {
	ast::NodeCPtr engine_body(ovdl::v2script::Parser& parser) {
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

TEST_CASE("JS and native trigger evaluation agree", "[StageC]") {
	using enum scope_type_t;

	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));
	ScriptEngine engine { definition_manager };

	const auto compare = [&definition_manager, &engine](std::string_view text, ScriptEvaluationContext const& context) {
		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(text);
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = engine_body(parser);
		REQUIRE(body != nullptr);

		ConditionScript script { COUNTRY, COUNTRY, NO_SCOPE };
		auto expect_script = script.expect_script();
		REQUIRE(expect_script(body));
		REQUIRE(script.parse_script(false, definition_manager));

		const bool native_result = script.evaluate(context);
		const memory::string js = ScriptCodeGenerator::generate_condition(script.get_condition_root());
		const bool js_result = engine.evaluate_condition(js, context);
		// Determinism: the same generated JS evaluated twice must agree.
		const bool js_result_again = engine.evaluate_condition(js, context);

		CHECK(native_result == js_result);
		CHECK(js_result == js_result_again);
	};

	ScriptEvaluationContext const empty {};
	compare("trigger = { always = yes }", empty);
	compare("trigger = { always = no }", empty);
	compare("trigger = { NOT = { always = yes } }", empty);
	compare("trigger = { OR = { always = no always = yes } }", empty);
	compare("trigger = { is_greater_power = yes }", empty);
	compare("trigger = { war = no }", empty);
	compare("trigger = { civilized = no }", empty);
	compare("trigger = { prestige = 10 }", empty);
	compare("trigger = { num_of_ports = 5 }", empty);
	compare("trigger = { any_greater_power = { war = no } }", empty);
	compare("trigger = { AND = { always = yes war = no } }", empty);

	ScriptEvaluationContext dated {};
	dated.date = Date { 1836, 1, 1 };
	compare("trigger = { year = 1836 }", dated);
	compare("trigger = { year = 1900 }", dated);
	compare("trigger = { month = 1 }", dated);
	compare("trigger = { day = 1 }", dated);
	compare("trigger = { day = 2 }", dated);
	compare("trigger = { always = yes }", dated);
}

#endif
