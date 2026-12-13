#include "openvic-simulation/scripts/Effect.hpp"
#include "openvic-simulation/scripts/EffectScript.hpp"

#include <string_view>
#include <variant>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <dryad/node.hpp>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

#include "openvic-simulation/DefinitionManager.hpp"

using namespace OpenVic;

namespace {
	ast::NodeCPtr effect_body_node(ovdl::v2script::Parser& parser) {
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

	EffectScript parse_effect(DefinitionManager& definition_manager, std::string_view text) {
		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(text);
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = effect_body_node(parser);
		REQUIRE(body != nullptr);

		EffectScript script {};
		auto expect_script = script.expect_script();
		REQUIRE(expect_script(body));
		REQUIRE(script.parse_script(false, definition_manager));
		return script;
	}
}

TEST_CASE("EffectScript parses effect text into an effect IR", "[EffectEvaluation]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager));

	EffectScript const script = parse_effect(
		definition_manager,
		"effect = { set_country_flag = test_flag add_country_modifier = { name = test_mod duration = 30 } }"
	);

	memory::vector<EffectNode> const& root = script.get_effect_root();
	REQUIRE(root.size() == 2);

	REQUIRE(root[0].get_effect() != nullptr);
	CHECK(root[0].get_effect()->get_identifier() == "set_country_flag");
	CHECK(root[0].has_value_set());

	REQUIRE(root[1].get_effect() != nullptr);
	CHECK(root[1].get_effect()->get_identifier() == "add_country_modifier");
	REQUIRE(root[1].get_entries().size() == 2);
	CHECK(root[1].get_entries()[0].first == "name");
	CHECK(root[1].get_entries()[0].second.get_effect() == nullptr);
	REQUIRE(root[1].get_entries()[0].second.has_value_set());
	CHECK(std::get<EffectNode::string_t>(root[1].get_entries()[0].second.get_value()) == "test_mod");
	CHECK(root[1].get_entries()[1].first == "duration");
}

TEST_CASE("EffectScript parses nested scope effects and limit blocks", "[EffectEvaluation]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));
	REQUIRE(definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager));

	EffectScript const script = parse_effect(
		definition_manager,
		"effect = { any_pop = { limit = { always = yes } set_province_flag = test_flag } }"
	);

	memory::vector<EffectNode> const& root = script.get_effect_root();
	REQUIRE(root.size() == 1);
	REQUIRE(root[0].get_effect() != nullptr);
	CHECK(root[0].get_effect()->get_identifier() == "any_pop");
	CHECK(root[0].has_condition_limit_set());
	REQUIRE(root[0].get_entries().size() == 1);
	REQUIRE(root[0].get_entries()[0].second.get_effect() != nullptr);
	CHECK(root[0].get_entries()[0].second.get_effect()->get_identifier() == "set_province_flag");
}

TEST_CASE("EffectScript treats unknown keys inside effect bodies as parameters", "[EffectEvaluation]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager));

	EffectScript const script = parse_effect(
		definition_manager, "effect = { add_country_modifier = { not_an_effect = 5 } }"
	);

	memory::vector<EffectNode> const& root = script.get_effect_root();
	REQUIRE(root.size() == 1);
	REQUIRE(root[0].get_entries().size() == 1);
	CHECK(root[0].get_entries()[0].second.get_effect() == nullptr);
	CHECK(root[0].get_entries()[0].second.has_value_set());
	CHECK(std::get<EffectNode::integer_t>(root[0].get_entries()[0].second.get_value()) == 5);
}
