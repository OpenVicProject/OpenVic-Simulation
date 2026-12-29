#pragma once

#include <memory>
#include <variant>

#include "openvic-simulation/core/memory/Vector.hpp"
#include "openvic-simulation/core/object/Date.hpp"
#include "openvic-simulation/scripts/ScriptEvaluationContext.hpp"

namespace OpenVic {

	struct CountryInstance;
	struct DefinitionManager;
	struct Event;
	struct InstanceManager;
	struct Pop;
	struct ProvinceInstance;
	struct State;

	/* An event queued by a `country_event`/`province_event` effect, to be fired by the event scheduler
	 * once `date` is reached. The scope is the evaluation scope the effect ran in. */
	struct QueuedEvent {
		Event const* event = nullptr;
		script_scope_value_t scope {};
		Date date {};
	};

	/* Mutable runtime state effects are applied to. Unlike ScriptEvaluationContext this exposes
	 * non-const instances because effects change simulation state; `queued_events` is appended to by
	 * event effects and drained by the scheduler. */
	struct ScriptExecutionContext {
		script_scope_value_t this_scope {};
		script_scope_value_t from_scope {};
		/* Scope the script was invoked in, preserved while scope links push other scopes. Parameters
		 * resolved in the event's scope (`relation = { who = THIS }`) use this instead of this_scope. */
		script_scope_value_t root_scope {};
		Date date {};
		DefinitionManager const* definition_manager = nullptr;
		InstanceManager* instance_manager = nullptr;
		script_random_engine_t* random_engine = nullptr;
		/* JS frontend dispatch (null = native interpreter), so effects run through the same converted
		 * scripts the debugger shows. */
		ScriptJsDispatcher* js_dispatcher = nullptr;
		memory::vector<QueuedEvent> queued_events;
		/* Event targets saved during this run. Shared because scope-link bodies run on copies of this
		 * context and must see saves made in other scopes. */
		std::shared_ptr<script_event_target_map_t> event_targets = std::make_shared<script_event_target_map_t>();

		/* `save_event_target_as = <name>`: remembers the current scope under a script name. */
		bool save_event_target(std::string_view name) {
			if (name.empty()) {
				return false;
			}
			event_targets->emplace(memory::string { name }, this_scope);
			return true;
		}

		[[nodiscard]] script_scope_value_t const* get_event_target(std::string_view name) const {
			const script_event_target_map_t::const_iterator iterator =
				event_targets->find(memory::string { name });
			return iterator != event_targets->end() ? &iterator->second : nullptr;
		}

		[[nodiscard]] CountryInstance* get_this_country() const {
			CountryInstance* const* country = std::get_if<CountryInstance*>(&this_scope);
			return country != nullptr ? *country : nullptr;
		}

		[[nodiscard]] CountryInstance* get_from_country() const {
			CountryInstance* const* country = std::get_if<CountryInstance*>(&from_scope);
			return country != nullptr ? *country : nullptr;
		}

		[[nodiscard]] CountryInstance* get_root_country() const {
			CountryInstance* const* country = std::get_if<CountryInstance*>(&root_scope);
			return country != nullptr ? *country : nullptr;
		}

		[[nodiscard]] ProvinceInstance* get_this_province() const {
			ProvinceInstance* const* province = std::get_if<ProvinceInstance*>(&this_scope);
			return province != nullptr ? *province : nullptr;
		}

		[[nodiscard]] State* get_this_state() const {
			State* const* state = std::get_if<State*>(&this_scope);
			return state != nullptr ? *state : nullptr;
		}

		[[nodiscard]] Pop* get_this_pop() const {
			Pop* const* pop = std::get_if<Pop*>(&this_scope);
			return pop != nullptr ? *pop : nullptr;
		}

		/* Read-only view used to evaluate `limit` blocks and condition scripts with the same scope. */
		[[nodiscard]] ScriptEvaluationContext as_evaluation_context() const;

		/* True when a scope variant holds no instance; used to detect an unset root scope. */
		[[nodiscard]] static bool is_null_scope(script_scope_value_t const& value) {
			bool is_null = true;
			std::visit([&is_null](auto* pointer) { is_null = pointer == nullptr; }, value);
			return is_null;
		}
	};
}

