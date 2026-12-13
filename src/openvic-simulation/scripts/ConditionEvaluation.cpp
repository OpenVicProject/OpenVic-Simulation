#include "Condition.hpp"

#include <cstdint>
#include <string_view>
#include <variant>

#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/InstanceManager.hpp"
#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/country/CountryDefinition.hpp"
#include "openvic-simulation/country/CountryInstance.hpp"
#include "openvic-simulation/country/CountryInstanceManager.hpp"
#include "openvic-simulation/country/CountryParty.hpp"
#include "openvic-simulation/map/MapInstance.hpp"
#include "openvic-simulation/map/ProvinceInstance.hpp"
#include "openvic-simulation/map/State.hpp"
#include "openvic-simulation/politics/Government.hpp"
#include "openvic-simulation/politics/Ideology.hpp"
#include "openvic-simulation/politics/IssueManager.hpp"
#include "openvic-simulation/politics/PartyPolicy.hpp"
#include "openvic-simulation/population/Pop.hpp"
#include "openvic-simulation/population/PopType.hpp"
#include "openvic-simulation/research/Invention.hpp"
#include "openvic-simulation/research/Technology.hpp"
#include "openvic-simulation/research/TechnologyUnlockLevel.hpp"
#include "openvic-simulation/scripts/ScriptEvaluationContext.hpp"
#include "openvic-simulation/utility/Logger.hpp"

using namespace OpenVic;

namespace {

	/* PDX numeric conditions are "at least" comparisons: `prestige = 10` is true when the
	 * country's prestige is greater than or equal to 10. */
	bool get_numeric_threshold(ConditionNode const& node, fixed_point_t& threshold) {
		if (ConditionNode::real_t const* real = std::get_if<ConditionNode::real_t>(&node.get_value())) {
			threshold = *real;
			return true;
		}
		if (ConditionNode::integer_t const* integer = std::get_if<ConditionNode::integer_t>(&node.get_value())) {
			threshold = fixed_point_t { static_cast<int32_t>(*integer) };
			return true;
		}
		return false;
	}

	template<typename _Getter>
	bool evaluate_country_boolean(
		ConditionNode const& node, ScriptEvaluationContext const& context, _Getter getter
	) {
		CountryInstance const* country = context.get_this_country();
		ConditionNode::boolean_t const* expected = std::get_if<ConditionNode::boolean_t>(&node.get_value());
		if (country == nullptr || expected == nullptr) {
			return false;
		}
		return (country->*getter)() == *expected;
	}

	bool evaluate_country_numeric(
		ConditionNode const& node, ScriptEvaluationContext const& context, fixed_point_t value
	) {
		fixed_point_t threshold;
		return get_numeric_threshold(node, threshold) && value >= threshold;
	}

	bool evaluate_war(ConditionNode const& node, ScriptEvaluationContext const& context) {
		return evaluate_country_boolean(node, context, &CountryInstance::is_at_war);
	}

	bool evaluate_is_greater_power(ConditionNode const& node, ScriptEvaluationContext const& context) {
		return evaluate_country_boolean(node, context, &CountryInstance::is_great_power);
	}

	bool evaluate_is_secondary_power(ConditionNode const& node, ScriptEvaluationContext const& context) {
		return evaluate_country_boolean(node, context, &CountryInstance::is_secondary_power);
	}

	bool evaluate_civilized(ConditionNode const& node, ScriptEvaluationContext const& context) {
		return evaluate_country_boolean(node, context, &CountryInstance::is_civilised);
	}

	bool evaluate_prestige(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		return country != nullptr && evaluate_country_numeric(node, context, country->get_prestige_untracked());
	}

	bool evaluate_num_of_ports(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		return country != nullptr
			&& evaluate_country_numeric(node, context, fixed_point_t { static_cast<int32_t>(country->get_port_count()) });
	}

	bool evaluate_tag(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		if (country == nullptr) {
			return false;
		}

		HasIdentifier const* const value_item = node.get_condition_value_item();
		if (value_item != nullptr) {
			return static_cast<HasIdentifier const*>(&country->country_definition) == value_item;
		}

		/* "THIS", "FROM" and similar placeholders resolve to no definition at parse time. */
		ConditionNode::string_t const* value = std::get_if<ConditionNode::string_t>(&node.get_value());
		if (value == nullptr) {
			return false;
		}
		std::string_view const identifier { *value };
		if (identifier == "THIS") {
			return true;
		}
		if (identifier == "FROM") {
			return context.get_from_country() == country;
		}
		spdlog::warn_s("Tag placeholder {} is not supported, evaluating to false", identifier);
		return false;
	}

	bool evaluate_government(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		HasIdentifier const* const value_item = node.get_condition_value_item();
		if (country == nullptr || value_item == nullptr) {
			return false;
		}
		return static_cast<HasIdentifier const*>(country->get_government_type_untracked()) == value_item;
	}

	bool evaluate_has_country_flag(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		ConditionNode::string_t const* flag = std::get_if<ConditionNode::string_t>(&node.get_value());
		return country != nullptr && flag != nullptr && country->has_flag(std::string_view { *flag });
	}

	bool evaluate_always(ConditionNode const& node, ScriptEvaluationContext const&) {
		ConditionNode::boolean_t const* expected = std::get_if<ConditionNode::boolean_t>(&node.get_value());
		return expected != nullptr && *expected;
	}

	bool evaluate_year(ConditionNode const& node, ScriptEvaluationContext const& context) {
		return evaluate_country_numeric(node, context, fixed_point_t { static_cast<int32_t>(context.date.get_year()) });
	}

	bool evaluate_month(ConditionNode const& node, ScriptEvaluationContext const& context) {
		return evaluate_country_numeric(node, context, fixed_point_t { static_cast<int32_t>(context.date.get_month()) });
	}

	bool evaluate_day(ConditionNode const& node, ScriptEvaluationContext const& context) {
		return evaluate_country_numeric(node, context, fixed_point_t { static_cast<int32_t>(context.date.get_day()) });
	}

	bool evaluate_has_global_flag(ConditionNode const& node, ScriptEvaluationContext const& context) {
		ConditionNode::string_t const* flag = std::get_if<ConditionNode::string_t>(&node.get_value());
		return context.instance_manager != nullptr && flag != nullptr
			&& context.instance_manager->get_global_flags().has_flag(std::string_view { *flag });
	}

	bool get_integer_threshold(ConditionNode const& node, ConditionNode::integer_t& threshold) {
		if (ConditionNode::integer_t const* integer = std::get_if<ConditionNode::integer_t>(&node.get_value())) {
			threshold = *integer;
			return true;
		}
		if (ConditionNode::boolean_t const* boolean = std::get_if<ConditionNode::boolean_t>(&node.get_value())) {
			threshold = *boolean ? 1 : 0;
			return true;
		}
		return false;
	}

	bool evaluate_invention(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		HasIdentifier const* const value_item = node.get_condition_value_item();
		if (country == nullptr || value_item == nullptr) {
			return false;
		}
		Invention const& invention = *static_cast<Invention const*>(value_item);
		return country->get_invention_unlock_levels().at(invention) > technology_unlock_level_t { 0 };
	}

	/* Registered dynamically for every loaded technology (key identifier type TECHNOLOGY). */
	bool evaluate_technology(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		Condition const* const condition = node.get_condition();
		if (country == nullptr || condition == nullptr || context.definition_manager == nullptr) {
			return false;
		}
		Technology const* const technology = context.definition_manager->get_research_manager()
			.get_technology_manager().get_technology_by_identifier(condition->get_identifier());
		if (technology == nullptr) {
			return false;
		}
		ConditionNode::integer_t threshold = 0;
		return get_integer_threshold(node, threshold)
			&& country->get_technology_unlock_levels().at(*technology) >= static_cast<int32_t>(threshold);
	}

	bool evaluate_owns(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		HasIdentifier const* const value_item = node.get_condition_value_item();
		if (country == nullptr || value_item == nullptr || context.instance_manager == nullptr) {
			return false;
		}
		ProvinceInstance const& province = context.instance_manager->get_map_instance()
			.get_province_instance_by_definition(*static_cast<ProvinceDefinition const*>(value_item));
		return province.get_owner() == country;
	}

	bool evaluate_province_id(ConditionNode const& node, ScriptEvaluationContext const& context) {
		ProvinceInstance const* const province = context.get_this_province();
		HasIdentifier const* const value_item = node.get_condition_value_item();
		if (province == nullptr || value_item == nullptr) {
			return false;
		}
		ProvinceDefinition const& definition = static_cast<ProvinceDefinition const&>(*province);
		return static_cast<HasIdentifier const*>(&definition) == value_item;
	}

	bool evaluate_is_colonial(ConditionNode const& node, ScriptEvaluationContext const& context) {
		State const* const state = context.get_this_state();
		ConditionNode::boolean_t const* expected = std::get_if<ConditionNode::boolean_t>(&node.get_value());
		return state != nullptr && expected != nullptr && state->is_colonial_state() == *expected;
	}

	bool evaluate_average_consciousness(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		return country != nullptr && evaluate_country_numeric(node, context, country->get_average_consciousness());
	}

	bool evaluate_average_militancy(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		return country != nullptr && evaluate_country_numeric(node, context, country->get_average_militancy());
	}

	bool evaluate_literacy(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		return country != nullptr && evaluate_country_numeric(node, context, country->get_average_literacy());
	}

	bool evaluate_upper_house(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* const country = context.get_this_country();
		if (country == nullptr || context.definition_manager == nullptr) {
			return false;
		}
		const ConditionNode::identifier_real_t* pair = std::get_if<ConditionNode::identifier_real_t>(&node.get_value());
		if (pair == nullptr) {
			return false;
		}
		Ideology const* const ideology = context.definition_manager->get_politics_manager()
			.get_ideology_manager().get_ideology_by_identifier(pair->first);
		return ideology != nullptr
			&& country->get_upper_house_proportion_by_ideology().at(*ideology) >= pair->second;
	}

	/* Bare ideology keys (`liberal = 5`) imported from the ideology registry compare the ideology's
	 * upper-house share in percent. Vanilla also uses fractional values (`liberal = 0.1`, and the
	 * `upper_house` block uses fractions), so these read against the percentage scale the MTTH ladders
	 * (5/10/15/20) are built on; a value below 1 therefore means "at least a fraction of a percent". */
	bool evaluate_ideology_support(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* const country = context.get_this_country();
		Condition const* const condition = node.get_condition();
		if (country == nullptr || condition == nullptr || context.definition_manager == nullptr) {
			return false;
		}
		const ConditionNode::real_t* threshold = std::get_if<ConditionNode::real_t>(&node.get_value());
		if (threshold == nullptr) {
			return false;
		}
		Ideology const* const ideology = context.definition_manager->get_politics_manager()
			.get_ideology_manager().get_ideology_by_identifier(condition->get_identifier());
		if (ideology == nullptr) {
			return false;
		}
		const fixed_point_t share_percent = country->get_upper_house_proportion_by_ideology().at(*ideology)
			* fixed_point_t { 100 };
		return share_percent >= *threshold;
	}

	bool evaluate_ruling_party_ideology(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* const country = context.get_this_country();
		HasIdentifier const* const value_item = node.get_condition_value_item();
		if (country == nullptr || value_item == nullptr) {
			return false;
		}
		CountryParty const* const ruling_party = country->get_ruling_party_untracked();
		return ruling_party != nullptr && ruling_party->ideology == static_cast<Ideology const*>(value_item);
	}

	template<typename _Key>
	_Key const* most_supported_key(
		ordered_map<_Key const*, pop_sum_t> const& populations
	) {
		_Key const* result = nullptr;
		pop_sum_t highest = 0;
		for (std::pair<_Key const* const, pop_sum_t> const& entry : populations) {
			if (result == nullptr || entry.second > highest) {
				result = entry.first;
				highest = entry.second;
			}
		}
		return result;
	}

	bool evaluate_pop_majority_ideology(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* const country = context.get_this_country();
		HasIdentifier const* const value_item = node.get_condition_value_item();
		if (country == nullptr || value_item == nullptr || context.definition_manager == nullptr) {
			return false;
		}
		Ideology const* result = nullptr;
		fixed_point_t highest = fixed_point_t { 0 };
		for (Ideology const& ideology :
			 context.definition_manager->get_politics_manager().get_ideology_manager().get_ideologies()) {
			const fixed_point_t support = country->get_supporter_equivalents_by_ideology()[ideology.index];
			if (result == nullptr || support > highest) {
				result = &ideology;
				highest = support;
			}
		}
		return result != nullptr && static_cast<HasIdentifier const*>(result) == value_item;
	}

	bool evaluate_pop_majority_culture(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* const country = context.get_this_country();
		HasIdentifier const* const value_item = node.get_condition_value_item();
		if (country == nullptr || value_item == nullptr) {
			return false;
		}
		Culture const* const majority = most_supported_key(country->get_population_by_culture());
		return majority != nullptr && static_cast<HasIdentifier const*>(majority) == value_item;
	}

	bool evaluate_pop_majority_religion(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* const country = context.get_this_country();
		HasIdentifier const* const value_item = node.get_condition_value_item();
		if (country == nullptr || value_item == nullptr) {
			return false;
		}
		Religion const* const majority = most_supported_key(country->get_population_by_religion());
		return majority != nullptr && static_cast<HasIdentifier const*>(majority) == value_item;
	}

	bool evaluate_dominant_issue(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* const country = context.get_this_country();
		if (country == nullptr || context.definition_manager == nullptr) {
			return false;
		}
		const ConditionNode::identifier_real_t* pair = std::get_if<ConditionNode::identifier_real_t>(&node.get_value());
		if (pair == nullptr) {
			return false;
		}
		IssueManager const& issue_manager = context.definition_manager->get_politics_manager().get_issue_manager();
		PartyPolicy const* const expected = issue_manager.get_party_policy_by_identifier(pair->first);
		if (expected == nullptr) {
			return false;
		}
		PartyPolicy const* dominant = nullptr;
		fixed_point_t highest = fixed_point_t { 0 };
		for (PartyPolicy const& policy : issue_manager.get_party_policies()) {
			const fixed_point_t support = country->get_supporter_equivalents_by_party_policy()[policy.index];
			if (dominant == nullptr || support > highest) {
				dominant = &policy;
				highest = support;
			}
		}
		return dominant == expected;
	}

	bool evaluate_check_variable(ConditionNode const& node, ScriptEvaluationContext const& context) {
		CountryInstance const* country = context.get_this_country();
		if (country == nullptr) {
			return false;
		}
		const ConditionNode::identifier_real_t* pair = std::get_if<ConditionNode::identifier_real_t>(&node.get_value());
		if (pair == nullptr) {
			return false;
		}
		string_map_t<fixed_point_t> const& variables = country->get_script_variables();
		const memory::string key { pair->first };
		const auto iterator = variables.find(key);
		const fixed_point_t value = iterator != variables.end() ? iterator->second : fixed_point_t { 0 };
		return value >= pair->second;
	}

	using scope_value_t = ScriptEvaluationContext::scope_value_t;

	/* Collects the scope values a scope-link condition (any_*, all_*, random_* and the single-target
	 * links) iterates over. Returns false if the identifier is not a supported scope link. Elements are
	 * appended in the simulation's stable iteration order; `random_*` picking happens in evaluate(). */
	bool collect_scope_link(
		std::string_view identifier, ScriptEvaluationContext const& context, memory::vector<scope_value_t>& elements
	) {
		CountryInstance const* const country = context.get_this_country();
		ProvinceInstance const* const province = context.get_this_province();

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
			if (identifier == "any_owned_province" || identifier == "random_owned_province") {
				for (ProvinceInstance* owned : country->get_owned_provinces()) {
					elements.emplace_back(static_cast<ProvinceInstance const*>(owned));
				}
				return true;
			}
			if (identifier == "any_core" || identifier == "random_core" || identifier == "all_core") {
				for (ProvinceInstance* core : country->get_core_provinces()) {
					elements.emplace_back(static_cast<ProvinceInstance const*>(core));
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
			if (identifier == "capital_scope") {
				if (ProvinceInstance const* capital = country->get_capital(); capital != nullptr) {
					elements.emplace_back(capital);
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
					if (ProvinceInstance const* const province_instance =
							context.instance_manager->get_map_instance().get_province_instance_by_identifier(identifier);
						province_instance != nullptr) {
						elements.emplace_back(province_instance);
					}
					return true;
				}
			}
		}

		if (province != nullptr) {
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
			/* Pops of the province in scope: vanilla uses `250 = { any_pop = { ... } }`. */
			if (identifier == "any_pop" || identifier == "all_pop" || identifier == "random_pop") {
				for (Pop const& pop : province->get_pops()) {
					elements.emplace_back(&pop);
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

	struct condition_evaluator_entry_t {
		std::string_view identifier;
		condition_evaluator_t evaluator;
	};

	/* Batch 1: conditions whose state is directly available on CountryInstance. Conditions without an
	 * entry here are registered but not evaluated yet (see ConditionNode::evaluate). */
	constexpr condition_evaluator_entry_t CONDITION_EVALUATORS[] = {
		{ "always", evaluate_always },
		{ "war", evaluate_war },
		{ "is_greater_power", evaluate_is_greater_power },
		{ "is_secondary_power", evaluate_is_secondary_power },
		{ "civilized", evaluate_civilized },
		{ "prestige", evaluate_prestige },
		{ "num_of_ports", evaluate_num_of_ports },
		{ "tag", evaluate_tag },
		{ "government", evaluate_government },
		{ "has_country_flag", evaluate_has_country_flag },
		{ "has_global_flag", evaluate_has_global_flag },
		{ "year", evaluate_year },
		{ "month", evaluate_month },
		{ "day", evaluate_day },
		{ "invention", evaluate_invention },
		{ "owns", evaluate_owns },
		{ "province_id", evaluate_province_id },
		{ "is_colonial", evaluate_is_colonial },
		{ "average_consciousness", evaluate_average_consciousness },
		{ "consciousness", evaluate_average_consciousness },
		{ "average_militancy", evaluate_average_militancy },
		{ "militancy", evaluate_average_militancy },
		{ "literacy", evaluate_literacy },
		{ "average_literacy", evaluate_literacy },
		{ "check_variable", evaluate_check_variable },
		{ "upper_house", evaluate_upper_house },
		{ "ruling_party_ideology", evaluate_ruling_party_ideology },
		{ "pop_majority_ideology", evaluate_pop_majority_ideology },
		{ "pop_majority_culture", evaluate_pop_majority_culture },
		{ "pop_majority_religion", evaluate_pop_majority_religion },
		{ "dominant_issue", evaluate_dominant_issue },
	};
}

condition_evaluator_t OpenVic::resolve_condition_evaluator(
	std::string_view identifier, identifier_type_t key_identifier_type
) {
	for (condition_evaluator_entry_t const& entry : CONDITION_EVALUATORS) {
		if (entry.identifier == identifier) {
			return entry.evaluator;
		}
	}

	/* Conditions imported from other registries are keyed by their identifier type: every loaded
	 * technology becomes its own condition with the technology's identifier as the key. */
	if (key_identifier_type == identifier_type_t::TECHNOLOGY) {
		return evaluate_technology;
	}

	/* Every loaded ideology is its own condition (`liberal = 5`). */
	if (key_identifier_type == identifier_type_t::IDEOLOGY) {
		return evaluate_ideology_support;
	}

	return nullptr;
}

bool OpenVic::collect_condition_scope_link(
	std::string_view identifier, ScriptEvaluationContext const& context,
	memory::vector<condition_scope_value_t>& elements
) {
	return collect_scope_link(identifier, context, elements);
}

ConditionNode ConditionNode::make_leaf(Condition const* condition, value_t&& value, HasIdentifier const* value_item) {
	ConditionNode node;
	node.condition = condition;
	node.value = std::move(value);
	node.condition_value_item = value_item;
	node.valid = condition != nullptr;
	return node;
}

bool ConditionNode::evaluate(ScriptEvaluationContext const& context) const {
	if (!context.trace) {
		return evaluate_untraced(context);
	}
	const bool result = evaluate_untraced(context);
	Condition const* const condition = get_condition();
	spdlog::info(
		"script trace: {} => {}", condition != nullptr ? condition->get_identifier() : "<invalid>", result
	);
	return result;
}

bool ConditionNode::evaluate_untraced(ScriptEvaluationContext const& context) const {
	if (!is_valid()) {
		return false;
	}

	Condition const* const condition = get_condition();
	if (condition == nullptr) {
		return false;
	}

	if (condition->value_type == value_type_t::GROUP) {
		condition_list_t const* const children = std::get_if<condition_list_t>(&get_value());
		if (children == nullptr) {
			return false;
		}

		std::string_view const identifier = condition->get_identifier();

		if (identifier == "NOT") {
			for (ConditionNode const& child : *children) {
				if (child.evaluate(context)) {
					return false;
				}
			}
			return true;
		}
		if (identifier == "OR") {
			for (ConditionNode const& child : *children) {
				if (child.evaluate(context)) {
					return true;
				}
			}
			return false;
		}
		if (identifier == "AND" || identifier == "THIS") {
			for (ConditionNode const& child : *children) {
				if (!child.evaluate(context)) {
					return false;
				}
			}
			return true;
		}
		if (identifier == "FROM") {
			ScriptEvaluationContext from_context = context;
			from_context.this_scope.swap(from_context.from_scope);
			for (ConditionNode const& child : *children) {
				if (!child.evaluate(from_context)) {
					return false;
				}
			}
			return true;
		}

		memory::vector<scope_value_t> elements;
		if (collect_scope_link(identifier, context, elements)) {
			if (identifier.starts_with("random_")) {
				if (elements.empty()) {
					return false;
				}
				const size_t index = context.random_engine != nullptr
					? static_cast<size_t>((*context.random_engine)() % elements.size())
					: 0;
				ScriptEvaluationContext element_context = context;
				element_context.this_scope = elements[index];
				for (ConditionNode const& child : *children) {
					if (!child.evaluate(element_context)) {
						return false;
					}
				}
				return true;
			}

			if (identifier.starts_with("all_")) {
				for (scope_value_t const& element : elements) {
					ScriptEvaluationContext element_context = context;
					element_context.this_scope = element;
					for (ConditionNode const& child : *children) {
						if (!child.evaluate(element_context)) {
							return false;
						}
					}
				}
				return true;
			}

			/* any_* scope links: satisfied if at least one element satisfies every child condition. */
			for (scope_value_t const& element : elements) {
				ScriptEvaluationContext element_context = context;
				element_context.this_scope = element;
				bool element_satisfied = true;
				for (ConditionNode const& child : *children) {
					if (!child.evaluate(element_context)) {
						element_satisfied = false;
						break;
					}
				}
				if (element_satisfied) {
					return true;
				}
			}
			return false;
		}

		spdlog::warn_s("Group condition {} is not implemented, evaluating to false", identifier);
		return false;
	}

	condition_evaluator_t const evaluator = condition->evaluator;
	if (evaluator == nullptr) {
		spdlog::warn_s(
			"Condition {} has no native evaluator implemented, evaluating to false", condition->get_identifier()
		);
		return false;
	}

	return evaluator(*this, context);
}
