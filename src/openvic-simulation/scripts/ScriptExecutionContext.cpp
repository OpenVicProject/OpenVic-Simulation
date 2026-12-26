#include "ScriptExecutionContext.hpp"

#include "openvic-simulation/country/CountryInstance.hpp"
#include "openvic-simulation/map/ProvinceInstance.hpp"
#include "openvic-simulation/map/State.hpp"
#include "openvic-simulation/population/Pop.hpp"

using namespace OpenVic;

ScriptEvaluationContext ScriptExecutionContext::as_evaluation_context() const {
	ScriptEvaluationContext context {};
	context.date = date;
	context.definition_manager = definition_manager;
	context.instance_manager = instance_manager;
	context.random_engine = random_engine;
	context.js_dispatcher = js_dispatcher;

	const auto to_const_scope = [](script_scope_value_t const& value) {
		ScriptEvaluationContext::scope_value_t result {};
		std::visit(
			[&result](auto* pointer) {
				using pointer_t = std::remove_pointer_t<std::decay_t<decltype(pointer)>>;
				result = static_cast<pointer_t const*>(pointer);
			},
			value
		);
		return result;
	};

	context.this_scope = to_const_scope(this_scope);
	context.from_scope = to_const_scope(from_scope);
	context.event_targets = event_targets.get();
	return context;
}
