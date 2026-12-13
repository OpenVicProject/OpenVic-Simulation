#pragma once

/* Whole-script dispatch through the JavaScript frontend. The PDX scripts are converted to JS once at
 * load (ScriptCodeGenerator) and executed by QuickJS; the native ConditionNode/EffectNode interpreter
 * is the transitional fallback this bridge is designed to retire. Leaf conditions and effects stay
 * host-mediated native evaluators (OV.c/OV.e/...), so both paths share one semantics implementation
 * and cannot drift.
 *
 * The pointer lives on the evaluation/execution contexts: null means "no JS frontend" and the native
 * interpreter runs, which is the behaviour of builds without QuickJS and of any script the frontend
 * could not generate/compile (implementations return false there so the caller falls back). */

namespace OpenVic {
	struct ConditionNode;
	struct EffectNode;
	struct ScriptEvaluationContext;
	struct ScriptExecutionContext;

	struct ScriptJsDispatcher {
		virtual ~ScriptJsDispatcher() = default;

		/* Evaluates the precompiled JS function generated for `root`. Returns false when the script has
		 * no JS function or the call threw (the exception is logged), in which case the caller must
		 * fall back to the native interpreter rather than invent a result. */
		virtual bool evaluate_condition(
			ConditionNode const* root, ScriptEvaluationContext const& context, bool& result
		) = 0;

		/* Executes the precompiled JS function generated for the effect script starting at `root`
		 * (`nullptr` for an empty script). `result` mirrors EffectScript::execute's all-nodes-succeeded
		 * contract; individual effects log their own failures. */
		virtual bool execute_effect(EffectNode const* root, ScriptExecutionContext& context, bool& result) = 0;
	};
}
