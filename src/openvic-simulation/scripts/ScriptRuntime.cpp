#include "ScriptRuntime.hpp"

#include <cstdlib>

#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/InstanceManager.hpp"
#include "openvic-simulation/country/CountryInstance.hpp"
#include "openvic-simulation/country/CountryInstanceManager.hpp"
#include "openvic-simulation/misc/Event.hpp"
#include "openvic-simulation/utility/Logger.hpp"
#ifdef OPENVIC_SCRIPTING_QUICKJS
#include "openvic-simulation/scripts/ScriptEngine.hpp"
#endif

using namespace OpenVic;

namespace {
#ifdef OPENVIC_SCRIPTING_QUICKJS
	/* Escape hatch for the performance comparison and for field diagnostics: OPENVIC_JS_DISPATCH=0
	 * keeps the converted scripts loaded (so the debugger still lists them) but runs the native
	 * interpreter, exactly like a build without QuickJS. */
	bool is_js_dispatch_disabled() {
		char const* const value = std::getenv("OPENVIC_JS_DISPATCH");
		return value != nullptr && value[0] == '0';
	}
#endif
}

ScriptRuntime::ScriptRuntime(
	InstanceManager& new_instance_manager, DefinitionManager const& new_definition_manager, std::uint64_t seed
)
	: instance_manager { new_instance_manager },
	  definition_manager { new_definition_manager },
	  random_engine { seed } {
#ifdef OPENVIC_SCRIPTING_QUICKJS
	/* Convert and compile every decision/event script once per session; the dispatcher then routes each
	 * trigger/effect evaluation through them. */
	script_engine = std::make_unique<ScriptEngine>(new_definition_manager);
	if (!script_engine->register_definition_scripts()) {
		spdlog::warn_s("JS frontend: script generation failed; gameplay falls back to the native interpreter");
	} else if (!is_js_dispatch_disabled()) {
		js_dispatcher = script_engine->get_js_dispatcher();
	}
#endif
}

ScriptRuntime::~ScriptRuntime() = default;

#ifdef OPENVIC_SCRIPTING_QUICKJS_CDP
bool ScriptRuntime::start_debug_server(std::uint16_t port) {
	if (script_engine == nullptr) {
		script_engine = std::make_unique<ScriptEngine>(definition_manager);
	}
	const bool started = script_engine->start_debug_server(port);
	if (started && js_dispatcher == nullptr && !is_js_dispatch_disabled()) {
		js_dispatcher = script_engine->get_js_dispatcher();
	}
	return started;
}

void ScriptRuntime::stop_debug_server() {
	if (script_engine != nullptr) {
		script_engine->stop_debug_server();
	}
}

bool ScriptRuntime::is_debug_server_running() const {
	return script_engine != nullptr && script_engine->is_debug_server_running();
}

std::uint16_t ScriptRuntime::get_debug_server_port() const {
	return script_engine != nullptr ? script_engine->get_debug_server_port() : 0;
}
#endif

ScriptEvaluationContext ScriptRuntime::make_evaluation_context(script_scope_value_t scope, Date date) {
	ScriptEvaluationContext context {};
	context.date = date;
	context.definition_manager = &definition_manager;
	context.instance_manager = &instance_manager;
	context.random_engine = &random_engine;
#ifdef OPENVIC_SCRIPTING_QUICKJS
	context.js_dispatcher = js_dispatcher;
#endif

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

	context.this_scope = to_const_scope(scope);
	return context;
}

ScriptExecutionContext ScriptRuntime::make_execution_context(script_scope_value_t scope, Date date) {
	ScriptExecutionContext context {};
	context.date = date;
	context.definition_manager = &definition_manager;
	context.instance_manager = &instance_manager;
	context.random_engine = &random_engine;
#ifdef OPENVIC_SCRIPTING_QUICKJS
	context.js_dispatcher = js_dispatcher;
#endif
	context.this_scope = scope;
	return context;
}

script_random_engine_t& ScriptRuntime::get_random_engine() {
	return random_engine;
}

script_random_engine_t const& ScriptRuntime::get_random_engine() const {
	return random_engine;
}

void ScriptRuntime::queue_on_action_event(std::string_view identifier, script_scope_value_t scope, Date date) {
	EventManager const& event_manager = definition_manager.get_event_manager();
	OnAction const* const on_action = event_manager.get_on_action_by_identifier(identifier);
	if (on_action == nullptr || on_action->get_weighted_events().empty()) {
		return;
	}
	Event const* const event = event_scheduler.pick_on_action_event(*on_action, random_engine);
	if (event != nullptr) {
		event_scheduler.queue_event(QueuedEvent { event, scope, date });
	}
}

void ScriptRuntime::tick(Date date) {
	EventManager const& event_manager = definition_manager.get_event_manager();

	/* Fire anything already due (option selection is UI/AI, so only immediate effects run). */
	ScriptExecutionContext base_context = make_execution_context({}, date);
	event_scheduler.tick_event_queue(base_context);

	const bool is_month_start = date.is_month_start();
	const bool is_quarter_start = is_month_start && (date.get_month() - 1) % 3 == 0;
	const bool is_year_start = date.get_month() == 1 && date.get_day() == 1;

	for (CountryInstance& country : instance_manager.get_country_instance_manager().get_country_instances()) {
		script_scope_value_t const scope = static_cast<CountryInstance*>(&country);

		queue_on_action_event("on_daily_pulse", scope, date);

		if (is_month_start) {
			queue_on_action_event("on_monthly_pulse", scope, date);

			/* Mean-time-to-happen random event rolls (monthly, see the header note). */
			ScriptExecutionContext country_context = make_execution_context(scope, date);
			for (Event const& event : event_manager.get_events()) {
				if (event.is_triggered_only || event.get_mean_time_to_happen().get_base() <= fixed_point_t { 0 }) {
					continue;
				}
				event_scheduler.roll_mtth_event(event, country_context);
			}
		}
		if (is_quarter_start) {
			queue_on_action_event("on_quarterly_pulse", scope, date);
		}
		if (is_year_start) {
			queue_on_action_event("on_yearly_pulse", scope, date);
		}
	}
}

