#include "openvic-simulation/scripts/Condition.hpp"
#include "openvic-simulation/scripts/ConditionScript.hpp"
#include "openvic-simulation/scripts/ScriptEvaluationContext.hpp"

#include "ConditionNodeTestAccess.hpp"

#include <string_view>
#include <utility>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <dryad/node.hpp>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_reporter.hpp>
#include <snitch/snitch_macros_test_case.hpp>

#include "openvic-simulation/DefinitionManager.hpp"

using namespace OpenVic;

namespace {
	bool evaluator_true(ConditionNode const&, ScriptEvaluationContext const&) {
		return true;
	}

	bool evaluator_false(ConditionNode const&, ScriptEvaluationContext const&) {
		return false;
	}

	using enum value_type_t;
	using enum scope_type_t;
	using enum identifier_type_t;

	constexpr condition_evaluator_t TRUE_EVALUATOR = evaluator_true;
	constexpr condition_evaluator_t FALSE_EVALUATOR = evaluator_false;

	Condition true_condition {
		"test_true", BOOLEAN, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER, TRUE_EVALUATOR
	};
	Condition false_condition {
		"test_false", BOOLEAN, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER, FALSE_EVALUATOR
	};
	Condition unevaluated_condition { "test_unevaluated", BOOLEAN, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER };
	Condition not_condition { "NOT", GROUP, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER };
	Condition or_condition { "OR", GROUP, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER };
	Condition and_condition { "AND", GROUP, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER };
	Condition from_condition { "FROM", GROUP, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER };
	Condition war_condition {
		"war", BOOLEAN, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER,
		resolve_condition_evaluator("war", NO_IDENTIFIER)
	};
	Condition always_condition {
		"always", BOOLEAN, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER,
		resolve_condition_evaluator("always", NO_IDENTIFIER)
	};
	Condition year_condition {
		"year", INTEGER, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER,
		resolve_condition_evaluator("year", NO_IDENTIFIER)
	};
	Condition month_condition {
		"month", INTEGER, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER,
		resolve_condition_evaluator("month", NO_IDENTIFIER)
	};
	Condition any_state_condition { "any_state", GROUP, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER };
	Condition capital_scope_condition { "capital_scope", GROUP, COUNTRY, NO_SCOPE, NO_IDENTIFIER, NO_IDENTIFIER };

	ConditionNode boolean_node(Condition const* condition, bool value, bool valid = true) {
		return ConditionNodeTestAccess::make(condition, ConditionNode::value_t { value }, valid);
	}

	ConditionNode integer_node(Condition const* condition, ConditionNode::integer_t value) {
		return ConditionNodeTestAccess::make(condition, ConditionNode::value_t { value }, true);
	}
}

TEST_CASE("ConditionNode evaluate NOT negates child results", "[ConditionEvaluation]") {
	ScriptEvaluationContext const context {};

	ConditionNode const not_true { ConditionNodeTestAccess::make_list(
		&not_condition, { boolean_node(&true_condition, true) }
	) };
	CHECK_FALSE(not_true.evaluate(context));

	ConditionNode const not_false { ConditionNodeTestAccess::make_list(
		&not_condition, { boolean_node(&false_condition, true) }
	) };
	CHECK(not_false.evaluate(context));
}

TEST_CASE("ConditionNode evaluate OR is true when any child is true", "[ConditionEvaluation]") {
	ScriptEvaluationContext const context {};

	ConditionNode const or_false_true { ConditionNodeTestAccess::make_list(
		&or_condition, { boolean_node(&false_condition, true), boolean_node(&true_condition, true) }
	) };
	CHECK(or_false_true.evaluate(context));

	ConditionNode const or_false_false { ConditionNodeTestAccess::make_list(
		&or_condition, { boolean_node(&false_condition, true), boolean_node(&false_condition, true) }
	) };
	CHECK_FALSE(or_false_false.evaluate(context));
}

TEST_CASE("ConditionNode evaluate AND is true only when every child is true", "[ConditionEvaluation]") {
	ScriptEvaluationContext const context {};

	ConditionNode const and_true_true { ConditionNodeTestAccess::make_list(
		&and_condition, { boolean_node(&true_condition, true), boolean_node(&true_condition, true) }
	) };
	CHECK(and_true_true.evaluate(context));

	ConditionNode const and_true_false { ConditionNodeTestAccess::make_list(
		&and_condition, { boolean_node(&true_condition, true), boolean_node(&false_condition, true) }
	) };
	CHECK_FALSE(and_true_false.evaluate(context));
}

TEST_CASE("ConditionNode evaluate invalid nodes and unevaluated conditions are false", "[ConditionEvaluation]") {
	ScriptEvaluationContext const context {};

	ConditionNode const invalid_node = boolean_node(&true_condition, true, false);
	CHECK_FALSE(invalid_node.evaluate(context));

	ConditionNode const unevaluated_node = boolean_node(&unevaluated_condition, true);
	CHECK_FALSE(unevaluated_node.evaluate(context));
}

TEST_CASE("ConditionNode evaluate FROM group evaluates children in swapped scope", "[ConditionEvaluation]") {
	ScriptEvaluationContext const context {};

	ConditionNode const from_true { ConditionNodeTestAccess::make_list(
		&from_condition, { boolean_node(&true_condition, true) }
	) };
	CHECK(from_true.evaluate(context));
}

TEST_CASE("ConditionNode evaluate country conditions without a country are false", "[ConditionEvaluation]") {
	ScriptEvaluationContext const context {};

	ConditionNode const war_node = boolean_node(&war_condition, true);
	CHECK_FALSE(war_node.evaluate(context));
}

TEST_CASE("ConditionNode evaluate always condition", "[ConditionEvaluation]") {
	ScriptEvaluationContext const context {};

	ConditionNode const always_true = boolean_node(&always_condition, true);
	CHECK(always_true.evaluate(context));

	ConditionNode const always_false = boolean_node(&always_condition, false);
	CHECK_FALSE(always_false.evaluate(context));
}

TEST_CASE("ConditionNode evaluate date conditions against the context date", "[ConditionEvaluation]") {
	ScriptEvaluationContext context {};
	context.date = Date { 1880, 6, 15 };

	ConditionNode const year_1880 = integer_node(&year_condition, 1880);
	CHECK(year_1880.evaluate(context));

	ConditionNode const year_1881 = integer_node(&year_condition, 1881);
	CHECK_FALSE(year_1881.evaluate(context));

	ConditionNode const month_6 = integer_node(&month_condition, 6);
	CHECK(month_6.evaluate(context));

	ConditionNode const month_7 = integer_node(&month_condition, 7);
	CHECK_FALSE(month_7.evaluate(context));
}

TEST_CASE("ConditionNode evaluate scope links without instances are false", "[ConditionEvaluation]") {
	ScriptEvaluationContext const context {};

	ConditionNode const any_state_node = ConditionNodeTestAccess::make_list(
		&any_state_condition, { boolean_node(&true_condition, true) }
	);
	CHECK_FALSE(any_state_node.evaluate(context));

	ConditionNode const capital_scope_node = ConditionNodeTestAccess::make_list(
		&capital_scope_condition, { boolean_node(&true_condition, true) }
	);
	CHECK_FALSE(capital_scope_node.evaluate(context));
}

TEST_CASE("ConditionScript evaluate of an unparsed script is false", "[ConditionEvaluation]") {
	using enum scope_type_t;

	ConditionScript const script { COUNTRY, COUNTRY, NO_SCOPE };
	ScriptEvaluationContext const context {};
	CHECK_FALSE(script.evaluate(context));
}

namespace {
	/* Parses `key = { ... }` text and returns the right-hand list value. */
	ast::NodeCPtr first_assignment_value(ovdl::v2script::Parser& parser) {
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

TEST_CASE("ConditionScript parses and evaluates script text", "[ConditionEvaluation]") {
	using enum scope_type_t;

	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));

	const auto evaluate_text = [&definition_manager](std::string_view text) -> bool {
		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(text);
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = first_assignment_value(parser);
		REQUIRE(body != nullptr);

		ConditionScript script { COUNTRY, COUNTRY, NO_SCOPE };
		auto expect_script = script.expect_script();
		REQUIRE(expect_script(body));
		REQUIRE(script.parse_script(false, definition_manager));

		ScriptEvaluationContext const context {};
		return script.evaluate(context);
	};

	CHECK(evaluate_text("trigger = { always = yes }"));
	CHECK_FALSE(evaluate_text("trigger = { always = no }"));
	CHECK(evaluate_text("trigger = { NOT = { always = no } }"));
	CHECK_FALSE(evaluate_text("trigger = { OR = { always = no always = no } }"));
	CHECK(evaluate_text("trigger = { OR = { always = no always = yes } }"));
	CHECK(evaluate_text("trigger = { year = 0 }"));
	CHECK_FALSE(evaluate_text("trigger = { year = 1400 }"));
}
