#pragma once

#include <string_view>
#include <variant>

#include "openvic-simulation/core/memory/String.hpp"
#include "openvic-simulation/core/memory/Vector.hpp"
#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/dataloader/NodeTools.hpp"
#include "openvic-simulation/scripts/Condition.hpp"
#include "openvic-simulation/types/HasIdentifier.hpp"
#include "openvic-simulation/types/IdentifierRegistry.hpp"

namespace OpenVic {
	struct DefinitionManager;
	struct EffectManager;
	struct EffectScript;
	struct ScriptExecutionContext;

	/* Scope element type used by effect scope-link execution (mutable view). */
	using effect_scope_value_t = std::variant<CountryInstance*, ProvinceInstance*, State*, Pop*>;

	/* Collects the elements an effect scope link (any_/random_/single-target) iterates over. Shared by
	 * the native executor and the JS host bindings so both dispatch layers see identical scopes. */
	bool collect_effect_scope_elements(
		std::string_view identifier, ScriptExecutionContext const& context,
		memory::vector<effect_scope_value_t>& elements
	);

	/* Static metadata for a script effect keyword. `scope_change` marks scope-link effects such as
	 * `any_pop`/`owner` whose body is evaluated in a different scope than their parent. */
	/* Declared parameter of a script effect, used to validate effect bodies at parse time. */
	enum struct effect_parameter_type_t : uint8_t {
		ANY, IDENTIFIER, INTEGER, REAL, BOOLEAN
	};

	struct EffectParameter {
		std::string_view name;
		effect_parameter_type_t type = effect_parameter_type_t::ANY;
		bool required = false;
	};

	struct Effect : HasIdentifier {
		friend struct EffectManager;

	public:
		const scope_type_t scope;
		const scope_type_t scope_change;

		Effect(
			std::string_view new_identifier, scope_type_t new_scope, scope_type_t new_scope_change,
			std::span<EffectParameter const> new_parameters = {}
		);
		Effect(Effect&&) = default;

		[[nodiscard]] std::span<EffectParameter const> get_parameters() const {
			return parameters;
		}

	private:
		const std::span<EffectParameter const> parameters;
	};

	/* Parsed effect tree. A node either refers to a registered effect (`effect != nullptr`), holds an
	 * inline parameter value (scalar or nested entry list), or is an invalid node produced by a failed
	 * parse. `entries` preserves script order so execution is deterministic. `condition_limit` is the
	 * parsed condition script of a `limit = { ... }` block, when present. */
	struct EffectNode {
		friend struct EffectManager;
		friend struct EffectScript;
		/* Test-only seam: the constructor is private to the effect parsing pipeline. */
		friend struct EffectNodeTestAccess;

		using boolean_t = bool;
		using integer_t = uint64_t;
		using real_t = fixed_point_t;
		using string_t = memory::string;
		using value_t = std::variant<boolean_t, integer_t, real_t, string_t>;

	private:
		Effect const* PROPERTY(effect, nullptr);
		boolean_t PROPERTY_CUSTOM_PREFIX(valid, is, false);
		boolean_t PROPERTY_CUSTOM_PREFIX(value_set, has, false);
		value_t PROPERTY(value);
		memory::vector<std::pair<string_t, EffectNode>> PROPERTY(entries);
		ConditionNode PROPERTY(condition_limit);
		boolean_t PROPERTY_CUSTOM_PREFIX(condition_limit_set, has, false);
		/* Name of an event target (`save_event_target_as`) this node's body runs in; empty otherwise. */
		memory::string PROPERTY(event_target_key);

		EffectNode() = default;

	public:
		/* Executes this effect tree against mutable runtime state. `limit` blocks gate execution;
		 * a failed limit is a skip (returns true), not an error. */
		bool execute(ScriptExecutionContext& context) const;

		/* Host-binding seam (JS engine): build an effect node. A null effect builds an inline
		 * parameter node (used for key/value parameter entries). */
		[[nodiscard]] static EffectNode make_leaf(
			Effect const* effect, value_t&& value, boolean_t has_value,
			memory::vector<std::pair<string_t, EffectNode>>&& entries = {}
		);
	};

	struct EffectManager {
	private:
		CaseInsensitiveIdentifierRegistry<Effect> IDENTIFIER_REGISTRY(effect);

		bool add_effect(
			std::string_view identifier, scope_type_t scope, scope_type_t scope_change,
			std::span<EffectParameter const> parameters = {}
		);

		NodeTools::node_callback_t expect_effect_node(
			DefinitionManager const& definition_manager, scope_type_t current_scope, Effect const* effect,
			bool is_effect_position, NodeTools::callback_t<EffectNode&&> callback,
			std::span<const std::string_view> event_target_names = {}
		) const;

	public:
		bool setup_effects(DefinitionManager const& definition_manager);

		bool expect_effect_script(
			DefinitionManager const& definition_manager, scope_type_t scope, std::span<const ast::NodeCPtr> nodes,
			NodeTools::callback_t<memory::vector<EffectNode>&&> callback,
			std::span<const std::string_view> event_target_names = {}
		) const;
	};
}

