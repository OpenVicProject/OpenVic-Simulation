#include "ScriptCodeGenerator.hpp"

#include <string_view>
#include <variant>

#include "openvic-simulation/core/memory/Formatting.hpp"
#include "openvic-simulation/utility/Logger.hpp"

using namespace OpenVic;

namespace {
	memory::string escape_string(std::string_view text) {
		memory::string escaped;
		escaped.reserve(text.size());
		for (char character : text) {
			if (character == '"' || character == '\\') {
				escaped += '\\';
			}
			escaped += character;
		}
		return escaped;
	}

	memory::string quote(std::string_view text) {
		return memory::fmt::format("\"{}\"", escape_string(text));
	}

	memory::string condition_value_literal(ConditionNode const& node) {
		ConditionNode::value_t const& value = node.get_value();
		if (ConditionNode::boolean_t const* boolean = std::get_if<ConditionNode::boolean_t>(&value)) {
			return *boolean ? "true" : "false";
		}
		if (ConditionNode::integer_t const* integer = std::get_if<ConditionNode::integer_t>(&value)) {
			return memory::fmt::format("{}", *integer);
		}
		if (ConditionNode::real_t const* real = std::get_if<ConditionNode::real_t>(&value)) {
			return memory::fmt::format("OV.fx({})", static_cast<int64_t>(real->get_raw_value()));
		}
		if (ConditionNode::string_t const* text = std::get_if<ConditionNode::string_t>(&value)) {
			return quote(*text);
		}
		if (ConditionNode::identifier_real_t const* pair = std::get_if<ConditionNode::identifier_real_t>(&value)) {
			return memory::fmt::format(
				"{{ id: {}, value: OV.fx({}) }}", quote(pair->first),
				static_cast<int64_t>(pair->second.get_raw_value())
			);
		}
		return "null";
	}

	memory::string effect_value_literal(EffectNode const& node) {
		EffectNode::value_t const& value = node.get_value();
		if (EffectNode::boolean_t const* boolean = std::get_if<EffectNode::boolean_t>(&value)) {
			return *boolean ? "true" : "false";
		}
		if (EffectNode::integer_t const* integer = std::get_if<EffectNode::integer_t>(&value)) {
			return memory::fmt::format("{}", *integer);
		}
		if (EffectNode::real_t const* real = std::get_if<EffectNode::real_t>(&value)) {
			return memory::fmt::format("OV.fx({})", static_cast<int64_t>(real->get_raw_value()));
		}
		if (EffectNode::string_t const* text = std::get_if<EffectNode::string_t>(&value)) {
			return quote(*text);
		}
		return "null";
	}

	bool is_scope_group(std::string_view identifier) {
		return identifier == "FROM" || identifier.starts_with("any_") || identifier.starts_with("random_")
			|| identifier == "capital_scope" || identifier == "owner" || identifier == "controller"
			|| identifier == "state_scope";
	}
}

memory::string ScriptCodeGenerator::generate_condition(ConditionNode const& node) {
	if (!node.is_valid()) {
		return "false";
	}
	Condition const* const condition = node.get_condition();
	if (condition == nullptr) {
		return "false";
	}

	if (condition->value_type == value_type_t::GROUP) {
		ConditionNode::condition_list_t const* const children =
			std::get_if<ConditionNode::condition_list_t>(&node.get_value());
		if (children == nullptr) {
			return "false";
		}

		const auto join = [children](std::string_view separator) {
			memory::string joined;
			for (size_t index = 0; index < children->size(); ++index) {
				if (index > 0) {
					joined += separator;
				}
				joined += generate_condition((*children)[index]);
			}
			return joined;
		};

		const std::string_view identifier = condition->get_identifier();
		if (identifier == "NOT") {
			return memory::fmt::format("!({})", join(" && "));
		}
		if (identifier == "OR") {
			return children->empty() ? "false" : memory::fmt::format("({})", join(" || "));
		}
		if (identifier == "AND" || identifier == "THIS") {
			return children->empty() ? "true" : memory::fmt::format("({})", join(" && "));
		}
		if (identifier == "FROM") {
			return memory::fmt::format("OV.from((scope) => {})", join(" && "));
		}
		if (identifier.starts_with("all_")) {
			return memory::fmt::format("OV.scopeAll({}, (scope) => {})", quote(identifier), join(" && "));
		}
		if (is_scope_group(identifier) || condition->scope_change != scope_type_t::NO_SCOPE) {
			return memory::fmt::format("OV.scope({}, (scope) => {})", quote(identifier), join(" && "));
		}

		spdlog::warn_s("Code generation does not support group condition {}", identifier);
		return "false";
	}

	if (condition->evaluator == nullptr) {
		spdlog::warn_s(
			"Code generation skipped condition {} which has no native evaluator", condition->get_identifier()
		);
		return "false";
	}

	/* COMPLEX pair values (e.g. `upper_house = { ideology = x value = y }`) are passed as two
	 * arguments: the identifier and the raw fixed-point value. */
	if (const ConditionNode::identifier_real_t* pair = std::get_if<ConditionNode::identifier_real_t>(&node.get_value())) {
		return memory::fmt::format(
			"OV.c({}, {}, OV.fx({}))", quote(condition->get_identifier()), quote(pair->first),
			static_cast<int64_t>(pair->second.get_raw_value())
		);
	}

	return memory::fmt::format("OV.c({}, {})", quote(condition->get_identifier()), condition_value_literal(node));
}

memory::string ScriptCodeGenerator::generate_condition_function(ConditionNode const& node) {
	return memory::fmt::format("(scope) => {}", generate_condition(node));
}

memory::string ScriptCodeGenerator::generate_effect(EffectNode const& node, std::string_view indent) {
	if (!node.is_valid()) {
		return {};
	}

	/* Event-target scope: same shape as a scope link, resolved by name at runtime. */
	if (!node.get_event_target_key().empty()) {
		const memory::string branch_indent = memory::fmt::format("{}  ", indent);
		memory::string children;
		for (std::pair<EffectNode::string_t, EffectNode> const& entry : node.get_entries()) {
			if (entry.second.get_effect() != nullptr || !entry.second.get_event_target_key().empty()) {
				children += generate_effect(entry.second, branch_indent);
			}
		}
		if (node.has_condition_limit_set()) {
			children = memory::fmt::format(
				"{}if ({}) {{\n{}{}}}\n", branch_indent, generate_condition(node.get_condition_limit()), children,
				branch_indent
			);
		}
		return memory::fmt::format(
			"{}OV.eScope({}, (scope) => {{\n{}{}}});\n", indent, quote(node.get_event_target_key()), children,
			indent
		);
	}

	Effect const* const effect = node.get_effect();
	if (effect == nullptr) {
		return {};
	}

	const std::string_view identifier = effect->get_identifier();
	const memory::string inner_indent = memory::fmt::format("{}  ", indent);

	const auto generate_children = [](EffectNode const& parent, std::string_view child_indent) {
		memory::string children;
		for (std::pair<EffectNode::string_t, EffectNode> const& entry : parent.get_entries()) {
			if (entry.second.get_effect() != nullptr || !entry.second.get_event_target_key().empty()) {
				children += generate_effect(entry.second, child_indent);
			}
		}
		return children;
	};

	/* A `limit` on a scope-link effect filters the elements, so it lives inside the lambda; on other
	 * effects it guards the effect itself. */
	const auto guard = [&node](memory::string content, std::string_view guard_indent) {
		if (!node.has_condition_limit_set()) {
			return content;
		}
		return memory::fmt::format(
			"{}if ({}) {{\n{}{}}}\n", guard_indent, generate_condition(node.get_condition_limit()), content, guard_indent
		);
	};

	if (identifier == "hidden_effect" || identifier == "THIS") {
		return guard(generate_children(node, indent), indent);
	}
	/* `random_list`: entries are `<integer weight> = { <effects> }`; emit a weighted branch call so the
	 * host picks exactly one branch deterministically via its RNG. */
	if (identifier == "random_list") {
		memory::string branches;
		for (std::pair<EffectNode::string_t, EffectNode> const& entry : node.get_entries()) {
			if (!branches.empty()) {
				branches += ", ";
			}
			branches += memory::fmt::format(
				"{}, (scope) => {{\n{}{}}}", entry.first, generate_children(entry.second, inner_indent),
				inner_indent
			);
		}
		if (branches.empty()) {
			return {};
		}
		return guard(memory::fmt::format("{}OV.eRandomList({});\n", indent, branches), indent);
	}
	if (is_scope_group(identifier) || effect->scope_change != scope_type_t::NO_SCOPE) {
		return memory::fmt::format(
			"{}OV.eScope({}, (scope) => {{\n{}{}}});\n", indent, quote(identifier),
			guard(generate_children(node, inner_indent), inner_indent), indent
		);
	}

	memory::string content = memory::fmt::format("{}OV.e({}", indent, quote(identifier));
	if (node.has_value_set()) {
		content += memory::fmt::format(", {}", effect_value_literal(node));
	} else {
		/* Parameters are emitted as flat key/value argument pairs so the host never has to introspect
		 * JS objects. */
		for (std::pair<EffectNode::string_t, EffectNode> const& entry : node.get_entries()) {
			if (entry.second.get_effect() != nullptr || !entry.second.has_value_set()) {
				continue;
			}
			content += memory::fmt::format(", {}, {}", quote(entry.first), effect_value_literal(entry.second));
		}
	}
	content += ");\n";

	return guard(std::move(content), indent);
}

memory::string ScriptCodeGenerator::generate_effect_script(memory::vector<EffectNode> const& nodes) {
	memory::string script;
	for (EffectNode const& node : nodes) {
		script += generate_effect(node);
	}
	return script;
}
