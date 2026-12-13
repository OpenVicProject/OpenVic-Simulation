#pragma once

#include "openvic-simulation/core/memory/String.hpp"
#include "openvic-simulation/scripts/Condition.hpp"
#include "openvic-simulation/scripts/Effect.hpp"

namespace OpenVic {

	/* Generates JavaScript source text from the parsed condition/effect IR (`ConditionNode` /
	 * `EffectNode` trees). The generated code calls the host API object `OV`, which the QuickJS
	 * runtime provides; the generator itself has no engine dependency and is snapshot-testable.
	 *
	 * Host API contract used by generated code:
	 *   OV.c("<condition>", <value>...)                       leaf condition
	 *   OV.scope("<scope-link>", (scope) => <expr>)           any_/all_/random_/single-target scope links
	 *   OV.scopeAll("<scope-link>", (scope) => <expr>)        all_* scope links
	 *   OV.from((scope) => <expr>)                            FROM scope swap
	 *   OV.fx(<raw int>)                                      deterministic fixed-point value
	 *   OV.e("<effect>", <value> | { <params> })              leaf effect
	 *   OV.eScope("<scope-link>", (scope) => { ... })         scope-link effect
	 *
	 * Rendering rules: `fixed_point_t` values are emitted as raw integers wrapped in `OV.fx` so no
	 * floating point enters the engine; strings are escaped; identifiers are emitted as string
	 * literals and resolved host-side so JS never holds definition pointers. */
	struct ScriptCodeGenerator {
		/* A JS boolean expression for the node (no trailing semicolon/newline). */
		[[nodiscard]] static memory::string generate_condition(ConditionNode const& node);

		/* A JS arrow function `(scope) => <expr>` body callers can embed, e.g. for triggers. */
		[[nodiscard]] static memory::string generate_condition_function(ConditionNode const& node);

		/* JS statements (each terminated with `;` and a newline) for an effect node, including its
		 * `limit` guard and nested scope children. */
		[[nodiscard]] static memory::string generate_effect(EffectNode const& node, std::string_view indent = "");

		/* JS statements for a whole effect script. */
		[[nodiscard]] static memory::string generate_effect_script(memory::vector<EffectNode> const& nodes);
	};
}
