#include "openvic-simulation/scripts/ConditionalWeight.hpp"
#include "openvic-simulation/scripts/ScriptEvaluationContext.hpp"

#include <string_view>
#include <utility>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <dryad/node.hpp>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/misc/Decision.hpp"
#include "openvic-simulation/misc/Event.hpp"

using namespace OpenVic;

namespace {
	ast::NodeCPtr stage_b_body(ovdl::v2script::Parser& parser) {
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

TEST_CASE("ConditionalWeight evaluates factors against conditions", "[StageB]") {
	using enum scope_type_t;

	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));
	ScriptEvaluationContext const context {};

	ConditionalWeightFactorMul factor_mul { COUNTRY, COUNTRY, NO_SCOPE };
	ovdl::v2script::Parser mul_parser = ovdl::v2script::Parser::from_string(
		"weight = { factor = 1.5 modifier = { factor = 2 always = yes } modifier = { factor = 3 always = no } }"
	);
	REQUIRE(mul_parser.simple_parse());
	ast::NodeCPtr mul_body = stage_b_body(mul_parser);
	REQUIRE(mul_body != nullptr);
	auto expect_mul = factor_mul.expect_conditional_weight();
	REQUIRE(expect_mul(mul_body));
	REQUIRE(factor_mul.parse_scripts(definition_manager));
	// 1.5 * 2 (satisfied) * 3 skipped (condition false)
	CHECK(factor_mul.evaluate(context) == fixed_point_t { 3 });

	ConditionalWeightFactorAdd factor_add { COUNTRY, COUNTRY, NO_SCOPE };
	ovdl::v2script::Parser add_parser = ovdl::v2script::Parser::from_string(
		"weight = { factor = 1 modifier = { factor = 2 always = yes } modifier = { factor = 5 always = no } }"
	);
	REQUIRE(add_parser.simple_parse());
	ast::NodeCPtr add_body = stage_b_body(add_parser);
	REQUIRE(add_body != nullptr);
	auto expect_add = factor_add.expect_conditional_weight();
	REQUIRE(expect_add(add_body));
	REQUIRE(factor_add.parse_scripts(definition_manager));
	// 1 + 2 (satisfied), 5 skipped
	CHECK(factor_add.evaluate(context) == fixed_point_t { 3 });
}

TEST_CASE("EventManager queue and tick fires due events once", "[StageB]") {
	using enum scope_type_t;

	EventManager event_manager {};
	EventScheduler event_scheduler {};
	memory::vector<Event::EventOption> options;
	options.emplace_back("ok", EffectScript {}, ConditionalWeightFactorMul { COUNTRY, COUNTRY, NO_SCOPE });
	REQUIRE(event_manager.register_event(
		"1000", "title", "desc", "", Event::event_type_t::COUNTRY, false, false,
		true /* fire_only_once */, false, false, "", "", "", "", false, issue_group_t {},
		ConditionScript { COUNTRY, COUNTRY, NO_SCOPE }, ConditionalWeightTime { COUNTRY, COUNTRY, NO_SCOPE },
		EffectScript {}, std::move(options)
	));

	Event const* const event = event_manager.get_event_by_identifier("1000");
	REQUIRE(event != nullptr);

	ScriptExecutionContext context {};
	context.date = Date { 1836, 1, 10 };

	event_scheduler.queue_event(QueuedEvent { event, {}, Date { 1836, 1, 5 } });
	event_scheduler.queue_event(QueuedEvent { event, {}, Date { 1836, 2, 5 } });
	CHECK(event_scheduler.get_scheduled_event_count() == 2);

	CHECK(event_scheduler.tick_event_queue(context) == 1);
	CHECK(event_scheduler.get_scheduled_event_count() == 1);
	CHECK(event_scheduler.tick_event_queue(context) == 0);

	context.date = Date { 1836, 3, 1 };
	CHECK(event_scheduler.tick_event_queue(context) == 0);
	CHECK(event_scheduler.get_scheduled_event_count() == 0);
}

TEST_CASE("Decision availability evaluates potential, allow and ai_will_do", "[StageB]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));
	REQUIRE(definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager));

	ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(
		"political_decisions = { test_decision = { potential = { always = yes } allow = { always = no } "
		"ai_will_do = { factor = 2 } effect = { set_country_flag = test } } }"
	);
	REQUIRE(parser.simple_parse());
	REQUIRE(definition_manager.get_decision_manager().load_decision_file(parser.get_file_node()));
	REQUIRE(definition_manager.get_decision_manager().parse_scripts(definition_manager));

	Decision const* const decision =
		definition_manager.get_decision_manager().get_decision_by_identifier("test_decision");
	REQUIRE(decision != nullptr);

	ScriptEvaluationContext const context {};
	CHECK(decision->is_potential_satisfied(context));
	CHECK_FALSE(decision->is_allowed(context));
	CHECK(decision->evaluate_ai_will_do(context) == fixed_point_t { 2 });
}
