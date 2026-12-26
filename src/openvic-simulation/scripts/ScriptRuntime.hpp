#pragma once

#include <cstdint>
#include <memory>
#include <string_view>

#include "openvic-simulation/core/memory/String.hpp"
#include "openvic-simulation/core/object/Date.hpp"
#include "openvic-simulation/misc/Event.hpp"
#include "openvic-simulation/scripts/ScriptExecutionContext.hpp"

namespace OpenVic {
	struct DefinitionManager;
	struct InstanceManager;
#ifdef OPENVIC_SCRIPTING_QUICKJS
	struct ScriptEngine;
	struct ScriptJsDispatcher;
#endif

	/* Runtime driver for the script system: owns the deterministic engine used by random_* scope
	 * links/effects, runs the converted PDX -> JS frontend and advances the event scheduler from the
	 * simulation tick. */
	struct ScriptRuntime {
	private:
		InstanceManager& instance_manager;
		DefinitionManager const& definition_manager;
		script_random_engine_t random_engine;
		/* Per-session scheduling state (queued events, fire_only_once bookkeeping); the immutable
		 * EventManager in DefinitionManager holds no runtime state. */
		EventScheduler PROPERTY_REF(event_scheduler);
#ifdef OPENVIC_SCRIPTING_QUICKJS
		/* The JS frontend: every decision/event script is converted and compiled once per session and
		 * the dispatcher routes each trigger/effect evaluation through it. The native interpreter stays
		 * the fallback (builds without QuickJS, OPENVIC_JS_DISPATCH=0, or a script without generated
		 * JS). Nothing here touches the gameplay RNG, so determinism is unaffected. */
		std::unique_ptr<ScriptEngine> script_engine;
		ScriptJsDispatcher* js_dispatcher = nullptr;
#endif

		void queue_on_action_event(std::string_view identifier, script_scope_value_t scope, Date date);

	public:
		explicit ScriptRuntime(
			InstanceManager& new_instance_manager, DefinitionManager const& new_definition_manager,
			std::uint64_t seed = 0x9E3779B97F4A7C15ULL
		);
		/* Out-of-line so the forward-declared engine's unique_ptr is destroyed in a translation unit
		 * where its complete type is visible. */
		~ScriptRuntime();

		[[nodiscard]] ScriptEvaluationContext make_evaluation_context(
			script_scope_value_t scope, Date date
		);
		[[nodiscard]] ScriptExecutionContext make_execution_context(script_scope_value_t scope, Date date);

		/* Daily script pass, called from InstanceManager::tick():
		 *  - fires due queued events (immediate effects only; option selection is UI/AI)
		 *  - per country: on_daily_pulse always, on_monthly_pulse/on_quarterly_pulse/on_yearly_pulse on
		 *    their calendar boundaries, and (monthly) mean-time-to-happen rolls for random events.
		 * MTTH rolling is deliberately monthly rather than daily to bound cost; vanilla evaluates its
		 * full event set continuously and may need event indexing/optimisation later. */
		void tick(Date date);

		[[nodiscard]] script_random_engine_t& get_random_engine();
		[[nodiscard]] script_random_engine_t const& get_random_engine() const;

#ifdef OPENVIC_SCRIPTING_QUICKJS_CDP
		/* Starts the Chrome DevTools (CDP) debugger on 127.0.0.1:`port`. The scripts are recompiled so
		 * they carry breakpoint instrumentation, and the published `.txt` URLs are what DevTools lists.
		 * Debugging observes the same JS the game runs; it never changes which path executes. */
		bool start_debug_server(std::uint16_t port = 9229);
		void stop_debug_server();
		[[nodiscard]] bool is_debug_server_running() const;
		[[nodiscard]] std::uint16_t get_debug_server_port() const;
#endif
	};
}
