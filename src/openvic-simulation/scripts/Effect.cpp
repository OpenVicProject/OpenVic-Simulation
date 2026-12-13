#include "Effect.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>

#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/InstanceManager.hpp"
#include "openvic-simulation/core/object/FixedPoint/String.hpp"
#include "openvic-simulation/core/string/CharConv.hpp"
#include "openvic-simulation/country/CountryInstance.hpp"
#include "openvic-simulation/diplomacy/CountryRelation.hpp"
#include "openvic-simulation/map/MapInstance.hpp"
#include "openvic-simulation/map/ProvinceInstance.hpp"
#include "openvic-simulation/map/State.hpp"
#include "openvic-simulation/misc/Event.hpp"
#include "openvic-simulation/military/LeaderTrait.hpp"
#include "openvic-simulation/modifier/Modifier.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"
#include "openvic-simulation/population/Culture.hpp"
#include "openvic-simulation/population/Pop.hpp"
#include "openvic-simulation/population/PopType.hpp"
#include "openvic-simulation/politics/Reform.hpp"
#include "openvic-simulation/types/UnitBranchType.hpp"
#include "openvic-simulation/scripts/ScriptExecutionContext.hpp"
#include "openvic-simulation/scripts/ScriptManager.hpp"
#include "openvic-simulation/utility/Logger.hpp"

using namespace OpenVic;
using namespace OpenVic::NodeTools;

using enum scope_type_t;

namespace {
	struct effect_entry_t {
		std::string_view identifier;
		scope_type_t scope;
		scope_type_t scope_change;
		std::span<EffectParameter const> parameters {};
	};

	/* Parameter schemas for the effects whose bodies are validated at parse time. */
	constexpr EffectParameter COUNTRY_EVENT_PARAMETERS[] = {
		{ "id", effect_parameter_type_t::INTEGER, true },
		{ "days", effect_parameter_type_t::INTEGER, false },
	};
	constexpr EffectParameter RELATION_PARAMETERS[] = {
		{ "who", effect_parameter_type_t::IDENTIFIER, true },
		{ "value", effect_parameter_type_t::INTEGER, true },
	};
	constexpr EffectParameter UPPER_HOUSE_PARAMETERS[] = {
		{ "ideology", effect_parameter_type_t::IDENTIFIER, true },
		{ "value", effect_parameter_type_t::REAL, true },
	};
	constexpr EffectParameter IDEOLOGY_PARAMETERS[] = {
		{ "value", effect_parameter_type_t::IDENTIFIER, true },
		{ "factor", effect_parameter_type_t::REAL, true },
	};
	constexpr EffectParameter SCALED_PARAMETERS[] = {
		{ "ideology", effect_parameter_type_t::IDENTIFIER, false },
		{ "issue", effect_parameter_type_t::IDENTIFIER, false },
		{ "factor", effect_parameter_type_t::REAL, true },
	};
	constexpr EffectParameter MODIFIER_PARAMETERS[] = {
		{ "name", effect_parameter_type_t::IDENTIFIER, true },
		{ "duration", effect_parameter_type_t::INTEGER, false },
	};
	constexpr EffectParameter VARIABLE_PARAMETERS[] = {
		{ "which", effect_parameter_type_t::IDENTIFIER, true },
		{ "value", effect_parameter_type_t::REAL, true },
	};
	constexpr EffectParameter DIPLOMATIC_INFLUENCE_PARAMETERS[] = {
		{ "who", effect_parameter_type_t::IDENTIFIER, true },
		{ "value", effect_parameter_type_t::INTEGER, true },
	};

	/* Keys that legitimately appear in effect dictionaries but are not effect keywords: event option
	 * siblings, dynamic scope keys (province ids, country tags, TAG_id event targets), definition-keyed
	 * scopes (pop types, goods) and condition identifiers reached in effect position. They are logged
	 * separately once the IR models dynamic scopes; they are not unknown effects. */
	bool is_ignorable_effect_key(DefinitionManager const& definition_manager, std::string_view key) {
		if (key.empty() || key == "name" || key == "ai_chance") {
			return true;
		}

		const auto all_digits = [](std::string_view text) {
			return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) {
				return c >= '0' && c <= '9';
			});
		};
		if (all_digits(key)) {
			return true;
		}
		if (key.size() <= 4 && std::all_of(key.begin(), key.end(), [](char c) { return c >= 'A' && c <= 'Z'; })) {
			return true;
		}
		if (key.size() > 4 && key[3] == '_' && all_digits(key.substr(4))) {
			return true;
		}

		if (definition_manager.get_pop_manager().get_pop_type_by_identifier(key) != nullptr) {
			return true;
		}
		if (definition_manager.get_economy_manager().get_good_definition_manager()
				.get_good_definition_by_identifier(key) != nullptr) {
			return true;
		}
		if (definition_manager.get_country_definition_manager().get_country_definition_by_identifier(key) != nullptr) {
			return true;
		}
		if (definition_manager.get_script_manager().get_condition_manager().get_condition_by_identifier(key) != nullptr) {
			return true;
		}
		if (key == "years_of_research") {
			return true;
		}
		return false;
	}

	void validate_effect_parameters(Effect const& effect, EffectNode const& node);

	/* Effects known to the parser. `scope_change != NO_SCOPE` marks scope-link effects whose children
	 * run in a different scope. Effects not listed here are treated as inline parameters inside an
	 * effect body (and logged when executed). Effects with a parameter schema have their bodies
	 * validated at parse time. */
	constexpr effect_entry_t EFFECTS[] = {
		/* Scope-link effects: the body runs in the linked scope(s). */
		{ "THIS", COUNTRY, THIS },
		{ "FROM", COUNTRY, FROM },
		{ "any_pop", COUNTRY, POP },
		{ "any_owned_province", COUNTRY, PROVINCE },
		{ "any_state", COUNTRY, STATE },
		{ "random_pop", COUNTRY, POP },
		{ "random_owned_province", COUNTRY, PROVINCE },
		{ "random_state", COUNTRY, STATE },
		{ "capital_scope", COUNTRY, PROVINCE },
		{ "owner", PROVINCE, COUNTRY },
		{ "controller", PROVINCE, COUNTRY },
		{ "state_scope", PROVINCE, STATE },
		{ "location", POP, PROVINCE },
		{ "capital", COUNTRY, PROVINCE },
		{ "sphere_owner", COUNTRY, COUNTRY },
		{ "poor_strata", COUNTRY, POP },
		{ "middle_strata", COUNTRY, POP },
		{ "rich_strata", COUNTRY, POP },
		{ "any_country", COUNTRY, COUNTRY },
		{ "random_country", COUNTRY, COUNTRY },
		{ "any_neighbor_country", COUNTRY, COUNTRY },
		{ "random_neighbor_country", COUNTRY, COUNTRY },
		{ "any_greater_power", COUNTRY, COUNTRY },
		{ "random_greater_power", COUNTRY, COUNTRY },
		{ "any_owned", COUNTRY, PROVINCE },
		{ "random_owned", COUNTRY, PROVINCE },
		{ "random_province", COUNTRY, PROVINCE },
		{ "all_core", COUNTRY, PROVINCE },
		{ "country", COUNTRY, COUNTRY },

		/* Pop effects (inside any_pop/random_pop/strata scope links). */
		{ "militancy", POP, NO_SCOPE },
		{ "consciousness", POP, NO_SCOPE },
		{ "ideology", POP, NO_SCOPE, IDEOLOGY_PARAMETERS },
		{ "scaled_militancy", POP, NO_SCOPE, SCALED_PARAMETERS },
		{ "scaled_consciousness", POP, NO_SCOPE, SCALED_PARAMETERS },

		/* Country effects. */
		{ "set_country_flag", COUNTRY, NO_SCOPE },
		{ "clr_country_flag", COUNTRY, NO_SCOPE },
		{ "set_global_flag", COUNTRY, NO_SCOPE },
		{ "clr_global_flag", COUNTRY, NO_SCOPE },
		{ "prestige", COUNTRY, NO_SCOPE },
		{ "leadership", COUNTRY, NO_SCOPE },
		{ "badboy", COUNTRY, NO_SCOPE },
		{ "money", COUNTRY, NO_SCOPE },
		{ "treasury", COUNTRY, NO_SCOPE },
		{ "war_exhaustion", COUNTRY, NO_SCOPE },
		{ "plurality", COUNTRY, NO_SCOPE },
		{ "upper_house", COUNTRY, NO_SCOPE, UPPER_HOUSE_PARAMETERS },
		{ "political_reform", COUNTRY, NO_SCOPE },
		{ "social_reform", COUNTRY, NO_SCOPE },
		{ "change_tag", COUNTRY, NO_SCOPE },
		{ "country_event", COUNTRY, NO_SCOPE, COUNTRY_EVENT_PARAMETERS },
		{ "province_event", COUNTRY, NO_SCOPE, COUNTRY_EVENT_PARAMETERS },
		{ "add_country_modifier", COUNTRY, NO_SCOPE, MODIFIER_PARAMETERS },
		{ "remove_country_modifier", COUNTRY, NO_SCOPE },
		{ "add_core", COUNTRY, NO_SCOPE },
		{ "remove_core", COUNTRY, NO_SCOPE },
		{ "add_accepted_culture", COUNTRY, NO_SCOPE },
		{ "remove_accepted_culture", COUNTRY, NO_SCOPE },
		{ "diplomatic_influence", COUNTRY, NO_SCOPE, DIPLOMATIC_INFLUENCE_PARAMETERS },
		{ "relation", COUNTRY, NO_SCOPE, RELATION_PARAMETERS },
		{ "leave_alliance", COUNTRY, NO_SCOPE },
		{ "add_casus_belli", COUNTRY, NO_SCOPE },
		{ "remove_casus_belli", COUNTRY, NO_SCOPE },
		{ "war", COUNTRY, NO_SCOPE },
		{ "make_civilized", COUNTRY, NO_SCOPE },
		{ "inherit", COUNTRY, NO_SCOPE },
		{ "release", COUNTRY, NO_SCOPE },
		{ "release_vassal", COUNTRY, NO_SCOPE },
		{ "satellite", COUNTRY, NO_SCOPE },
		{ "random_list", COUNTRY, NO_SCOPE },
		{ "hidden_effect", COUNTRY, NO_SCOPE },
		{ "save_event_target_as", COUNTRY, NO_SCOPE },
		{ "set_government", COUNTRY, NO_SCOPE },
		{ "change_ideology", COUNTRY, NO_SCOPE },
		{ "secede_province", PROVINCE, NO_SCOPE },
		{ "activate_technology", COUNTRY, NO_SCOPE },
		{ "add_crisis_interest", COUNTRY, NO_SCOPE },
		{ "add_crisis_temperature", COUNTRY, NO_SCOPE },
		{ "add_tax_relative_income", COUNTRY, NO_SCOPE },
		{ "add_war_goal", COUNTRY, NO_SCOPE },
		{ "annex_to", COUNTRY, NO_SCOPE },
		{ "build_factory_in_capital_state", COUNTRY, NO_SCOPE },
		{ "build_fort_in_capital", COUNTRY, NO_SCOPE },
		{ "build_railway_in_capital", COUNTRY, NO_SCOPE },
		{ "change_tag_no_core_switch", COUNTRY, NO_SCOPE },
		{ "define_general", COUNTRY, NO_SCOPE },
		{ "enable_canal", COUNTRY, NO_SCOPE },
		{ "enable_ideology", COUNTRY, NO_SCOPE },
		{ "flashpoint_tension", STATE, NO_SCOPE },
		{ "modify_relation", COUNTRY, NO_SCOPE },
		{ "move_issue_percentage", COUNTRY, NO_SCOPE },
		{ "nationalize", COUNTRY, NO_SCOPE },
		{ "remove_random_economic_reforms", COUNTRY, NO_SCOPE },
		{ "remove_random_military_reforms", COUNTRY, NO_SCOPE },
		{ "economic_reform", COUNTRY, NO_SCOPE },
		{ "military_reform", COUNTRY, NO_SCOPE },
		{ "prestige_factor", COUNTRY, NO_SCOPE },
		{ "set_variable", COUNTRY, NO_SCOPE, VARIABLE_PARAMETERS },
		{ "add_variable", COUNTRY, NO_SCOPE, VARIABLE_PARAMETERS },
		{ "subtract_variable", COUNTRY, NO_SCOPE, VARIABLE_PARAMETERS },
		{ "multiply_variable", COUNTRY, NO_SCOPE, VARIABLE_PARAMETERS },
		{ "divide_variable", COUNTRY, NO_SCOPE, VARIABLE_PARAMETERS },

		/* Province effects. */
		{ "add_province_modifier", PROVINCE, NO_SCOPE, MODIFIER_PARAMETERS },
		{ "remove_province_modifier", PROVINCE, NO_SCOPE },
		{ "trade_goods", PROVINCE, NO_SCOPE },
		{ "life_rating", PROVINCE, NO_SCOPE },
		{ "add_crime", PROVINCE, NO_SCOPE },
		{ "fort", PROVINCE, NO_SCOPE },
		{ "sub_unit", PROVINCE, NO_SCOPE },
		{ "set_province_flag", PROVINCE, NO_SCOPE },
		{ "clr_province_flag", PROVINCE, NO_SCOPE },
		{ "change_province_name", PROVINCE, NO_SCOPE },
		{ "flashmap", PROVINCE, NO_SCOPE },
		{ "reduce_pop", PROVINCE, NO_SCOPE },
		{ "change_region_name", STATE, NO_SCOPE },
		{ "move_pop", POP, NO_SCOPE },
		{ "infrastructure", PROVINCE, NO_SCOPE },
	};
}

Effect::Effect(
	std::string_view new_identifier, scope_type_t new_scope, scope_type_t new_scope_change,
	std::span<EffectParameter const> new_parameters
) : HasIdentifier { new_identifier }, scope { new_scope }, scope_change { new_scope_change },
	parameters { new_parameters } {}

bool EffectManager::add_effect(
	std::string_view identifier, scope_type_t scope, scope_type_t scope_change,
	std::span<EffectParameter const> parameters
) {
	if (identifier.empty()) {
		spdlog::error_s("Invalid effect identifier - empty!");
		return false;
	}
	if (scope == NO_SCOPE || scope > MAX_SCOPE) {
		spdlog::error_s("Effect {} has invalid scope: {}", identifier, static_cast<uint64_t>(scope));
		return false;
	}
	return effects.emplace_item(identifier, duplicate_warning_callback, identifier, scope, scope_change, parameters);
}

bool EffectManager::setup_effects(DefinitionManager const& definition_manager) {
	bool ret = true;
	for (effect_entry_t const& entry : EFFECTS) {
		ret &= add_effect(entry.identifier, entry.scope, entry.scope_change, entry.parameters);
	}
	/* Country tags are scope keys too (`USA_1 = { ... }`): the body runs in that country's scope. */
	for (CountryDefinition const& country_definition :
		 definition_manager.get_country_definition_manager().get_country_definitions()) {
		ret &= add_effect(country_definition.get_identifier(), COUNTRY, COUNTRY);
	}
	/* Pop types (`farmers = { militancy = -2 }`) and province ids (`250 = { ... }`) are scope keys as
	 * well; without these registrations their bodies would parse as anonymous parameters and be
	 * silently dropped. */
	for (PopType const& pop_type : definition_manager.get_pop_manager().get_pop_types()) {
		ret &= add_effect(pop_type.get_identifier(), COUNTRY, POP);
	}
	for (std::string_view const& province_identifier :
		 definition_manager.get_map_definition().get_province_definition_identifiers()) {
		ret &= add_effect(province_identifier, COUNTRY, PROVINCE);
	}
	lock_effects();
	return ret;
}

namespace {
	/* Walks `key = value` statements of a dictionary node in script order. */
	template<typename _Entry>
	bool for_each_dictionary_entry(ast::NodeCPtr node, _Entry&& entry) {
		const ast::ListValue* list = dryad::node_try_cast<ast::ListValue>(node);
		if (list == nullptr) {
			return false;
		}
		bool ret = true;
		for (ast::Statement const* statement : list->statements()) {
			dryad::visit_node(
				statement,
				[&entry, &ret](ast::AssignStatement const* assign) {
					const ast::FlatValue* key_node = dryad::node_try_cast<ast::FlatValue>(assign->left());
					if (key_node == nullptr || !key_node->value()) {
						ret = false;
						return;
					}
					ret &= entry(key_node->value().view(), assign->right());
				},
				[&entry, &ret](ast::ValueStatement const* value_statement) {
					ret &= entry(std::string_view {}, value_statement->value());
				}
			);
		}
		return ret;
	}
}

NodeTools::node_callback_t EffectManager::expect_effect_node(
	DefinitionManager const& definition_manager, scope_type_t current_scope, Effect const* effect,
	bool is_effect_position, NodeTools::callback_t<EffectNode&&> callback,
	std::span<const std::string_view> event_target_names
) const {
	return [this, &definition_manager, current_scope, effect, is_effect_position, callback, event_target_names](ast::NodeCPtr node) mutable -> bool {
		EffectNode effect_node;
		effect_node.effect = effect;

		bool ret;
		if (dryad::node_try_cast<ast::ListValue>(node) != nullptr) {
			ret = for_each_dictionary_entry(
				node,
				[this, &definition_manager, current_scope, effect, &effect_node, event_target_names](std::string_view key, ast::NodeCPtr value) -> bool {
					if (key == "limit") {
						effect_node.condition_limit_set = true;
						ast::NodeCPtr limit_node = value;
						return definition_manager.get_script_manager().get_condition_manager().expect_condition_script(
							definition_manager, current_scope, current_scope, NO_SCOPE,
							move_variable_callback(effect_node.condition_limit),
							std::span<const ast::NodeCPtr> { &limit_node, 1 }
						);
					}

					Effect const* const child_effect = get_effect_by_identifier(key);
					EffectNode child;
					/* A key saved earlier by `save_event_target_as` is a scope key, not a parameter. */
					if (child_effect == nullptr && dryad::node_try_cast<ast::ListValue>(value) != nullptr
						&& std::ranges::find(event_target_names, key) != event_target_names.end()) {
						const bool scope_ret = expect_effect_node(
							definition_manager, current_scope, nullptr, true, move_variable_callback(child),
							event_target_names
						)(value);
						child.event_target_key = EffectNode::string_t { key };
						effect_node.entries.emplace_back(EffectNode::string_t { key }, std::move(child));
						return scope_ret;
					}
					/* `random_list` entries are keyed by integer weight and hold an effect body. */
					const bool is_random_list_branch = effect != nullptr
						&& effect->get_identifier() == "random_list";
					const bool child_ret = expect_effect_node(
						definition_manager, current_scope,
						is_random_list_branch ? nullptr : child_effect,
						is_random_list_branch || child_effect != nullptr,
						move_variable_callback(child), event_target_names
					)(value);
					effect_node.entries.emplace_back(EffectNode::string_t { key }, std::move(child));
					if (!child_ret) {
						spdlog::warn_s("Failed to parse effect entry {}", key);
					} else if (child_effect == nullptr) {
						/* Inside bodies whose children are effects (scope links, hidden_effect, THIS/FROM),
						 * an unregistered key is an effect we cannot run yet - never a silent drop. */
						const bool children_are_effects = effect != nullptr
							&& (effect->scope_change != NO_SCOPE || effect->get_identifier() == "hidden_effect"
								|| effect->get_identifier() == "THIS" || effect->get_identifier() == "FROM");
						if (children_are_effects && !key.empty() && (key.front() < '0' || key.front() > '9')
							&& !is_ignorable_effect_key(definition_manager, key)) {
							spdlog::warn_s(
								"Unknown effect {} inside {}{}", key, effect->get_identifier(),
								effect->scope_change != NO_SCOPE ? " (scope body)" : ""
							);
						}
					}
					return child_ret;
				}
			);
			if (ret && effect != nullptr) {
				validate_effect_parameters(*effect, effect_node);
			}
		} else {
			const ast::FlatValue* flat = dryad::node_try_cast<ast::FlatValue>(node);
			ret = false;
			if (flat != nullptr && flat->value()) {
				std::string_view const text = flat->value().view();
				EffectNode::value_t& value = effect_node.value;
				if (text == "yes" || text == "no") {
					value.emplace<EffectNode::boolean_t>(text == "yes");
					ret = true;
				} else {
					uint64_t integer = 0;
					fixed_point_t real = 0;
					/* Decimal literals must go through the fixed-point parser first: the integer parser
					 * accepts a numeric prefix, so `0.1` would otherwise become the integer 0. */
					const bool looks_real = text.find('.') != std::string_view::npos;
					if (!looks_real && string_to_uint64(text, integer).ec == std::errc {}) {
						value.emplace<EffectNode::integer_t>(integer);
						ret = true;
					} else if (fp::from_chars(real, text.data(), text.data() + text.size()).ec == std::errc {}) {
						value.emplace<EffectNode::real_t>(real);
						ret = true;
					} else if (string_to_uint64(text, integer).ec == std::errc {}) {
						value.emplace<EffectNode::integer_t>(integer);
						ret = true;
					} else {
						value.emplace<EffectNode::string_t>(text);
						ret = true;
					}
				}
			}
			effect_node.value_set = ret;
			if (!ret) {
				spdlog::warn_s("Effect value could not be parsed");
			}
		}

		effect_node.valid = ret;
		return callback(std::move(effect_node));
	};
}

bool EffectManager::expect_effect_script(
	DefinitionManager const& definition_manager, scope_type_t scope, std::span<const ast::NodeCPtr> nodes,
	NodeTools::callback_t<memory::vector<EffectNode>&&> callback,
	std::span<const std::string_view> event_target_names
) const {
	memory::vector<EffectNode> effect_nodes;
	bool ret = true;

	const auto parse_child = [this, &definition_manager, scope, &effect_nodes, event_target_names](
								 std::string_view key, ast::NodeCPtr value
							 ) -> bool {
		Effect const* const child_effect = get_effect_by_identifier(key);
		EffectNode child;
		if (child_effect == nullptr && dryad::node_try_cast<ast::ListValue>(value) != nullptr
			&& std::ranges::find(event_target_names, key) != event_target_names.end()) {
			const bool scope_ret = expect_effect_node(
				definition_manager, scope, nullptr, true, move_variable_callback(child), event_target_names
			)(value);
			child.event_target_key = EffectNode::string_t { key };
			effect_nodes.emplace_back(std::move(child));
			return scope_ret;
		}
		const bool child_ret = expect_effect_node(
			definition_manager, scope, child_effect, child_effect != nullptr, move_variable_callback(child),
			event_target_names
		)(value);
		effect_nodes.emplace_back(std::move(child));
		if (!child_ret) {
			spdlog::warn_s("Failed to parse effect {}", key);
		} else if (child_effect == nullptr && !is_ignorable_effect_key(definition_manager, key)) {
			spdlog::warn_s("Unknown effect {} at effect script root", key);
		}
		return child_ret;
	};

	/* A `effect = { ... }` body is a dictionary of top-level effect statements; flatten them into the
	 * root list so each statement is its own node. */
	for (ast::NodeCPtr node : nodes) {
		if (dryad::node_try_cast<ast::ListValue>(node) != nullptr) {
			ret &= for_each_dictionary_entry(node, parse_child);
		} else {
			node_callback_t parse_root = expect_effect_node(
				definition_manager, scope, nullptr, true, [&effect_nodes](EffectNode&& effect_node) -> bool {
					effect_nodes.emplace_back(std::move(effect_node));
					return true;
				},
				event_target_names
			);
			ret &= parse_root(node);
		}
	}

	callback(std::move(effect_nodes));
	return ret;
}

/* ---------------------------------------------------------------------------------------------------
 * Execution
 * --------------------------------------------------------------------------------------------------- */

namespace {
	const EffectNode* find_entry(EffectNode const& node, std::string_view key) {
		for (std::pair<EffectNode::string_t, EffectNode> const& entry : node.get_entries()) {
			if (entry.first == key) {
				return &entry.second;
			}
		}
		return nullptr;
	}

	bool node_string(EffectNode const& node, std::string_view& out) {
		if (!node.has_value_set()) {
			return false;
		}
		const EffectNode::string_t* value = std::get_if<EffectNode::string_t>(&node.get_value());
		if (value == nullptr) {
			return false;
		}
		out = *value;
		return true;
	}

	bool node_integer(EffectNode const& node, uint64_t& out) {
		if (!node.has_value_set()) {
			return false;
		}
		const EffectNode::integer_t* value = std::get_if<EffectNode::integer_t>(&node.get_value());
		if (value == nullptr) {
			return false;
		}
		out = *value;
		return true;
	}

	/* Signed numeric parameter (integer or fixed-point), used for deltas and durations. */
	bool node_int32(EffectNode const& node, int32_t& out) {
		if (!node.has_value_set()) {
			return false;
		}
		if (const EffectNode::integer_t* value = std::get_if<EffectNode::integer_t>(&node.get_value())) {
			out = static_cast<int32_t>(*value);
			return true;
		}
		if (const EffectNode::real_t* value = std::get_if<EffectNode::real_t>(&node.get_value())) {
			out = static_cast<int32_t>(*value);
			return true;
		}
		return false;
	}

	bool entry_string(EffectNode const& node, std::string_view key, std::string_view& out) {
		const EffectNode* entry = find_entry(node, key);
		return entry != nullptr && node_string(*entry, out);
	}

	bool entry_integer(EffectNode const& node, std::string_view key, uint64_t& out) {
		const EffectNode* entry = find_entry(node, key);
		return entry != nullptr && node_integer(*entry, out);
	}

	bool entry_int32(EffectNode const& node, std::string_view key, int32_t& out) {
		const EffectNode* entry = find_entry(node, key);
		return entry != nullptr && node_int32(*entry, out);
	}

	/* Validates a parsed effect body against the effect's declared parameter schema. Unknown parameter
	 * names, wrong value types and missing required parameters are reported, never silently dropped. */
	void validate_effect_parameters(Effect const& effect, EffectNode const& node) {
		std::span<EffectParameter const> const parameters = effect.get_parameters();
		if (parameters.empty()) {
			return;
		}
		for (std::pair<EffectNode::string_t, EffectNode> const& entry : node.get_entries()) {
			if (entry.second.get_effect() != nullptr) {
				continue; /* nested effect or scope body */
			}
			EffectParameter const* parameter = nullptr;
			for (EffectParameter const& candidate : parameters) {
				if (candidate.name == entry.first) {
					parameter = &candidate;
					break;
				}
			}
			if (parameter == nullptr) {
				spdlog::warn_s("Effect {} does not take parameter {}", effect.get_identifier(), entry.first);
				continue;
			}
			if (!entry.second.has_value_set()) {
				continue;
			}
			bool type_matches = true;
			switch (parameter->type) {
			using enum effect_parameter_type_t;
			case ANY:
				break;
			case IDENTIFIER:
				type_matches = std::holds_alternative<EffectNode::string_t>(entry.second.get_value());
				break;
			case INTEGER:
				/* Negative literals are stored as fixed-point (`-50`, `-1` durations) because the
				 * integer alternative is unsigned. */
				type_matches = std::holds_alternative<EffectNode::integer_t>(entry.second.get_value())
					|| std::holds_alternative<EffectNode::real_t>(entry.second.get_value());
				break;
			case REAL:
				type_matches = std::holds_alternative<EffectNode::real_t>(entry.second.get_value())
					|| std::holds_alternative<EffectNode::integer_t>(entry.second.get_value());
				break;
			case BOOLEAN:
				type_matches = std::holds_alternative<EffectNode::boolean_t>(entry.second.get_value());
				break;
			}
			if (!type_matches) {
				spdlog::warn_s(
					"Effect {} parameter {} has the wrong value type", effect.get_identifier(), entry.first
				);
			}
		}
		for (EffectParameter const& parameter : parameters) {
			if (!parameter.required) {
				continue;
			}
			bool present = false;
			for (std::pair<EffectNode::string_t, EffectNode> const& entry : node.get_entries()) {
				if (entry.first == parameter.name) {
					present = true;
					break;
				}
			}
			if (!present) {
				spdlog::warn_s(
					"Effect {} is missing required parameter {}", effect.get_identifier(), parameter.name
				);
			}
		}
	}

	/* Country parameters (`who = ...`) resolve in the event's scope: `THIS` is the scope the script was
	 * invoked in (the corpus uses it inside `any_country` loops), `FROM` the triggering country, and any
	 * other identifier is a loaded country tag. */
	CountryInstance* resolve_country_parameter(ScriptExecutionContext& context, std::string_view who) {
		if (who == "this" || who == "THIS") {
			return context.get_root_country();
		}
		if (who == "from" || who == "FROM") {
			return context.get_from_country();
		}
		if (context.definition_manager == nullptr || context.instance_manager == nullptr) {
			return nullptr;
		}
		CountryDefinition const* const definition = context.definition_manager->get_country_definition_manager()
			.get_country_definition_by_identifier(who);
		if (definition == nullptr) {
			return nullptr;
		}
		return &context.instance_manager->get_country_instance_manager().get_country_instance_by_index(
			definition->index
		);
	}

	bool node_fixed(EffectNode const& node, fixed_point_t& out) {
		if (!node.has_value_set()) {
			return false;
		}
		if (const EffectNode::integer_t* value = std::get_if<EffectNode::integer_t>(&node.get_value())) {
			out = fixed_point_t { static_cast<int32_t>(*value) };
			return true;
		}
		if (const EffectNode::real_t* value = std::get_if<EffectNode::real_t>(&node.get_value())) {
			out = *value;
			return true;
		}
		return false;
	}

	bool entry_fixed(EffectNode const& node, std::string_view key, fixed_point_t& out) {
		const EffectNode* entry = find_entry(node, key);
		return entry != nullptr && node_fixed(*entry, out);
	}

	bool execute_children(EffectNode const& node, ScriptExecutionContext& context) {
		bool ret = true;
		for (std::pair<EffectNode::string_t, EffectNode> const& entry : node.get_entries()) {
			if (entry.second.get_effect() != nullptr || !entry.second.get_event_target_key().empty()) {
				ret &= entry.second.execute(context);
			}
		}
		return ret;
	}

	using const_scope_value_t = ScriptEvaluationContext::scope_value_t;

	/* Script scopes iterate const views (the instance getters are const even on mutable instances); the
	 * instances themselves are non-const objects owned by the InstanceManager, so the const view is cast
	 * back into the mutable variant for effects that mutate them. */
	script_scope_value_t to_mutable_scope(const_scope_value_t const& value) {
		script_scope_value_t result {};
		std::visit(
			[&result](auto* pointer) {
				using value_t = std::remove_const_t<std::remove_pointer_t<std::decay_t<decltype(pointer)>>>;
				result = const_cast<value_t*>(pointer);
			},
			value
		);
		return result;
	}

	/* Child scope bodies run on a copy of the context; fold any events they queue back into the parent
	 * so `any_country = { country_event = { ... } }` is not dropped. */
	void merge_queued_events(ScriptExecutionContext& target, ScriptExecutionContext& source) {
		for (QueuedEvent const& event : source.queued_events) {
			target.queued_events.push_back(event);
		}
		source.queued_events.clear();
	}

	bool collect_scope_elements(std::string_view identifier, ScriptExecutionContext const& context, memory::vector<const_scope_value_t>& elements) {
		/* Saved event targets resolve by name before any scope-link lookup. */
		if (script_scope_value_t const* const target = context.get_event_target(identifier); target != nullptr) {
			std::visit(
				[&elements](auto* pointer) {
					using pointer_t = std::remove_pointer_t<std::decay_t<decltype(pointer)>>;
					elements.emplace_back(static_cast<pointer_t const*>(pointer));
				},
				*target
			);
			return true;
		}
		CountryInstance* const country = context.get_this_country();
		ProvinceInstance* const province = context.get_this_province();

		if (identifier == "any_country" || identifier == "random_country") {
			if (context.instance_manager == nullptr) {
				return true;
			}
			for (CountryInstance& country_instance :
				 context.instance_manager->get_country_instance_manager().get_country_instances()) {
				elements.emplace_back(static_cast<CountryInstance const*>(&country_instance));
			}
			return true;
		}
		if (identifier == "any_greater_power" || identifier == "random_greater_power") {
			if (context.instance_manager == nullptr) {
				return true;
			}
			for (CountryInstance& great_power :
				 context.instance_manager->get_country_instance_manager().get_great_powers()) {
				elements.emplace_back(static_cast<CountryInstance const*>(&great_power));
			}
			return true;
		}

		if (country != nullptr) {
			if (identifier == "any_neighbor_country" || identifier == "random_neighbor_country") {
				for (CountryInstance* neighbour : country->get_neighbouring_countries()) {
					elements.emplace_back(static_cast<CountryInstance const*>(neighbour));
				}
				return true;
			}
			if (identifier == "any_owned_province" || identifier == "random_owned_province"
				|| identifier == "any_owned" || identifier == "random_owned") {
				for (ProvinceInstance* owned : country->get_owned_provinces()) {
					elements.emplace_back(static_cast<ProvinceInstance const*>(owned));
				}
				return true;
			}
			if (identifier == "any_state" || identifier == "random_state") {
				for (State* state : country->get_states()) {
					elements.emplace_back(static_cast<State const*>(state));
				}
				return true;
			}
			if (identifier == "any_pop" || identifier == "random_pop") {
				for (ProvinceInstance* owned : country->get_owned_provinces()) {
					for (Pop const& pop : owned->get_pops()) {
						elements.emplace_back(&pop);
					}
				}
				return true;
			}
			if (identifier == "capital_scope" || identifier == "capital") {
				if (ProvinceInstance const* capital = country->get_capital(); capital != nullptr) {
					elements.emplace_back(capital);
				}
				return true;
			}
			if (identifier == "sphere_owner") {
				if (CountryInstance const* const owner = country->get_sphere_owner_untracked(); owner != nullptr) {
					elements.emplace_back(owner);
				}
				return true;
			}
			/* Definition-keyed scopes: `<pop type> = { ... }` and `<province id> = { ... }`. */
			if (context.definition_manager != nullptr && context.instance_manager != nullptr) {
				PopType const* const pop_type =
					context.definition_manager->get_pop_manager().get_pop_type_by_identifier(identifier);
				if (pop_type != nullptr) {
					for (ProvinceInstance* const owned : country->get_owned_provinces()) {
						for (Pop const& pop : owned->get_pops()) {
							if (&pop.get_type() == pop_type) {
								elements.emplace_back(&pop);
							}
						}
					}
					return true;
				}
				if (
					context.definition_manager->get_map_definition().get_province_definition_by_identifier(identifier)
					!= nullptr
				) {
					if (ProvinceInstance* const province_instance =
							context.instance_manager->get_map_instance().get_province_instance_by_identifier(identifier);
						province_instance != nullptr) {
						elements.emplace_back(static_cast<ProvinceInstance const*>(province_instance));
					}
					return true;
				}
			}
			if (
				identifier == "poor_strata" || identifier == "middle_strata" || identifier == "rich_strata"
			) {
				const std::string_view strata_identifier =
					identifier.substr(0, identifier.size() - std::string_view { "_strata" }.size());
				for (ProvinceInstance* owned : country->get_owned_provinces()) {
					for (Pop const& pop : owned->get_pops()) {
						if (pop.get_type().strata.get_identifier() == strata_identifier) {
							elements.emplace_back(&pop);
						}
					}
				}
				return true;
			}
		}

		if (Pop* const pop = context.get_this_pop(); pop != nullptr) {
			/* The pop's province. */
			if (identifier == "location") {
				elements.emplace_back(&static_cast<ProvinceInstance const&>(pop->get_location()));
				return true;
			}
		}

		if (province != nullptr) {
			/* Pops of the province in scope: vanilla uses `250 = { any_pop = { ... } }`. */
			if (identifier == "any_pop" || identifier == "all_pop" || identifier == "random_pop") {
				for (Pop const& pop : province->get_pops()) {
					elements.emplace_back(&pop);
				}
				return true;
			}
			if (identifier == "owner") {
				if (CountryInstance const* owner = province->get_owner(); owner != nullptr) {
					elements.emplace_back(owner);
				}
				return true;
			}
			if (identifier == "controller") {
				if (CountryInstance const* controller = province->get_controller(); controller != nullptr) {
					elements.emplace_back(controller);
				}
				return true;
			}
			if (identifier == "state_scope") {
				if (State const* state = province->get_state(); state != nullptr) {
					elements.emplace_back(state);
				}
				return true;
			}
		}

		if (State const* const state = context.get_this_state(); state != nullptr) {
			if (identifier == "any_neighbor_province") {
				for (std::reference_wrapper<ProvinceInstance> const& state_province : state->get_provinces()) {
					for (std::reference_wrapper<const ProvinceInstance> const& neighbour :
						 state_province.get().get_adjacent_nonempty_land_provinces()) {
						elements.emplace_back(&neighbour.get());
					}
				}
				return true;
			}
		}

		/* Dynamic country-tag scope keys (`USA_1 = { ... }`) resolve to that country's instance. */
		if (context.definition_manager != nullptr && context.instance_manager != nullptr) {
			CountryDefinition const* const definition = context.definition_manager
				->get_country_definition_manager().get_country_definition_by_identifier(identifier);
			if (definition != nullptr) {
				elements.emplace_back(
					&context.instance_manager->get_country_instance_manager()
						.get_country_instance_by_index(definition->index)
				);
				return true;
			}
		}

		return false;
	}

	bool execute_scope_link(EffectNode const& node, ScriptExecutionContext& context, std::string_view identifier) {
		memory::vector<const_scope_value_t> elements;
		if (!collect_scope_elements(identifier, context, elements)) {
			return false;
		}
		if (elements.empty()) {
			return true;
		}

		if (identifier.starts_with("random_")) {
			const size_t index = context.random_engine != nullptr
				? static_cast<size_t>((*context.random_engine)() % elements.size())
				: 0;
			ScriptExecutionContext element_context = context;
			element_context.this_scope = to_mutable_scope(elements[index]);
			element_context.queued_events.clear();
			const bool ret = execute_children(node, element_context);
			merge_queued_events(context, element_context);
			return ret;
		}

		bool ret = true;
		for (const_scope_value_t const& element : elements) {
			ScriptExecutionContext element_context = context;
			element_context.this_scope = to_mutable_scope(element);
			element_context.queued_events.clear();
			ret &= execute_children(node, element_context);
			merge_queued_events(context, element_context);
		}
		return ret;
	}

	bool execute_flag_effect(EffectNode const& node, ScriptExecutionContext& context, std::string_view identifier) {
		std::string_view flag;
		if (!node_string(node, flag)) {
			return false;
		}
		const bool set_flag = identifier.starts_with("set_");

		if (identifier.ends_with("country_flag")) {
			CountryInstance* const country = context.get_this_country();
			return country != nullptr
				&& (set_flag ? country->set_flag(flag, false) : country->clear_flag(flag, false));
		}
		if (identifier.ends_with("province_flag")) {
			ProvinceInstance* const province = context.get_this_province();
			return province != nullptr
				&& (set_flag ? province->set_flag(flag, false) : province->clear_flag(flag, false));
		}
		/* global flag */
		return context.instance_manager != nullptr
			&& (set_flag
					? context.instance_manager->get_global_flags().set_flag(flag, false)
					: context.instance_manager->get_global_flags().clear_flag(flag, false));
	}

	bool execute_event_effect(EffectNode const& node, ScriptExecutionContext& context) {
		uint64_t id = 0;
		if (!entry_integer(node, "id", id) || context.definition_manager == nullptr) {
			return false;
		}
		uint64_t days = 0;
		entry_integer(node, "days", days);

		char buffer[24];
		const auto result = std::to_chars(buffer, buffer + sizeof(buffer), id);
		std::string_view const event_identifier { buffer, static_cast<size_t>(result.ptr - buffer) };
		Event const* const event =
			context.definition_manager->get_event_manager().get_event_by_identifier(event_identifier);
		if (event == nullptr) {
			spdlog::warn_s("Effect fires unknown event id {}", event_identifier);
			return false;
		}

		context.queued_events.emplace_back(
			QueuedEvent {
				event, context.this_scope,
				context.date + Timespan::from_days(static_cast<Timespan::value_t>(days))
			}
		);
		return true;
	}

	bool execute_province_identifier_effect(EffectNode const& node, ScriptExecutionContext& context, std::string_view identifier) {
		CountryInstance* const country = context.get_this_country();
		if (country == nullptr || context.instance_manager == nullptr) {
			return false;
		}

		char buffer[24];
		std::string_view province_identifier;
		uint64_t number = 0;
		if (node_integer(node, number)) {
			const auto result = std::to_chars(buffer, buffer + sizeof(buffer), number);
			province_identifier = std::string_view { buffer, static_cast<size_t>(result.ptr - buffer) };
		} else if (!node_string(node, province_identifier)) {
			return false;
		}

		ProvinceInstance* const province = context.instance_manager->get_map_instance()
			.get_province_instance_by_identifier(province_identifier);
		if (province == nullptr) {
			spdlog::warn_s("Effect references unknown province {}", province_identifier);
			return false;
		}
		return identifier == "add_core" ? country->add_core_province(*province)
										: country->remove_core_province(*province);
	}

	bool execute_effect(EffectNode const& node, ScriptExecutionContext& context) {
		const std::string_view identifier = node.get_effect()->get_identifier();

		if (identifier == "hidden_effect" || identifier == "THIS") {
			return execute_children(node, context);
		}
		if (identifier == "FROM") {
			ScriptExecutionContext from_context = context;
			from_context.this_scope.swap(from_context.from_scope);
			from_context.queued_events.clear();
			const bool ret = execute_children(node, from_context);
			merge_queued_events(context, from_context);
			return ret;
		}

		if (identifier.starts_with("any_") || (identifier.starts_with("random_") && identifier != "random_list")
			|| identifier == "capital_scope" || identifier == "owner" || identifier == "controller"
			|| identifier == "state_scope") {
			return execute_scope_link(node, context, identifier);
		}

		if (identifier.ends_with("_flag")) {
			return execute_flag_effect(node, context, identifier);
		}
		if (identifier == "country_event" || identifier == "province_event") {
			return execute_event_effect(node, context);
		}
		if (identifier == "add_core" || identifier == "remove_core") {
			return execute_province_identifier_effect(node, context, identifier);
		}
		if (identifier == "add_accepted_culture") {
			CountryInstance* const country = context.get_this_country();
			std::string_view culture_identifier;
			if (country == nullptr || context.definition_manager == nullptr
				|| !node_string(node, culture_identifier)) {
				return false;
			}
			Culture const* const culture = context.definition_manager->get_pop_manager()
				.get_culture_manager().get_culture_by_identifier(culture_identifier);
			return culture != nullptr && country->add_accepted_culture(*culture);
		}
		if (identifier == "set_variable") {
			CountryInstance* const country = context.get_this_country();
			std::string_view which;
			fixed_point_t value = fixed_point_t { 0 };
			if (country == nullptr || !entry_string(node, "which", which) || !entry_fixed(node, "value", value)) {
				return false;
			}
			return country->set_script_variable(which, value);
		}
		if (identifier == "add_variable" || identifier == "subtract_variable"
			|| identifier == "multiply_variable" || identifier == "divide_variable") {
			CountryInstance* const country = context.get_this_country();
			std::string_view which;
			fixed_point_t operand = fixed_point_t { 0 };
			if (country == nullptr || !entry_string(node, "which", which) || !entry_fixed(node, "value", operand)) {
				return false;
			}
			string_map_t<fixed_point_t> const& variables = country->get_script_variables();
			const memory::string key { which };
			const auto iterator = variables.find(key);
			fixed_point_t value = iterator != variables.end() ? iterator->second : fixed_point_t { 0 };
			if (identifier == "add_variable") {
				value += operand;
			} else if (identifier == "subtract_variable") {
				value -= operand;
			} else if (identifier == "multiply_variable") {
				value *= operand;
			} else {
				if (operand == fixed_point_t { 0 }) {
					return false;
				}
				value /= operand;
			}
			return country->set_script_variable(which, value);
		}
		if (identifier == "prestige") {
			CountryInstance* const country = context.get_this_country();
			int32_t delta = 0;
			if (country == nullptr || !node_int32(node, delta)) {
				return false;
			}
			country->add_prestige(fixed_point_t { delta });
			return true;
		}
		if (identifier == "militancy" || identifier == "consciousness") {
			Pop* const pop = context.get_this_pop();
			fixed_point_t delta = fixed_point_t { 0 };
			if (pop == nullptr || !node_fixed(node, delta)) {
				return false;
			}
			if (identifier == "militancy") {
				pop->change_militancy(delta);
			} else {
				pop->change_consciousness(delta);
			}
			return true;
		}
		if (identifier == "ideology") {
			Pop* const pop = context.get_this_pop();
			std::string_view which;
			fixed_point_t factor = fixed_point_t { 0 };
			if (pop == nullptr || context.definition_manager == nullptr
				|| !entry_string(node, "value", which) || !entry_fixed(node, "factor", factor)) {
				return false;
			}
			Ideology const* const ideology = context.definition_manager->get_politics_manager()
				.get_ideology_manager().get_ideology_by_identifier(which);
			return ideology != nullptr && pop->change_supporter_share_by_ideology(*ideology, factor);
		}
		if (identifier == "scaled_militancy" || identifier == "scaled_consciousness") {
			Pop* const pop = context.get_this_pop();
			fixed_point_t factor = fixed_point_t { 0 };
			if (pop == nullptr || context.definition_manager == nullptr || !entry_fixed(node, "factor", factor)) {
				return false;
			}
			/* "scaled": the factor acts in proportion to the ideology's (or the party policy's) share of
			 * this pop. */
			std::string_view which;
			fixed_point_t delta = fixed_point_t { 0 };
			if (entry_string(node, "ideology", which)) {
				Ideology const* const ideology = context.definition_manager->get_politics_manager()
					.get_ideology_manager().get_ideology_by_identifier(which);
				if (ideology == nullptr) {
					return false;
				}
				delta = factor * pop->get_supporter_share_by_ideology(*ideology);
			} else if (entry_string(node, "issue", which)) {
				PartyPolicy const* const policy = context.definition_manager->get_politics_manager()
					.get_issue_manager().get_party_policy_by_identifier(which);
				if (policy == nullptr) {
					return false;
				}
				delta = factor * pop->get_supporter_share_by_party_policy(*policy);
			} else {
				return false;
			}
			if (identifier == "scaled_militancy") {
				pop->change_militancy(delta);
			} else {
				pop->change_consciousness(delta);
			}
			return true;
		}
		if (identifier == "money" || identifier == "treasury") {
			CountryInstance* const country = context.get_this_country();
			fixed_point_t delta = fixed_point_t { 0 };
			if (country == nullptr || !node_fixed(node, delta)) {
				return false;
			}
			country->add_money(delta);
			return true;
		}
		if (identifier == "war_exhaustion") {
			CountryInstance* const country = context.get_this_country();
			fixed_point_t delta = fixed_point_t { 0 };
			if (country == nullptr || !node_fixed(node, delta)) {
				return false;
			}
			country->change_war_exhaustion(delta);
			return true;
		}
		if (identifier == "relation") {
			CountryInstance* const country = context.get_this_country();
			std::string_view who;
			int32_t value = 0;
			if (country == nullptr || !entry_string(node, "who", who) || !entry_int32(node, "value", value)) {
				return false;
			}
			CountryInstance* const recipient = resolve_country_parameter(context, who);
			if (recipient == nullptr) {
				return false;
			}
			constexpr int32_t min_relation = std::numeric_limits<CountryRelationManager::relation_value_type>::min();
			constexpr int32_t max_relation = std::numeric_limits<CountryRelationManager::relation_value_type>::max();
			const int32_t relation_value = std::clamp(value, min_relation, max_relation);
			return context.instance_manager->get_country_relation_manager().set_country_relation(
				country, recipient,
				static_cast<CountryRelationManager::relation_value_type>(relation_value)
			);
		}
		if (identifier == "diplomatic_influence") {
			CountryInstance* const country = context.get_this_country();
			std::string_view who;
			int32_t value = 0;
			if (country == nullptr || context.instance_manager == nullptr
				|| !entry_string(node, "who", who) || !entry_int32(node, "value", value)) {
				return false;
			}
			CountryInstance* const recipient = resolve_country_parameter(context, who);
			return recipient != nullptr
				&& context.instance_manager->get_country_relation_manager().change_influence_with(country, recipient, value);
		}
		if (identifier == "enable_ideology") {
			/* `enable_ideology = <ideology>` unlocks the ideology in the shared politics instance model. */
			std::string_view which;
			if (context.definition_manager == nullptr || context.instance_manager == nullptr
				|| !node_string(node, which)) {
				return false;
			}
			Ideology const* const ideology = context.definition_manager->get_politics_manager()
				.get_ideology_manager().get_ideology_by_identifier(which);
			if (ideology == nullptr) {
				return false;
			}
			context.instance_manager->get_politics_instance_manager().unlock_ideology(*ideology);
			return true;
		}
		if (identifier == "infrastructure" || identifier == "fort") {
			/* `<province scope> = { infrastructure = N }` / `fort = N` add N levels to the railroad /
			 * fort building; vanilla also uses negative deltas. */
			ProvinceInstance* const province = context.get_this_province();
			int32_t delta = 0;
			if (province == nullptr || !node_int32(node, delta)) {
				return false;
			}
			return province->change_building_level(identifier == "fort" ? "fort" : "railroad", delta);
		}
		if (identifier == "inherit" || identifier == "annex_to") {
			CountryInstance* const self = context.get_this_country();
			std::string_view which;
			if (self == nullptr || context.instance_manager == nullptr || !node_string(node, which)) {
				return false;
			}
			CountryInstance* const other = resolve_country_parameter(context, which);
			if (other == nullptr) {
				return false;
			}
			CountryInstanceManager& manager = context.instance_manager->get_country_instance_manager();
			/* `inherit = X` makes the scope country annex X; `annex_to = X` annexes the scope country
			 * into X (`annex_to = THIS` is the unification pattern). */
			return identifier == "inherit"
				? manager.annex_country(*self, *other)
				: manager.annex_country(*other, *self);
		}
		if (identifier == "change_tag" || identifier == "change_tag_no_core_switch") {
			CountryInstance* const self = context.get_this_country();
			std::string_view which;
			if (self == nullptr || context.instance_manager == nullptr || !node_string(node, which)) {
				return false;
			}
			if (which == "culture") {
				/* `change_tag = culture` (resolving the cultural-union tag) is not modelled yet. */
				spdlog::warn_s("change_tag = culture is not implemented");
				return false;
			}
			CountryInstance* const target = resolve_country_parameter(context, which);
			if (target == nullptr || target == self) {
				return false;
			}
			return context.instance_manager->get_country_instance_manager().change_country_tag(
				*self, *target, identifier == "change_tag"
			);
		}
		if (identifier == "release_vassal") {
			CountryInstance* const overlord = context.get_this_country();
			std::string_view which;
			if (overlord == nullptr || !node_string(node, which)) {
				return false;
			}
			CountryInstance* const vassal = resolve_country_parameter(context, which);
			if (vassal == nullptr || vassal == overlord) {
				return false;
			}
			if (vassal->get_overlord() == overlord) {
				overlord->remove_vassal(*vassal);
				vassal->set_overlord(nullptr);
				return true;
			}
			/* Create the vassal from the overlord's holdings that carry the vassal's cores. */
			memory::vector<ProvinceInstance*> core_provinces;
			core_provinces.reserve(vassal->get_core_provinces().size());
			for (ProvinceInstance* province : vassal->get_core_provinces()) {
				core_provinces.emplace_back(province);
			}
			bool transferred = false;
			for (ProvinceInstance* province : core_provinces) {
				if (province->get_owner() == overlord) {
					province->set_owner(vassal);
					transferred = true;
				}
			}
			if (!transferred && !vassal->exists()) {
				return false;
			}
			vassal->set_overlord(overlord, vassal->is_substate());
			overlord->add_vassal(*vassal);
			return true;
		}
		if (identifier == "define_general") {
			CountryInstance* const country = context.get_this_country();
			if (country == nullptr || context.instance_manager == nullptr || context.definition_manager == nullptr) {
				return false;
			}
			std::string_view name;
			std::string_view personality_key;
			std::string_view background_key;
			entry_string(node, "name", name);
			LeaderTraitManager const& trait_manager =
				context.definition_manager->get_military_manager().get_leader_trait_manager();
			LeaderTrait const* const personality = entry_string(node, "personality", personality_key)
				? trait_manager.get_leader_trait_by_identifier(personality_key)
				: nullptr;
			LeaderTrait const* const background = entry_string(node, "background", background_key)
				? trait_manager.get_leader_trait_by_identifier(background_key)
				: nullptr;
			return context.instance_manager->get_unit_instance_manager().create_leader(
				*country, unit_branch_t::LAND, context.date, name, personality, background
			);
		}
		if (identifier == "add_casus_belli" || identifier == "remove_casus_belli") {
			CountryInstance* const country = context.get_this_country();
			std::string_view target_identifier;
			std::string_view wargoal_identifier;
			if (country == nullptr || context.instance_manager == nullptr || context.definition_manager == nullptr
				|| !entry_string(node, "target", target_identifier) || !entry_string(node, "type", wargoal_identifier)) {
				return false;
			}
			CountryInstance* const target = resolve_country_parameter(context, target_identifier);
			WargoalType const* const wargoal = context.definition_manager->get_military_manager()
				.get_wargoal_type_manager().get_wargoal_type_by_identifier(wargoal_identifier);
			if (target == nullptr || wargoal == nullptr) {
				return false;
			}
			WarInstanceManager& war_manager = context.instance_manager->get_war_instance_manager();
			if (identifier == "remove_casus_belli") {
				return war_manager.remove_casus_belli(*country, *target, *wargoal);
			}
			/* Optional `months` overrides the wargoal's default availability length. */
			Date expiry = context.date + wargoal->available_length;
			int32_t months = 0;
			if (entry_int32(node, "months", months)) {
				expiry = context.date + Timespan::from_days(static_cast<Timespan::value_t>(months) * 30);
			}
			return war_manager.add_casus_belli(*country, *target, *wargoal, expiry);
		}
		if (identifier == "war") {
			CountryInstance* const country = context.get_this_country();
			std::string_view target_identifier;
			if (country == nullptr || context.instance_manager == nullptr || context.definition_manager == nullptr
				|| !entry_string(node, "target", target_identifier)) {
				return false;
			}
			CountryInstance* const target = resolve_country_parameter(context, target_identifier);
			if (target == nullptr) {
				return false;
			}
			WargoalTypeManager const& wargoal_manager =
				context.definition_manager->get_military_manager().get_wargoal_type_manager();
			const auto read_goal = [&node, &wargoal_manager](std::string_view goal_key) -> WargoalType const* {
				const EffectNode* const goal = find_entry(node, goal_key);
				if (goal == nullptr) {
					return nullptr;
				}
				std::string_view casus_belli;
				if (!entry_string(*goal, "casus_belli", casus_belli)) {
					return nullptr;
				}
				return wargoal_manager.get_wargoal_type_by_identifier(casus_belli);
			};
			WargoalType const* const attacker_goal = read_goal("attacker_goal");
			WargoalType const* const defender_goal = read_goal("defender_goal");
			return context.instance_manager->get_war_instance_manager().declare_war(
				*country, *target, context.date, attacker_goal, defender_goal
			) != nullptr;
		}
		if (identifier == "flashpoint_tension") {
			State* const state = context.get_this_state();
			fixed_point_t delta = fixed_point_t { 0 };
			if (state == nullptr || !node_fixed(node, delta)) {
				return false;
			}
			state->change_flashpoint_tension(delta);
			return true;
		}
		if (identifier == "add_crisis_temperature") {
			fixed_point_t delta = fixed_point_t { 0 };
			if (context.instance_manager == nullptr || !node_fixed(node, delta)) {
				return false;
			}
			context.instance_manager->get_crisis_manager().add_crisis_temperature(delta);
			return true;
		}
		if (identifier == "add_crisis_interest") {
			CountryInstance* const country = context.get_this_country();
			const EffectNode::boolean_t* const enabled = std::get_if<EffectNode::boolean_t>(&node.get_value());
			if (country == nullptr || context.instance_manager == nullptr) {
				return false;
			}
			if (enabled != nullptr && *enabled) {
				context.instance_manager->get_crisis_manager().add_crisis_interest(*country);
			}
			return true;
		}
		if (identifier == "plurality") {
			CountryInstance* const country = context.get_this_country();
			fixed_point_t value = fixed_point_t { 0 };
			if (country == nullptr || !node_fixed(node, value)) {
				return false;
			}
			country->set_plurality(value);
			return true;
		}
		if (identifier == "upper_house") {
			CountryInstance* const country = context.get_this_country();
			std::string_view which;
			fixed_point_t value = fixed_point_t { 0 };
			if (country == nullptr || context.definition_manager == nullptr
				|| !entry_string(node, "ideology", which) || !entry_fixed(node, "value", value)) {
				return false;
			}
			Ideology const* const ideology = context.definition_manager->get_politics_manager()
				.get_ideology_manager().get_ideology_by_identifier(which);
			return ideology != nullptr && country->set_upper_house_proportion(*ideology, value);
		}
		if (identifier == "add_province_modifier" || identifier == "remove_province_modifier") {
			ProvinceInstance* const province = context.get_this_province();
			std::string_view name;
			if (province == nullptr || context.definition_manager == nullptr || !entry_string(node, "name", name)) {
				return false;
			}
			Modifier const* const modifier =
				context.definition_manager->get_modifier_manager().get_event_modifier_by_identifier(name);
			if (modifier == nullptr) {
				spdlog::warn_s("Effect {} references unknown province modifier {}", identifier, name);
				return false;
			}
			if (identifier == "remove_province_modifier") {
				return province->remove_event_modifier(*modifier);
			}
			int32_t duration_days = -1;
			if (const EffectNode* const duration = find_entry(node, "duration"); duration != nullptr) {
				node_int32(*duration, duration_days);
			}
			const Date expiry = duration_days < 0
				? context.definition_manager->get_define_manager().get_end_date()
				: context.date + Timespan::from_days(static_cast<Timespan::value_t>(duration_days));
			return province->add_event_modifier(*modifier, expiry);
		}
		if (identifier == "random_list") {
			/* Weighted branch selection: entry keys are integer weights, entry bodies are effects. */
			struct branch_t {
				uint64_t weight;
				EffectNode const* node;
			};
			memory::vector<branch_t> branches;
			uint64_t total_weight = 0;
			for (std::pair<EffectNode::string_t, EffectNode> const& entry : node.get_entries()) {
				uint64_t weight = 0;
				if (string_to_uint64(entry.first, weight).ec != std::errc {}) {
					continue;
				}
				branches.push_back({ weight, &entry.second });
				total_weight += weight;
			}
			if (branches.empty() || total_weight == 0) {
				return false;
			}
			uint64_t roll = context.random_engine != nullptr ? (*context.random_engine)() : 0;
			roll %= total_weight;
			for (branch_t const& branch : branches) {
				if (roll < branch.weight) {
					return execute_children(*branch.node, context);
				}
				roll -= branch.weight;
			}
			return false;
		}
		if (identifier == "move_pop") {
			/* `<pop scope> = { move_pop = <province id> }` relocates that pop's population. */
			Pop* const pop = context.get_this_pop();
			uint64_t province_id = 0;
			if (pop == nullptr || context.instance_manager == nullptr || !node_integer(node, province_id)) {
				return false;
			}
			ProvinceInstance const* const target_const =
				context.instance_manager->get_map_instance().get_province_instance_by_identifier(
					memory::fmt::format("{}", province_id)
				);
			ProvinceInstance* const target = const_cast<ProvinceInstance*>(target_const);
			ProvinceInstance const& source = pop->get_location();
			if (target == nullptr || target == &source) {
				return false;
			}
			if (context.definition_manager == nullptr
				|| !const_cast<ProvinceInstance&>(source).transfer_pop(
					*pop, *target, context.instance_manager->get_pop_deps()
				)) {
				return false;
			}
			MilitaryDefines const& military_defines =
				context.definition_manager->get_define_manager().get_military_defines();
			const_cast<ProvinceInstance&>(source).refresh_pops(military_defines);
			target->refresh_pops(military_defines);
			return true;
		}
		if (identifier == "reduce_pop") {
			/* `<province scope> = { reduce_pop = <keep ratio> }` shrinks every pop in the province. */
			ProvinceInstance* const province = context.get_this_province();
			fixed_point_t keep_ratio = fixed_point_t { 0 };
			if (province == nullptr || context.definition_manager == nullptr || !node_fixed(node, keep_ratio)) {
				return false;
			}
			province->reduce_pops(keep_ratio);
			province->refresh_pops(context.definition_manager->get_define_manager().get_military_defines());
			return true;
		}
		if (identifier == "trade_goods") {
			ProvinceInstance* const province = context.get_this_province();
			std::string_view which;
			if (province == nullptr || context.definition_manager == nullptr || !node_string(node, which)) {
				return false;
			}
			GoodDefinition const* const good = context.definition_manager->get_economy_manager()
				.get_good_definition_manager().get_good_definition_by_identifier(which);
			if (good == nullptr) {
				return false;
			}
			ProductionType const* const rgo_production_type = context.definition_manager->get_economy_manager()
				.get_production_type_manager().get_good_to_rgo_production_type(*good);
			return rgo_production_type != nullptr
				&& province->set_rgo_production_type_nullable(
					context.definition_manager->get_pop_manager().get_pop_types(), rgo_production_type
				);
		}
		if (identifier == "add_crime") {
			ProvinceInstance* const province = context.get_this_province();
			std::string_view which;
			if (province == nullptr || context.definition_manager == nullptr || !node_string(node, which)) {
				return false;
			}
			Crime const* const crime =
				context.definition_manager->get_crime_manager().get_crime_modifier_by_identifier(which);
			if (crime == nullptr) {
				spdlog::warn_s("Effect adds unknown crime {}", which);
				return false;
			}
			province->set_crime(crime);
			return true;
		}
		if (identifier == "life_rating") {
			ProvinceInstance* const province = context.get_this_province();
			int32_t delta = 0;
			if (province == nullptr || !node_int32(node, delta)) {
				return false;
			}
			province->change_life_rating(delta);
			return true;
		}
		if (identifier == "change_province_name") {
			ProvinceInstance* const province = context.get_this_province();
			std::string_view name;
			if (province == nullptr || !node_string(node, name)) {
				return false;
			}
			province->set_custom_name(name);
			return true;
		}
		if (identifier == "change_region_name") {
			State* const state = context.get_this_state();
			std::string_view name;
			if (state == nullptr || !node_string(node, name)) {
				return false;
			}
			state->set_custom_name(name);
			return true;
		}
		if (identifier == "save_event_target_as") {
			std::string_view name;
			return node_string(node, name) && context.save_event_target(name);
		}
		if (identifier == "leave_alliance") {
			CountryInstance* const country = context.get_this_country();
			std::string_view who;
			if (country == nullptr || context.instance_manager == nullptr || !node_string(node, who)) {
				return false;
			}
			CountryInstance* const former_ally = resolve_country_parameter(context, who);
			return former_ally != nullptr
				&& context.instance_manager->get_country_relation_manager().set_country_alliance(
					country, former_ally, false
				);
		}
		if (identifier == "political_reform" || identifier == "social_reform" || identifier == "economic_reform"
			|| identifier == "military_reform") {
			CountryInstance* const country = context.get_this_country();
			std::string_view which;
			if (country == nullptr || context.definition_manager == nullptr || !node_string(node, which)) {
				return false;
			}
			const std::string_view type_prefix = identifier == "political_reform" ? "political"
				: identifier == "social_reform"                               ? "social"
				: identifier == "economic_reform"                             ? "economic"
																			  : "military";
			Reform const* const reform = context.definition_manager->get_politics_manager().get_issue_manager()
				.get_reform_by_identifier(which);
			if (reform == nullptr) {
				spdlog::warn_s("Effect {} references unknown reform {}", identifier, which);
				return false;
			}
			return reform->group.reform_type.get_identifier().starts_with(type_prefix) && country->add_reform(*reform);
		}
		if (identifier == "enable_canal") {
			uint64_t canal_index = 0;
			if (context.instance_manager == nullptr || !node_integer(node, canal_index)) {
				return false;
			}
			context.instance_manager->get_map_instance().enable_canal(
				static_cast<MapInstance::canal_index_t>(canal_index)
			);
			return true;
		}
		if (identifier == "secede_province") {
			/* `<province scope> = { secede_province = <country> }`: hands the province to that country. */
			ProvinceInstance* const province = context.get_this_province();
			std::string_view which;
			if (province == nullptr || !node_string(node, which)) {
				return false;
			}
			CountryInstance* const new_owner = resolve_country_parameter(context, which);
			return new_owner != nullptr && province->set_owner(new_owner);
		}
		if (identifier == "leadership") {
			CountryInstance* const country = context.get_this_country();
			int32_t delta = 0;
			if (country == nullptr || !node_int32(node, delta)) {
				return false;
			}
			country->set_leadership_point_stockpile(
				country->get_leadership_point_stockpile() + fixed_point_t { delta }
			);
			return true;
		}
		if (identifier == "badboy") {
			CountryInstance* const country = context.get_this_country();
			int32_t delta = 0;
			if (country == nullptr || !node_int32(node, delta)) {
				return false;
			}
			country->add_infamy(fixed_point_t { delta });
			return true;
		}
		if (identifier == "add_country_modifier") {
			CountryInstance* const country = context.get_this_country();
			std::string_view name;
			if (country == nullptr || context.definition_manager == nullptr || !entry_string(node, "name", name)) {
				return false;
			}
			int32_t duration_days = -1;
			if (const EffectNode* const duration = find_entry(node, "duration"); duration != nullptr) {
				node_int32(*duration, duration_days);
			}
			Modifier const* const modifier =
				context.definition_manager->get_modifier_manager().get_event_modifier_by_identifier(name);
			if (modifier == nullptr) {
				spdlog::warn_s("Effect adds unknown country modifier {}", name);
				return false;
			}
			const Date expiry = duration_days < 0
				? context.definition_manager->get_define_manager().get_end_date()
				: context.date + Timespan::from_days(static_cast<Timespan::value_t>(duration_days));
			return country->add_event_modifier(*modifier, expiry);
		}
		if (identifier == "remove_country_modifier") {
			CountryInstance* const country = context.get_this_country();
			std::string_view name;
			if (country == nullptr || context.definition_manager == nullptr || !node_string(node, name)) {
				return false;
			}
			Modifier const* const modifier =
				context.definition_manager->get_modifier_manager().get_event_modifier_by_identifier(name);
			if (modifier == nullptr) {
				spdlog::warn_s("Effect removes unknown country modifier {}", name);
				return false;
			}
			return country->remove_event_modifier(*modifier);
		}

		if (node.get_effect()->scope_change != NO_SCOPE) {
			return execute_scope_link(node, context, identifier);
		}

		spdlog::warn_s("Effect {} is registered but has no native executor yet", identifier);
		return false;
	}
}

bool OpenVic::collect_effect_scope_elements(
	std::string_view identifier, ScriptExecutionContext const& context,
	memory::vector<effect_scope_value_t>& elements
) {
	memory::vector<ScriptEvaluationContext::scope_value_t> const_elements;
	if (!collect_scope_elements(identifier, context, const_elements)) {
		return false;
	}
	for (ScriptEvaluationContext::scope_value_t const& element : const_elements) {
		if (CountryInstance const* const* country = std::get_if<CountryInstance const*>(&element)) {
			elements.emplace_back(const_cast<CountryInstance*>(*country));
		} else if (ProvinceInstance const* const* province = std::get_if<ProvinceInstance const*>(&element)) {
			elements.emplace_back(const_cast<ProvinceInstance*>(*province));
		} else if (State const* const* state = std::get_if<State const*>(&element)) {
			elements.emplace_back(const_cast<State*>(*state));
		} else if (Pop const* const* pop = std::get_if<Pop const*>(&element)) {
			elements.emplace_back(const_cast<Pop*>(*pop));
		}
	}
	return true;
}

EffectNode EffectNode::make_leaf(
	Effect const* effect, value_t&& value, boolean_t has_value,
	memory::vector<std::pair<string_t, EffectNode>>&& entries
) {
	EffectNode node;
	node.effect = effect;
	node.value = std::move(value);
	node.value_set = has_value;
	node.entries = std::move(entries);
	node.valid = effect != nullptr;
	return node;
}

bool EffectNode::execute(ScriptExecutionContext& context) const {
	if (!is_valid()) {
		return false;
	}
	if (has_condition_limit_set() && !condition_limit.evaluate(context.as_evaluation_context())) {
		return true;
	}
	/* Event-target scope: the body runs in the scope saved under this name. */
	if (!event_target_key.empty()) {
		script_scope_value_t const* const target = context.get_event_target(event_target_key);
		if (target == nullptr) {
			spdlog::warn_s("Event target {} was not saved; skipping its scope body", event_target_key);
			return false;
		}
		ScriptExecutionContext target_context = context;
		target_context.this_scope = *target;
		target_context.queued_events.clear();
		const bool ret = execute_children(*this, target_context);
		merge_queued_events(context, target_context);
		return ret;
	}
	if (get_effect() == nullptr) {
		return true;
	}
	return execute_effect(*this, context);
}


