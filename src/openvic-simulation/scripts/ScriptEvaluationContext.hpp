#pragma once

#include <cstdint>
#include <string_view>
#include <variant>

#include "openvic-simulation/core/object/Date.hpp"
#include "openvic-simulation/core/random/RandomGenerator.hpp"
#include "openvic-simulation/types/OrderedContainers.hpp"

namespace OpenVic {

	struct CountryInstance;
	struct DefinitionManager;
	struct InstanceManager;
	struct Pop;
	struct ProvinceInstance;
	struct ScriptJsDispatcher;
	struct State;

	using script_random_engine_t = RandomU32;

	/* Mutable scope view used by effect execution (effects change simulation state). The read-only
	 * evaluation context below uses the same variant so saved event targets can be shared. */
	using script_scope_value_t = std::variant<CountryInstance*, ProvinceInstance*, State*, Pop*>;

	/* Event targets saved by `save_event_target_as = <name>` during a script run. Names map to the
	 * scope that was current when they were saved. */
	using script_event_target_map_t = string_map_t<script_scope_value_t>;

	/* Runtime state a script is evaluated against: the current scope (a trigger's `this`) and the
	 * scope it was reached from (`FROM`). Scope values are non-owning views owned by the
	 * InstanceManager and are therefore only valid for the duration of an evaluation. The manager
	 * and engine pointers may be null when evaluating a script in isolation (e.g. unit tests), in
	 * which case scope-link lookups relying on them evaluate to false and random picks use the
	 * first element rather than a random one. `date` is the simulation's current date; `random_engine`
	 * must be the per-WorkBundle generator so that `random_*` scope links stay deterministic. */
	struct ScriptEvaluationContext {
		using scope_value_t = std::variant<
			CountryInstance const*, ProvinceInstance const*, State const*, Pop const*
		>;

		scope_value_t this_scope {};
		scope_value_t from_scope {};
		Date date {};
		DefinitionManager const* definition_manager = nullptr;
		InstanceManager const* instance_manager = nullptr;
		script_random_engine_t* random_engine = nullptr;
		/* Logs every condition node evaluation (identifier and result) when enabled; used for
		 * debugging script behavior without an attached engine. */
		bool trace = false;
		/* Event targets saved by the enclosing script run (null when evaluating standalone). */
		script_event_target_map_t const* event_targets = nullptr;
		/* JS frontend dispatch (null = native interpreter). The PDX scripts are converted to JS at
		 * load, so this is how a trigger actually runs once the frontend is enabled; the native
		 * ConditionNode walk is the fallback. */
		ScriptJsDispatcher* js_dispatcher = nullptr;

		[[nodiscard]] script_scope_value_t const* get_event_target(std::string_view name) const {
			if (event_targets == nullptr) {
				return nullptr;
			}
			const script_event_target_map_t::const_iterator iterator = event_targets->find(memory::string { name });
			return iterator != event_targets->end() ? &iterator->second : nullptr;
		}

		[[nodiscard]] CountryInstance const* get_this_country() const {
			CountryInstance const* const* country = std::get_if<CountryInstance const*>(&this_scope);
			return country != nullptr ? *country : nullptr;
		}

		[[nodiscard]] CountryInstance const* get_from_country() const {
			CountryInstance const* const* country = std::get_if<CountryInstance const*>(&from_scope);
			return country != nullptr ? *country : nullptr;
		}

		[[nodiscard]] ProvinceInstance const* get_this_province() const {
			ProvinceInstance const* const* province = std::get_if<ProvinceInstance const*>(&this_scope);
			return province != nullptr ? *province : nullptr;
		}

		[[nodiscard]] ProvinceInstance const* get_from_province() const {
			ProvinceInstance const* const* province = std::get_if<ProvinceInstance const*>(&from_scope);
			return province != nullptr ? *province : nullptr;
		}

		[[nodiscard]] State const* get_this_state() const {
			State const* const* state = std::get_if<State const*>(&this_scope);
			return state != nullptr ? *state : nullptr;
		}

		[[nodiscard]] Pop const* get_this_pop() const {
			Pop const* const* pop = std::get_if<Pop const*>(&this_scope);
			return pop != nullptr ? *pop : nullptr;
		}
	};
}

