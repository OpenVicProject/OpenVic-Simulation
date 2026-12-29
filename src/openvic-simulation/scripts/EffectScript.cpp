#include "EffectScript.hpp"

#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/scripts/ScriptExecutionContext.hpp"
#include "openvic-simulation/scripts/ScriptJsDispatcher.hpp"
#include "openvic-simulation/scripts/ScriptManager.hpp"

using namespace OpenVic;
using namespace OpenVic::NodeTools;

EffectScript::EffectScript(scope_type_t new_scope) : scope { new_scope } {}

bool EffectScript::_parse_script(std::span<const ast::NodeCPtr> nodes, DefinitionManager const& definition_manager) {
	/* `save_event_target_as = <name>` makes `<name>` usable as a scope key later in the same script, so
	 * collect the saved names before parsing: unknown dictionary keys matching one become event-target
	 * scopes instead of being treated as inline parameters. */
	memory::vector<memory::string> event_target_names;
	/* Recursively walk the node tree (saves can sit inside scope bodies). */
	const auto collect_targets = [&event_target_names](auto&& self, ast::NodeCPtr node) -> void {
		const ast::ListValue* const list = dryad::node_try_cast<ast::ListValue>(node);
		if (list == nullptr) {
			return;
		}
		for (ast::Statement const* statement : list->statements()) {
			dryad::visit_node(
				statement,
				[&event_target_names, &self](ast::AssignStatement const* assign) {
					const ast::FlatValue* const key = dryad::node_try_cast<ast::FlatValue>(assign->left());
					if (key != nullptr && key->value() && key->value().view() == "save_event_target_as") {
						const ast::FlatValue* const name = dryad::node_try_cast<ast::FlatValue>(assign->right());
						if (name != nullptr && name->value()) {
							event_target_names.emplace_back(name->value().view());
						}
					}
					self(self, assign->right());
				},
				[&self](ast::ValueStatement const* value) { self(self, value->value()); }
			);
		}
	};
	for (ast::NodeCPtr const node : nodes) {
		collect_targets(collect_targets, node);
	}
	memory::vector<std::string_view> event_target_name_views;
	for (memory::string const& name : event_target_names) {
		event_target_name_views.emplace_back(name);
	}

	return definition_manager.get_script_manager().get_effect_manager().expect_effect_script(
		definition_manager, scope, nodes, move_variable_callback(effect_root), event_target_name_views
	);
}

bool EffectScript::execute(ScriptExecutionContext& context) const {
	/* Remember the scope the script runs in so parameters such as `relation = { who = THIS }` resolve
	 * against the event's country rather than whichever scope a scope link pushed last. Only the
	 * outermost script establishes it; a nested script inherits the existing root scope. */
	if (ScriptExecutionContext::is_null_scope(context.root_scope)) {
		context.root_scope = context.this_scope;
	}
	/* Converted PDX -> JS is the primary path; the native IR walk is the fallback for scripts the
	 * frontend could not generate and for builds without QuickJS. */
	if (context.js_dispatcher != nullptr && !effect_root.empty()) {
		bool result = false;
		if (context.js_dispatcher->execute_effect(effect_root.data(), context, result)) {
			return result;
		}
	}
	bool ret = true;
	for (EffectNode const& effect_node : effect_root) {
		ret &= effect_node.execute(context);
	}
	return ret;
}
