#ifdef OPENVIC_SCRIPTING_QUICKJS

#include "ScriptEngine.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <variant>

#include <quickjs.h>

#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/core/memory/Formatting.hpp"
#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/scripts/Condition.hpp"
#include "openvic-simulation/scripts/Effect.hpp"
#include "openvic-simulation/scripts/ScriptEvaluationContext.hpp"
#include "openvic-simulation/scripts/ScriptExecutionContext.hpp"
#include "openvic-simulation/scripts/ScriptManager.hpp"
#include "openvic-simulation/utility/Logger.hpp"
#ifdef OPENVIC_SCRIPTING_QUICKJS_CDP
#include "openvic-simulation/scripts/ScriptCdpServer.hpp"
#endif
#ifdef OPENVIC_SCRIPTING_QUICKJS
#include "openvic-simulation/misc/Decision.hpp"
#include "openvic-simulation/misc/Event.hpp"
#include "openvic-simulation/scripts/ScriptCodeGenerator.hpp"
#include "openvic-simulation/scripts/ScriptJsDispatcher.hpp"
#endif

using namespace OpenVic;

namespace {

	OpenVic::ScriptEngine::impl_t& engine_of(JSContext* context);

	/* Logs the pending JS exception. */
	bool log_exception(JSContext* context, std::string_view where) {
		JSValue exception = JS_GetException(context);
		const char* message = JS_ToCString(context, exception);
		spdlog::error_s("Script engine: {}: {}", where, message != nullptr ? message : "<unknown>");
		if (message != nullptr) {
			JS_FreeCString(context, message);
		}
		JS_FreeValue(context, exception);
		return false;
	}
}

struct OpenVic::ScriptEngine::impl_t {
	JSRuntime* runtime = nullptr;
	JSContext* context = nullptr;
	DefinitionManager const* definition_manager = nullptr;
	/* Active evaluation context for the duration of an evaluate_condition call (and nested scope
	 * callbacks). The JS host functions read scopes through this pointer. */
	ScriptEvaluationContext* current = nullptr;
	/* Active execution context for the duration of an execute_effect_script call. */
	ScriptExecutionContext* current_execution = nullptr;
	/* JS-first execution: compiled entry points for the converted PDX scripts, keyed by script root
	 * pointer so dispatch is a map hit plus JS_Call (no per-call codegen or name lookup). */
	std::unordered_map<void const*, JSValue> condition_functions;
	std::unordered_map<void const*, JSValue> effect_functions;
	std::unique_ptr<OpenVic::ScriptJsDispatcher> js_dispatcher;
	/* URLs of the published scripts, in registration order. */
	memory::vector<OpenVic::memory::string> script_urls;
#ifdef OPENVIC_SCRIPTING_QUICKJS_CDP
	/* Chrome DevTools transport; null until start_debug_server() is called. */
	std::unique_ptr<OpenVic::ScriptCdpServer> cdp;
	/* URLs already published to a DevTools session: recompiling for breakpoints re-registers every
	 * script, and the Sources listing must not gain duplicates. */
	std::unordered_set<std::string> published_script_urls;
#endif

	/* Releases the compiled entry points. They are JSValues owned by `context`, so this must run
	 * while the context is still alive (and before recompiling). */
	void clear_cached_functions() {
		if (context != nullptr) {
			for (std::pair<void const* const, JSValue>& entry : condition_functions) {
				JS_FreeValue(context, entry.second);
			}
			for (std::pair<void const* const, JSValue>& entry : effect_functions) {
				JS_FreeValue(context, entry.second);
			}
		}
		condition_functions.clear();
		effect_functions.clear();
	}
};

namespace {
	/* Routes whole-script dispatch to the compiled entry points, so every trigger/effect evaluation in
	 * play runs the converted JS. Staying a thin forwarder keeps the hot path at a map hit plus
	 * JS_Call; returning false makes the caller fall back to the native interpreter. */
	struct EngineJsDispatcher final : OpenVic::ScriptJsDispatcher {
		OpenVic::ScriptEngine::impl_t& engine;

		explicit EngineJsDispatcher(OpenVic::ScriptEngine::impl_t& new_engine) : engine { new_engine } {}

		bool evaluate_condition(
			ConditionNode const* root, ScriptEvaluationContext const& context, bool& result
		) override {
			if (root == nullptr || engine.context == nullptr) {
				return false;
			}
			std::unordered_map<void const*, JSValue>::const_iterator const function =
				engine.condition_functions.find(root);
			if (function == engine.condition_functions.end()) {
				return false;
			}

			ScriptEvaluationContext mutable_context = context;
			ScriptEvaluationContext* const previous = engine.current;
			engine.current = &mutable_context;
			JSValue const call = JS_Call(engine.context, function->second, JS_UNDEFINED, 0, nullptr);
			engine.current = previous;
			if (JS_IsException(call)) {
				return log_exception(engine.context, "JS condition dispatch");
			}
			result = JS_ToBool(engine.context, call) == 1;
			JS_FreeValue(engine.context, call);
			return true;
		}

		bool execute_effect(EffectNode const* root, ScriptExecutionContext& context, bool& result) override {
			if (root == nullptr || engine.context == nullptr) {
				return false;
			}
			std::unordered_map<void const*, JSValue>::const_iterator const function =
				engine.effect_functions.find(root);
			if (function == engine.effect_functions.end()) {
				return false;
			}

			ScriptExecutionContext* const previous = engine.current_execution;
			engine.current_execution = &context;
			JSValue const call = JS_Call(engine.context, function->second, JS_UNDEFINED, 0, nullptr);
			engine.current_execution = previous;
			if (JS_IsException(call)) {
				return log_exception(engine.context, "JS effect dispatch");
			}
			JS_FreeValue(engine.context, call);
			result = true;
			return true;
		}
	};
}

namespace {
	OpenVic::ScriptEngine::impl_t& engine_of(JSContext* context) {
		return *static_cast<OpenVic::ScriptEngine::impl_t*>(JS_GetContextOpaque(context));
	}

	/* OV.fx(raw): wraps a raw fixed-point value so host effects can tell it apart from a plain JS integer
	 * (fixed_point_t is 64-bit, so it must not be truncated to int32 either). */
	JSValue ov_fx(JSContext* context, JSValueConst, int argc, JSValueConst* argv) {
		int64_t raw = 0;
		if (argc >= 1) {
			JS_ToInt64(context, &raw, argv[0]);
		}
		JSValue const object = JS_NewObject(context);
		JS_SetPropertyStr(context, object, "__ov_fx", JS_NewInt64(context, raw));
		return object;
	}

	/* Reads a raw fixed-point value produced by OV.fx; returns false for plain JS values. */
	bool extract_fixed_raw(JSContext* context, JSValueConst value, int64_t& raw) {
		if (!JS_IsObject(value)) {
			return false;
		}
		JSValue const fx = JS_GetPropertyStr(context, value, "__ov_fx");
		if (JS_IsUndefined(fx) || JS_IsException(fx)) {
			JS_FreeValue(context, fx);
			return false;
		}
		JS_ToInt64(context, &raw, fx);
		JS_FreeValue(context, fx);
		return true;
	}

	/* OV.c(identifier, value?): builds the equivalent ConditionNode and runs the native evaluator. */
	JSValue ov_condition(JSContext* context, JSValueConst, int argc, JSValueConst* argv) {
		OpenVic::ScriptEngine::impl_t& engine = engine_of(context);
		/* Inside an effect body only the execution context is set; this is how `limit` guards in the
		 * generated effect scripts evaluate, so derive a read-only view of it. */
		ScriptEvaluationContext derived_context;
		ScriptEvaluationContext const* active = engine.current;
		if (active == nullptr && engine.current_execution != nullptr) {
			derived_context = engine.current_execution->as_evaluation_context();
			active = &derived_context;
		}
		if (active == nullptr || argc < 1) {
			return JS_FALSE;
		}

		const char* const name_pointer = JS_ToCString(context, argv[0]);
		if (name_pointer == nullptr) {
			return JS_FALSE;
		}
		const std::string_view identifier { name_pointer };
		Condition const* const condition = engine.definition_manager->get_script_manager()
			.get_condition_manager().get_condition_by_identifier(identifier);
		JS_FreeCString(context, name_pointer);

		if (condition == nullptr || condition->evaluator == nullptr) {
			return JS_FALSE;
		}

		ConditionNode::value_t value {};
		HasIdentifier const* value_item = nullptr;
		if (argc >= 3) {
			/* COMPLEX pair form: OV.c(identifier, "<pair id>", OV.fx(raw)). */
			const char* const pair_identifier_pointer = JS_ToCString(context, argv[1]);
			int64_t raw = 0;
			if (!extract_fixed_raw(context, argv[2], raw) && JS_IsNumber(argv[2])) {
				JS_ToInt64(context, &raw, argv[2]);
			}
			if (pair_identifier_pointer != nullptr) {
				value = ConditionNode::identifier_real_t {
					ConditionNode::string_t { pair_identifier_pointer },
					fixed_point_t::parse_raw(static_cast<fixed_point_t::value_type>(raw))
				};
				JS_FreeCString(context, pair_identifier_pointer);
			}
		} else if (argc >= 2) {
			using enum value_type_t;
			if (share_value_type(condition->value_type, BOOLEAN)) {
				value = static_cast<ConditionNode::boolean_t>(JS_ToBool(context, argv[1]) == 1);
			} else if (share_value_type(condition->value_type, BOOLEAN_INT) || share_value_type(condition->value_type, INTEGER)) {
				int64_t integer = 0;
				JS_ToInt64(context, &integer, argv[1]);
				value = static_cast<ConditionNode::integer_t>(integer);
			} else if (share_value_type(condition->value_type, REAL)) {
				int64_t raw = 0;
				if (!extract_fixed_raw(context, argv[1], raw) && JS_IsNumber(argv[1])) {
					JS_ToInt64(context, &raw, argv[1]);
				}
				value = fixed_point_t::parse_raw(static_cast<fixed_point_t::value_type>(raw));
			} else if (share_value_type(condition->value_type, STRING) || share_value_type(condition->value_type, IDENTIFIER)) {
				const char* const value_pointer = JS_ToCString(context, argv[1]);
				if (value_pointer != nullptr) {
					value = ConditionNode::string_t { value_pointer };
					/* Identifier-valued conditions compare against the resolved definition item, just
					 * like the script parser does (placeholders such as flags/variables stay null). */
					if (condition->value_identifier_type != identifier_type_t::NO_IDENTIFIER) {
						engine.definition_manager->get_script_manager().get_condition_manager().resolve_identifier(
							*engine.definition_manager, condition->value_identifier_type, value_pointer, value_item
						);
					}
					JS_FreeCString(context, value_pointer);
				}
			}
		}

		const ConditionNode node = ConditionNode::make_leaf(condition, std::move(value), value_item);
		return JS_NewBool(context, node.evaluate(*active));
	}

	JSValue run_scope_link(JSContext* context, bool require_all, JSValueConst* argv, int argc) {
		OpenVic::ScriptEngine::impl_t& engine = engine_of(context);
		ScriptEvaluationContext derived_context;
		ScriptEvaluationContext const* active = engine.current;
		if (active == nullptr && engine.current_execution != nullptr) {
			derived_context = engine.current_execution->as_evaluation_context();
			active = &derived_context;
		}
		if (active == nullptr || argc < 2) {
			return JS_FALSE;
		}

		const char* const name_pointer = JS_ToCString(context, argv[0]);
		if (name_pointer == nullptr) {
			return JS_FALSE;
		}
		const std::string_view identifier { name_pointer };
		memory::vector<condition_scope_value_t> elements;
		const bool supported = collect_condition_scope_link(identifier, *active, elements);
		/* `random_*` binds a single randomly chosen element instead of ranging over all of them. */
		const bool is_random = identifier.starts_with("random_");
		JS_FreeCString(context, name_pointer);
		if (!supported) {
			return JS_FALSE;
		}
		if (elements.empty()) {
			return JS_NewBool(context, require_all);
		}

		if (is_random) {
			size_t index = 0;
			if (active->random_engine != nullptr) {
				index = static_cast<size_t>((*active->random_engine)() % elements.size());
			}
			ScriptEvaluationContext element_context = *active;
			element_context.this_scope = elements[index];
			ScriptEvaluationContext* const previous = engine.current;
			engine.current = &element_context;
			JSValue const call = JS_Call(context, argv[1], JS_UNDEFINED, 0, nullptr);
			engine.current = previous;
			if (JS_IsException(call)) {
				return call;
			}
			const bool result = JS_ToBool(context, call) == 1;
			JS_FreeValue(context, call);
			return JS_NewBool(context, result);
		}

		for (condition_scope_value_t const& element : elements) {
			ScriptEvaluationContext element_context = *active;
			element_context.this_scope = element;
			ScriptEvaluationContext* const previous = engine.current;
			engine.current = &element_context;
			JSValue const call = JS_Call(context, argv[1], JS_UNDEFINED, 0, nullptr);
			engine.current = previous;
			if (JS_IsException(call)) {
				return call;
			}
			const bool element_result = JS_ToBool(context, call) == 1;
			JS_FreeValue(context, call);
			if (require_all) {
				if (!element_result) {
					return JS_FALSE;
				}
			} else if (element_result) {
				return JS_TRUE;
			}
		}
		return JS_NewBool(context, require_all);
	}

	/* OV.scope(link, cb): any_* semantics; OV.scopeAll(link, cb): all_* semantics. */
	JSValue ov_scope(JSContext* context, JSValueConst, int argc, JSValueConst* argv) {
		return run_scope_link(context, false, argv, argc);
	}

	JSValue ov_scope_all(JSContext* context, JSValueConst, int argc, JSValueConst* argv) {
		return run_scope_link(context, true, argv, argc);
	}

	/* OV.from(cb): evaluates cb with THIS and FROM swapped. */
	JSValue ov_from(JSContext* context, JSValueConst, int argc, JSValueConst* argv) {
		OpenVic::ScriptEngine::impl_t& engine = engine_of(context);
		ScriptEvaluationContext derived_context;
		ScriptEvaluationContext const* active = engine.current;
		if (active == nullptr && engine.current_execution != nullptr) {
			derived_context = engine.current_execution->as_evaluation_context();
			active = &derived_context;
		}
		if (active == nullptr || argc < 1) {
			return JS_FALSE;
		}
		ScriptEvaluationContext from_context = *active;
		from_context.this_scope.swap(from_context.from_scope);
		ScriptEvaluationContext* const previous = engine.current;
		engine.current = &from_context;
		JSValue const call = JS_Call(context, argv[0], JS_UNDEFINED, 0, nullptr);
		engine.current = previous;
		return call;
	}

	/* Converts a JS scalar into an effect node value: OV.fx values become raw fixed-point reals (so
	 * decimals and negatives survive), plain numbers become unsigned integers. */
	EffectNode::value_t js_effect_value(JSContext* context, JSValueConst value) {
		if (JS_IsBool(value)) {
			return static_cast<EffectNode::boolean_t>(JS_ToBool(context, value) == 1);
		}
		int64_t fixed_raw = 0;
		if (extract_fixed_raw(context, value, fixed_raw)) {
			return fixed_point_t::parse_raw(static_cast<fixed_point_t::value_type>(fixed_raw));
		}
		if (JS_IsNumber(value)) {
			int64_t raw = 0;
			JS_ToInt64(context, &raw, value);
			return static_cast<EffectNode::integer_t>(raw);
		}
		const char* const text = JS_ToCString(context, value);
		if (text == nullptr) {
			return EffectNode::string_t {};
		}
		EffectNode::string_t result { text };
		JS_FreeCString(context, text);
		return result;
	}

	/* OV.e(identifier, value) or OV.e(identifier, key, value, ...): executes the equivalent EffectNode
	 * through the native effect executor. */
	JSValue ov_effect(JSContext* context, JSValueConst, int argc, JSValueConst* argv) {
		OpenVic::ScriptEngine::impl_t& engine = engine_of(context);
		if (engine.current_execution == nullptr || argc < 1) {
			return JS_FALSE;
		}

		const char* const name_pointer = JS_ToCString(context, argv[0]);
		if (name_pointer == nullptr) {
			return JS_FALSE;
		}
		Effect const* const effect =
			engine.definition_manager->get_script_manager().get_effect_manager().get_effect_by_identifier(name_pointer);
		JS_FreeCString(context, name_pointer);
		if (effect == nullptr) {
			return JS_FALSE;
		}

		EffectNode::value_t value {};
		bool has_value = false;
		memory::vector<std::pair<EffectNode::string_t, EffectNode>> entries;
		if (argc == 2) {
			value = js_effect_value(context, argv[1]);
			has_value = true;
		} else if (argc >= 3) {
			for (int index = 1; index + 1 < argc; index += 2) {
				const char* const key_pointer = JS_ToCString(context, argv[index]);
				if (key_pointer == nullptr) {
					continue;
				}
				EffectNode::string_t key { key_pointer };
				JS_FreeCString(context, key_pointer);
				entries.emplace_back(
					std::move(key), EffectNode::make_leaf(nullptr, js_effect_value(context, argv[index + 1]), true)
				);
			}
		}

		const EffectNode node = EffectNode::make_leaf(effect, std::move(value), has_value, std::move(entries));
		return JS_NewBool(context, node.execute(*engine.current_execution));
	}

	/* OV.eScope(link, cb): runs cb once per element of the scope link (or once for a `random_*` link,
	 * on a single randomly chosen element). The active execution context's scope is swapped in place so
	 * nested OV.e calls and queued events land on the original context; `FROM = { ... }` swaps THIS/FROM. */
	JSValue ov_effect_scope(JSContext* context, JSValueConst, int argc, JSValueConst* argv) {
		OpenVic::ScriptEngine::impl_t& engine = engine_of(context);
		if (engine.current_execution == nullptr || argc < 2) {
			return JS_FALSE;
		}

		const char* const name_pointer = JS_ToCString(context, argv[0]);
		if (name_pointer == nullptr) {
			return JS_FALSE;
		}
		const std::string_view identifier { name_pointer };

		if (identifier == "FROM") {
			JS_FreeCString(context, name_pointer);
			script_scope_value_t const previous = engine.current_execution->this_scope;
			engine.current_execution->this_scope.swap(engine.current_execution->from_scope);
			JSValue const call = JS_Call(context, argv[1], JS_UNDEFINED, 0, nullptr);
			engine.current_execution->this_scope = previous;
			return call;
		}

		memory::vector<effect_scope_value_t> elements;
		const bool supported = collect_effect_scope_elements(identifier, *engine.current_execution, elements);
		const bool is_random = identifier.starts_with("random_");
		JS_FreeCString(context, name_pointer);
		if (!supported) {
			return JS_FALSE;
		}

		if (is_random) {
			if (elements.empty()) {
				return JS_TRUE;
			}
			size_t index = 0;
			if (engine.current_execution->random_engine != nullptr) {
				index = static_cast<size_t>((*engine.current_execution->random_engine)() % elements.size());
			}
			script_scope_value_t const previous = engine.current_execution->this_scope;
			engine.current_execution->this_scope = elements[index];
			JSValue const call = JS_Call(context, argv[1], JS_UNDEFINED, 0, nullptr);
			engine.current_execution->this_scope = previous;
			return call;
		}

		for (effect_scope_value_t const& element : elements) {
			script_scope_value_t const previous = engine.current_execution->this_scope;
			engine.current_execution->this_scope = element;
			JSValue const call = JS_Call(context, argv[1], JS_UNDEFINED, 0, nullptr);
			engine.current_execution->this_scope = previous;
			if (JS_IsException(call)) {
				return call;
			}
			JS_FreeValue(context, call);
		}
		return JS_TRUE;
	}

	/* OV.eRandomList(weight1, cb1, weight2, cb2, ...): deterministic weighted branch selection over the
	 * given `[weight, callback]` pairs, mirroring the native `random_list` executor. */
	JSValue ov_effect_random_list(JSContext* context, JSValueConst, int argc, JSValueConst* argv) {
		OpenVic::ScriptEngine::impl_t& engine = engine_of(context);
		if (engine.current_execution == nullptr || argc < 2 || (argc % 2) != 0) {
			return JS_FALSE;
		}
		uint64_t total = 0;
		for (int index = 0; index + 1 < argc; index += 2) {
			int64_t weight = 0;
			JS_ToInt64(context, &weight, argv[index]);
			if (weight > 0) {
				total += static_cast<uint64_t>(weight);
			}
		}
		if (total == 0) {
			return JS_FALSE;
		}
		uint64_t roll = 0;
		if (engine.current_execution->random_engine != nullptr) {
			roll = (*engine.current_execution->random_engine)() % total;
		}
		for (int index = 0; index + 1 < argc; index += 2) {
			int64_t weight = 0;
			JS_ToInt64(context, &weight, argv[index]);
			if (weight <= 0) {
				continue;
			}
			if (roll < static_cast<uint64_t>(weight)) {
				return JS_Call(context, argv[index + 1], JS_UNDEFINED, 0, nullptr);
			}
			roll -= static_cast<uint64_t>(weight);
		}
		return JS_FALSE;
	}

	void install_host_api(JSContext* context) {
		JSValue const global = JS_GetGlobalObject(context);
		JSValue const ov = JS_NewObject(context);
		JS_SetPropertyStr(context, ov, "c", JS_NewCFunction(context, ov_condition, "c", 2));
		JS_SetPropertyStr(context, ov, "fx", JS_NewCFunction(context, ov_fx, "fx", 1));
		JS_SetPropertyStr(context, ov, "scope", JS_NewCFunction(context, ov_scope, "scope", 2));
		JS_SetPropertyStr(context, ov, "scopeAll", JS_NewCFunction(context, ov_scope_all, "scopeAll", 2));
		JS_SetPropertyStr(context, ov, "from", JS_NewCFunction(context, ov_from, "from", 1));
		JS_SetPropertyStr(context, ov, "e", JS_NewCFunction(context, ov_effect, "e", 3));
		JS_SetPropertyStr(context, ov, "eScope", JS_NewCFunction(context, ov_effect_scope, "eScope", 2));
		JS_SetPropertyStr(context, ov, "eRandomList", JS_NewCFunction(context, ov_effect_random_list, "eRandomList", 2));
		JS_SetPropertyStr(context, global, "OV", ov);
		JS_FreeValue(context, global);

		/* Determinism guard: scripts must use the host-provided RNG, never Math.random. */
		static constexpr char const* disable_math_random =
			"Math.random = () => { throw new Error('Math.random is disabled in OpenVic scripts'); };";
		JS_FreeValue(context, JS_Eval(context, disable_math_random, std::string_view { disable_math_random }.size(), "<engine>", JS_EVAL_TYPE_GLOBAL));
	}
}

ScriptEngine::ScriptEngine(DefinitionManager const& new_definition_manager) : impl { new impl_t {} } {
	impl->definition_manager = &new_definition_manager;
	impl->runtime = JS_NewRuntime();
	if (impl->runtime == nullptr) {
		spdlog::error_s("Script engine: failed to create JS runtime");
		return;
	}
	impl->context = JS_NewContext(impl->runtime);
	if (impl->context == nullptr) {
		spdlog::error_s("Script engine: failed to create JS context");
		return;
	}
	JS_SetContextOpaque(impl->context, impl);
	install_host_api(impl->context);
	impl->js_dispatcher = std::make_unique<EngineJsDispatcher>(*impl);
}

ScriptEngine::~ScriptEngine() {
#ifdef OPENVIC_SCRIPTING_QUICKJS_CDP
	/* Stop the CDP thread before the context it can reach is freed. */
	if (impl->cdp != nullptr) {
		impl->cdp->stop();
		impl->cdp.reset();
	}
#endif
	impl->clear_cached_functions();
	impl->js_dispatcher.reset();
	if (impl->context != nullptr) {
		JS_FreeContext(impl->context);
	}
	if (impl->runtime != nullptr) {
		JS_FreeRuntime(impl->runtime);
	}
	delete impl;
}

DefinitionManager const* ScriptEngine::get_definition_manager() const {
	return impl != nullptr ? impl->definition_manager : nullptr;
}

bool ScriptEngine::evaluate_condition(std::string_view js_expression, ScriptEvaluationContext const& context) {
	if (impl->context == nullptr) {
		return false;
	}

	ScriptEvaluationContext mutable_context = context;
	impl->current = &mutable_context;

	memory::string const program = memory::fmt::format("globalThis.__ov_result = ({});", js_expression);
	JSValue const evaluated =
		JS_Eval(impl->context, program.c_str(), program.size(), "<generated>", JS_EVAL_TYPE_GLOBAL);
	if (JS_IsException(evaluated)) {
		impl->current = nullptr;
		return log_exception(impl->context, "condition evaluation");
	}
	JS_FreeValue(impl->context, evaluated);

	JSValue const global = JS_GetGlobalObject(impl->context);
	JSValue const result_value = JS_GetPropertyStr(impl->context, global, "__ov_result");
	const bool result = JS_ToBool(impl->context, result_value) == 1;
	JS_FreeValue(impl->context, result_value);
	JS_FreeValue(impl->context, global);
	impl->current = nullptr;
	return result;
}

bool ScriptEngine::execute_effect_script(std::string_view js_statements, ScriptExecutionContext& context) {
	if (impl->context == nullptr) {
		return false;
	}

	impl->current_execution = &context;
	JSValue const evaluated = JS_Eval(
		impl->context, js_statements.data(), js_statements.size(), "<generated-effects>", JS_EVAL_TYPE_GLOBAL
	);
	impl->current_execution = nullptr;
	if (JS_IsException(evaluated)) {
		return log_exception(impl->context, "effect execution");
	}
	JS_FreeValue(impl->context, evaluated);
	return true;
}


namespace {
	/* Decision/event ids are identifier-safe in practice, but a generated binding name must never be
	 * able to escape the generated source, so everything outside [A-Za-z0-9_] becomes '_'. */
	memory::string to_js_identifier(std::string_view identifier) {
		memory::string result;
		result.reserve(identifier.size());
		for (char const character : identifier) {
			const bool is_word = character == '_' || (character >= '0' && character <= '9') ||
				(character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
			result += is_word ? character : '_';
		}
		return result;
	}

	/* One generated script per originating .txt file. The entry lists pair each script root with the JS
	 * function generated for it; those pairs are what the dispatcher caches, so dispatch never has to
	 * regenerate or re-resolve anything at runtime. */
	struct generated_script_t {
		memory::string url;
		memory::string source;
		memory::vector<std::pair<void const*, memory::string>> condition_entries;
		memory::vector<std::pair<void const*, memory::string>> effect_entries;
	};

	/* "decisions/France.txt" -> "file://decisions/France.txt": the dataloader-relative path is both what
	 * DevTools lists and what breakpoint URLs are matched against. */
	memory::string to_script_url(std::string_view source_file) {
		memory::string url = "file://";
		url.reserve(url.size() + source_file.size());
		for (char const character : source_file) {
			url += character == '\\' ? '/' : character;
		}
		return url;
	}

	generated_script_t& script_for(memory::vector<generated_script_t>& scripts, std::string_view source_file) {
		const memory::string url = to_script_url(source_file);
		for (generated_script_t& script : scripts) {
			if (script.url == url) {
				return script;
			}
		}
		scripts.push_back(generated_script_t { url, memory::string {}, {}, {} });
		return scripts.back();
	}

	/* `name` becomes `function (scope) { return <expr>; }`; omitted when the trigger is not present
	 * (e.g. an optional `potential`). A statement body instead of an arrow expression matters for
	 * debugging: QuickJS emits its breakpoint opcodes at statement boundaries, so `(scope) => (expr)`
	 * would leave the whole condition on the `var` line, which only runs at load time. */
	void append_condition_function(
		generated_script_t& script, memory::string const& name, ConditionScript const& source
	) {
		if (source.is_empty()) {
			return;
		}
		ConditionNode const& root = source.get_condition_root();
		script.source += "function ";
		script.source += name;
		script.source += "(scope) {\n\treturn ";
		script.source += ScriptCodeGenerator::generate_condition(root);
		script.source += ";\n}\n";
		script.condition_entries.emplace_back(&root, name);
	}

	/* `name` becomes a `function (scope) { ... }` whose body is the generated statements. */
	void append_effect_function(generated_script_t& script, memory::string const& name, EffectScript const& source) {
		memory::vector<EffectNode> const& root = source.get_effect_root();
		if (root.empty()) {
			return;
		}
		script.source += "function ";
		script.source += name;
		script.source += "(scope) {\n";
		for (EffectNode const& node : root) {
			script.source += ScriptCodeGenerator::generate_effect(node, "\t");
		}
		script.source += "}\n";
		script.effect_entries.emplace_back(root.data(), name);
	}

	/* One JS script per decisions/events .txt file. Everything in it is a function declaration, so
	 * evaluating it during session setup defines the entry points without running any game logic.
	 * `mean_time_to_happen`, `ai_will_do` and `ai_chance` weights stay on the native path: they have no
	 * JS codegen yet and the dispatcher falls back for them automatically. */
	memory::vector<generated_script_t> generate_definition_scripts(DefinitionManager const& definition_manager) {
		memory::vector<generated_script_t> scripts;

		for (Decision const& decision : definition_manager.get_decision_manager().get_decisions()) {
			if (decision.get_source_file().empty()) {
				continue;
			}
			generated_script_t& script = script_for(scripts, decision.get_source_file());
			const memory::string prefix =
				memory::fmt::format("__ov_decision_{}_", to_js_identifier(decision.get_identifier()));
			script.source += "// decision: ";
			script.source += decision.get_identifier();
			script.source += '\n';
			append_condition_function(script, prefix + "potential", decision.get_potential());
			append_condition_function(script, prefix + "allow", decision.get_allow());
			append_effect_function(script, prefix + "effect", decision.get_effect());
			script.source += '\n';
		}

		for (Event const& event : definition_manager.get_event_manager().get_events()) {
			if (event.get_source_file().empty()) {
				continue;
			}
			generated_script_t& script = script_for(scripts, event.get_source_file());
			const memory::string prefix = memory::fmt::format("__ov_event_{}_", to_js_identifier(event.get_identifier()));
			script.source += "// event: ";
			script.source += event.get_identifier();
			script.source += '\n';
			append_condition_function(script, prefix + "trigger", event.get_trigger());
			append_effect_function(script, prefix + "immediate", event.get_immediate());
			for (Event::EventOption const& option : event.get_options()) {
				memory::string option_prefix = prefix;
				option_prefix += "option_";
				option_prefix += to_js_identifier(option.get_name());
				append_effect_function(script, option_prefix + "_effect", option.get_effect());
			}
			script.source += '\n';
		}

		return scripts;
	}

	/* Reads a generated entry point off the JS global object; JS_UNDEFINED when it is missing or was not
	 * a function (which is when the dispatcher must fall back to the native interpreter). */
	JSValue take_global_function(JSContext* context, JSValueConst global, memory::string const& name) {
		JSValue const value = JS_GetPropertyStr(context, global, name.c_str());
		if (JS_IsFunction(context, value)) {
			return value;
		}
		JS_FreeValue(context, value);
		return JS_UNDEFINED;
	}
}

bool ScriptEngine::register_script(std::string_view url, std::string_view source) {
	if (impl->context == nullptr) {
		return false;
	}

	const std::string filename { url };
	JSValue const compiled = JS_Eval(
		impl->context, source.data(), source.size(), filename.c_str(),
		JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY
	);
	if (JS_IsException(compiled)) {
		return log_exception(impl->context, filename);
	}

	JSValue const result = JS_EvalFunction(impl->context, compiled);
	if (JS_IsException(result)) {
		JS_FreeValue(impl->context, result);
		return log_exception(impl->context, filename);
	}
	JS_FreeValue(impl->context, result);

	impl->script_urls.emplace_back(url);
#ifdef OPENVIC_SCRIPTING_QUICKJS_CDP
	/* Publish once per URL: recompiling for breakpoints re-registers the same sources, and DevTools must
	 * not end up with duplicate entries. */
	if (impl->cdp != nullptr && impl->published_script_urls.insert(filename).second) {
		impl->cdp->add_script(url, source);
	}
#endif
	return true;
}

bool ScriptEngine::register_definition_scripts() {
	const DefinitionManager* const definition_manager = get_definition_manager();
	if (definition_manager == nullptr || impl->context == nullptr) {
		return false;
	}

	/* Idempotent: attaching the debugger recompiles the scripts so QuickJS emits breakpoint
	 * instrumentation (only code parsed after JS_SetDebugTraceHandler is instrumented), so drop the
	 * previous entry points first. */
	impl->clear_cached_functions();
	impl->script_urls.clear();

	const memory::vector<generated_script_t> scripts = generate_definition_scripts(*definition_manager);

	bool ret = true;
	std::size_t registered = 0;
	std::size_t entry_points = 0;
	for (generated_script_t const& script : scripts) {
		if (!register_script(script.url, script.source)) {
			ret = false;
			continue;
		}
		++registered;

		JSValue const global = JS_GetGlobalObject(impl->context);
		const auto cache_entry = [this, global, &entry_points](auto& functions, void const* root, memory::string const& name) {
			const JSValue function = take_global_function(impl->context, global, name);
			if (!JS_IsFunction(impl->context, function)) {
				return;
			}
			if (functions.emplace(root, function).second) {
				++entry_points;
			} else {
				JS_FreeValue(impl->context, function);
			}
		};
		for (std::pair<void const*, memory::string> const& entry : script.condition_entries) {
			cache_entry(impl->condition_functions, entry.first, entry.second);
		}
		for (std::pair<void const*, memory::string> const& entry : script.effect_entries) {
			cache_entry(impl->effect_functions, entry.first, entry.second);
		}
		JS_FreeValue(impl->context, global);
	}

	SPDLOG_INFO(
		"JS frontend: {} entry points registered from {} scripts ({} generated)", entry_points, registered,
		scripts.size()
	);
	return ret;
}

ScriptJsDispatcher* ScriptEngine::get_js_dispatcher() const {
	return impl->js_dispatcher.get();
}

memory::vector<memory::string> ScriptEngine::get_script_urls() const {
	return impl->script_urls;
}

#ifdef OPENVIC_SCRIPTING_QUICKJS_CDP
bool ScriptEngine::start_debug_server(std::uint16_t port) {
	if (impl->context == nullptr) {
		return false;
	}
	if (impl->cdp == nullptr) {
		impl->cdp = std::make_unique<ScriptCdpServer>();
		/* Must precede compilation: QuickJS only emits statement-boundary debug opcodes for code parsed
		 * after a trace handler is installed, so the scripts are recompiled here. */
		impl->cdp->attach_context(impl->context);
		if (!register_definition_scripts()) {
			spdlog::warn_s("Script debugger: some definition scripts failed to generate/compile");
		}
	}
	return impl->cdp->start(port);
}

void ScriptEngine::stop_debug_server() {
	if (impl->cdp != nullptr) {
		impl->cdp->stop();
	}
}

bool ScriptEngine::is_debug_server_running() const {
	return impl->cdp != nullptr && impl->cdp->is_listening();
}

std::uint16_t ScriptEngine::get_debug_server_port() const {
	return impl->cdp != nullptr ? impl->cdp->get_port() : 0;
}

#endif
#endif
