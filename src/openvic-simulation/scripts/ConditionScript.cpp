#include "ConditionScript.hpp"

#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/scripts/ScriptJsDispatcher.hpp"

using namespace OpenVic;
using namespace OpenVic::NodeTools;

ConditionScript::ConditionScript(
	scope_type_t new_initial_scope, scope_type_t new_this_scope, scope_type_t new_from_scope
) : initial_scope { new_initial_scope }, this_scope { new_this_scope }, from_scope { new_from_scope } {}

bool ConditionScript::_parse_script(std::span<const ast::NodeCPtr> nodes, DefinitionManager const& definition_manager) {
	return definition_manager.get_script_manager().get_condition_manager().expect_condition_script(
		definition_manager,
		initial_scope,
		this_scope,
		from_scope,
		move_variable_callback(condition_root),
		nodes
	);
}

bool ConditionScript::evaluate(ScriptEvaluationContext const& context) const {
	/* Converted PDX -> JS is the primary path; the native IR walk is the fallback for scripts the
	 * frontend could not generate and for builds without QuickJS. */
	if (context.js_dispatcher != nullptr && condition_root.is_valid()) {
		bool result = false;
		if (context.js_dispatcher->evaluate_condition(&condition_root, context, result)) {
			return result;
		}
	}
	return condition_root.evaluate(context);
}

bool ConditionScript::is_empty() const {
	return !condition_root.is_valid();
}
