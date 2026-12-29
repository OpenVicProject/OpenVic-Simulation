#include "CountryInstanceManager.hpp"

#include <algorithm>
#include <functional>

#include "openvic-simulation/core/object/Timespan.hpp"
#include "openvic-simulation/country/CountryDefinition.hpp"
#include "openvic-simulation/defines/CountryDefines.hpp"
#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/InstanceManager.hpp"
#include "openvic-simulation/history/CountryHistory.hpp"
#include "openvic-simulation/map/ProvinceInstance.hpp"
#include "openvic-simulation/military/UnitInstanceGroup.hpp"
#include "openvic-simulation/population/Pop.hpp"
#include "openvic-simulation/utility/ThreadPool.hpp"

using namespace OpenVic;

CountryInstanceManager::CountryInstanceManager(
	CountryDefines const& new_country_defines,
	CountryDefinitionManager const& new_country_definition_manager,
	CountryInstanceDeps const& country_instance_deps,
	GoodInstanceManager const& new_good_instance_manager,
	PopsDefines const& new_pop_defines,
	forwardable_span<const PopType> pop_type_keys,
	memory::vector<RegimentType> const& regiment_types,
	ThreadPool& new_thread_pool
) : thread_pool { new_thread_pool },
  	country_definition_manager { new_country_definition_manager },
	country_defines { new_country_defines },
	shared_country_values {
		new_pop_defines,
		new_good_instance_manager,
		pop_type_keys,
		regiment_types
	},
	country_instances {
		country_index_t(new_country_definition_manager.get_country_definition_count()),
		[
			this,
			&new_country_definition_manager,
			&country_instance_deps
		](const country_index_t country_index)->auto{
			return std::make_tuple(
				std::ref(*new_country_definition_manager.get_country_definition_by_index(country_index)),
				std::ref(shared_country_values),
				std::ref(country_instance_deps)
			);
		}
	}
{
	assert(new_country_definition_manager.country_definitions_are_locked());
	great_powers.reserve(new_country_defines.get_great_power_rank());
	secondary_powers.reserve(new_country_defines.get_max_secondary_power_count());
}

void CountryInstanceManager::update_rankings(const Date today) {
	total_ranking.clear();

	for (CountryInstance& country : country_instances) {
		if (country.exists()) {
			total_ranking.emplace_back(country);
		}
	}

	prestige_ranking = total_ranking;
	industrial_power_ranking = total_ranking;
	military_power_ranking = total_ranking;

	std::stable_sort(
		total_ranking.begin(), total_ranking.end(),
		[](CountryInstance& a, CountryInstance& b) -> bool {
			const bool a_civilised = a.is_civilised();
			const bool b_civilised = b.is_civilised();
			return a_civilised != b_civilised ? a_civilised : a.total_score.get_untracked() > b.total_score.get_untracked();
		}
	);
	std::stable_sort(
		prestige_ranking.begin(), prestige_ranking.end(),
		[](CountryInstance const& a, CountryInstance const& b) -> bool {
			return a.get_prestige_untracked() > b.get_prestige_untracked();
		}
	);
	std::stable_sort(
		industrial_power_ranking.begin(), industrial_power_ranking.end(),
		[](CountryInstance const& a, CountryInstance const& b) -> bool {
			return a.get_industrial_power_untracked() > b.get_industrial_power_untracked();
		}
	);
	std::stable_sort(
		military_power_ranking.begin(), military_power_ranking.end(),
		[](CountryInstance& a, CountryInstance& b) -> bool {
			return a.military_power.get_untracked() > b.military_power.get_untracked();
		}
	);

	for (size_t index = 0; index < total_ranking.size(); ++index) {
		const size_t rank = index + 1;
		total_ranking[index].get().total_rank = rank;
		prestige_ranking[index].get().prestige_rank = rank;
		industrial_power_ranking[index].get().industrial_rank = rank;
		military_power_ranking[index].get().military_rank = rank;
	}

	const size_t max_great_power_rank = country_defines.get_great_power_rank();
	const size_t max_secondary_power_rank = country_defines.get_secondary_power_rank();
	const Timespan lose_great_power_grace_days = country_defines.get_lose_great_power_grace_days();

	using enum CountryInstance::country_status_t;
	// Demote great powers who have been below the max great power rank for longer than the demotion grace period and
	// remove them from the list. We don't just demote them all and clear the list as when rebuilding we'd need to look
	// ahead for countries below the max great power rank but still within the demotion grace period.
	std::erase_if(great_powers, [max_great_power_rank, today](CountryInstance& great_power) -> bool {
		if (OV_likely(great_power.get_country_status() == COUNTRY_STATUS_GREAT_POWER)) {
			if (OV_unlikely(
				great_power.get_total_rank() > max_great_power_rank && great_power.get_lose_great_power_date() < today
			)) {
				great_power.country_status = COUNTRY_STATUS_CIVILISED;
				return true;
			} else {
				return false;
			}
		}
		return true;
	});

	// Demote all secondary powers and clear the list. We will rebuilt the whole list from scratch, so there's no need to
	// keep countries which are still above the max secondary power rank (they might become great powers instead anyway).
	for (CountryInstance& secondary_power : secondary_powers) {
		if (secondary_power.country_status == COUNTRY_STATUS_SECONDARY_POWER) {
			secondary_power.country_status = COUNTRY_STATUS_CIVILISED;
		}
	}
	secondary_powers.clear();

	// Calculate the maximum number of countries eligible for great or secondary power status. This accounts for the
	// possibility of the max secondary power rank being higher than the max great power rank or both being zero, just
	// in case someone wants to experiment with only having secondary powers when some great power slots are filled by
	// countries in the demotion grace period, or having no great or secondary powers at all.
	const size_t max_power_index = std::clamp(max_secondary_power_rank, max_great_power_rank, total_ranking.size());

	for (size_t index = 0; index < max_power_index; index++) {
		CountryInstance& country = total_ranking[index];

		if (!country.is_civilised()) {
			// All further countries are civilised and so ineligible for great or secondary power status.
			break;
		}

		if (country.is_great_power()) {
			// The country already has great power status and is in the great powers list.
			continue;
		}

		if (great_powers.size() < max_great_power_rank && country.get_total_rank() <= max_great_power_rank) {
			// The country is eligible for great power status and there are still slots available,
			// so it is promoted and added to the list.
			country.country_status = COUNTRY_STATUS_GREAT_POWER;
			great_powers.push_back(country);
		} else if (country.get_total_rank() <= max_secondary_power_rank) {
			// The country is eligible for secondary power status and so is promoted and added to the list.
			country.country_status = COUNTRY_STATUS_SECONDARY_POWER;
			secondary_powers.emplace_back(country);
		}
	}

	// Sort the great powers list by total rank, as pre-existing great powers may have changed rank order and new great
	// powers will have been added to the end of the list regardless of rank.
	std::stable_sort(great_powers.begin(), great_powers.end(), [](CountryInstance const& a, CountryInstance const& b) -> bool {
		return a.get_total_rank() < b.get_total_rank();
	});

	// Update the lose great power date for all great powers which are above the max great power rank.
	const Date new_lose_great_power_date = today + lose_great_power_grace_days;
	for (CountryInstance& great_power : great_powers) {
		if (great_power.get_total_rank() <= max_great_power_rank) {
			great_power.lose_great_power_date = new_lose_great_power_date;
		}
	}
}

CountryInstance* CountryInstanceManager::get_country_instance_by_identifier(std::string_view identifier) {
	CountryDefinition const* country_definition = country_definition_manager.get_country_definition_by_identifier(identifier);
	return country_definition == nullptr
		? nullptr
		: &get_country_instance_by_definition(*country_definition);
}
CountryInstance const* CountryInstanceManager::get_country_instance_by_identifier(std::string_view identifier) const {
	CountryDefinition const* country_definition = country_definition_manager.get_country_definition_by_identifier(identifier);
	return country_definition == nullptr
		? nullptr
		: &(country_instances[country_definition->index]);
}
CountryInstance& CountryInstanceManager::get_country_instance_by_definition(CountryDefinition const& country_definition) {
	return get_country_instance_by_index(country_definition.index);
}
CountryInstance const& CountryInstanceManager::get_country_instance_by_definition(CountryDefinition const& country_definition) const {
	return get_country_instance_by_index(country_definition.index);
}

bool CountryInstanceManager::apply_history_to_countries(InstanceManager& instance_manager) {
	CountryHistoryManager const& history_manager =
		instance_manager.definition_manager.get_history_manager().get_country_manager();

	bool ret = true;

	const Date today = instance_manager.get_today();
	UnitInstanceManager& unit_instance_manager = instance_manager.get_unit_instance_manager();
	MapInstance& map_instance = instance_manager.get_map_instance();

	const Date starting_last_war_loss_date = today - RECENT_WAR_LOSS_TIME_LIMIT;
	FlagStrings& global_flags = instance_manager.get_global_flags();

	for (CountryInstance& country_instance : country_instances) {
		country_instance.last_war_loss_date = starting_last_war_loss_date;

		if (!country_instance.country_definition.is_dynamic_tag) {
			CountryHistoryMap const* history_map = history_manager.get_country_history(
				country_instance.country_definition
			);

			if (history_map != nullptr) {
				static constexpr fixed_point_t DEFAULT_STATE_CULTURE_LITERACY = fixed_point_t::_0_50;
				CountryHistoryEntry const* oob_history_entry = nullptr;
				std::optional<fixed_point_t> state_culture_consciousness;
				std::optional<fixed_point_t> nonstate_culture_consciousness;
				fixed_point_t state_culture_literacy = DEFAULT_STATE_CULTURE_LITERACY;
				std::optional<fixed_point_t> nonstate_culture_literacy;

				for (auto const& [entry_date, entry] : history_map->get_entries()) {
					if (entry_date <= today) {
						ret &= country_instance.apply_history_to_country(
							*entry,
							*this,
							global_flags,
							map_instance
						);

						if (entry->get_initial_oob() != nullptr) {
							oob_history_entry = entry.get();
						}
						if (entry->get_consciousness().has_value()) {
							state_culture_consciousness = entry->get_consciousness();
						}
						if (entry->get_nonstate_consciousness().has_value()) {
							nonstate_culture_consciousness = entry->get_nonstate_consciousness();
						}
						if (entry->get_literacy().has_value()) {
							state_culture_literacy = *entry->get_literacy();
						}
						if (entry->get_nonstate_culture_literacy().has_value()) {
							nonstate_culture_literacy = entry->get_nonstate_culture_literacy();
						}
					} else {
						// All foreign investments are applied regardless of the bookmark's date
						country_instance.apply_foreign_investments(entry->get_foreign_investment(), *this);
					}
				}

				if (oob_history_entry != nullptr) {
					ret &= oob_history_entry->get_initial_oob() != nullptr && unit_instance_manager.generate_deployment(
						map_instance, country_instance, *oob_history_entry->get_initial_oob()
					);
				}

				// TODO - check if better to do "if"s then "for"s, so looping multiple times rather than having lots of
				// redundant "if" statements?
				for (ProvinceInstance* province : country_instance.get_owned_provinces()) {
					for (Pop& pop : province->get_mutable_pops()) {
						if (country_instance.is_primary_or_accepted_culture(pop.culture)) {
							pop.set_literacy(state_culture_literacy);

							if (state_culture_consciousness.has_value()) {
								pop.set_consciousness(*state_culture_consciousness);
							}
						} else {
							if (nonstate_culture_literacy.has_value()) {
								pop.set_literacy(*nonstate_culture_literacy);
							}

							if (nonstate_culture_consciousness.has_value()) {
								pop.set_consciousness(*nonstate_culture_consciousness);
							}
						}
					}
				}
			} else {
				spdlog::error_s("Country {} has no history!", country_instance);
				ret = false;
			}
		}
	}
	shared_country_values.update_costs();
	return ret;
}

void CountryInstanceManager::update_modifier_sums(const Date today, StaticModifierCache const& static_modifier_cache) {
	for (CountryInstance& country : country_instances) {
		country.update_modifier_sum(today, static_modifier_cache);
	}
}

bool CountryInstanceManager::annex_country(CountryInstance& annexer, CountryInstance& target) {
	if (&annexer == &target || !target.exists()) {
		return false;
	}

	/* Snapshot before mutating: set_owner removes each province from the target's owned set. */
	memory::vector<ProvinceInstance*> owned;
	owned.reserve(target.get_owned_provinces().size());
	for (ProvinceInstance* province : target.get_owned_provinces()) {
		owned.emplace_back(province);
	}
	for (ProvinceInstance* province : owned) {
		if (province->get_controller() == &target) {
			province->set_controller(&annexer);
		}
		province->set_owner(&annexer);
	}

	/* The annexed country's cores transfer with its identity. */
	memory::vector<ProvinceInstance*> cores;
	cores.reserve(target.get_core_provinces().size());
	for (ProvinceInstance* province : target.get_core_provinces()) {
		cores.emplace_back(province);
	}
	for (ProvinceInstance* province : cores) {
		if (!annexer.get_core_provinces().contains(province)) {
			annexer.add_core_province(*province);
		}
		target.remove_core_province(*province);
	}

	return true;
}

bool CountryInstanceManager::change_country_tag(CountryInstance& from, CountryInstance& to, bool switch_cores) {
	if (&from == &to || !from.exists()) {
		return false;
	}

	/* Move owned provinces (control follows the owner unless a third party occupies them). */
	memory::vector<ProvinceInstance*> owned;
	owned.reserve(from.get_owned_provinces().size());
	for (ProvinceInstance* province : from.get_owned_provinces()) {
		owned.emplace_back(province);
	}
	for (ProvinceInstance* province : owned) {
		if (province->get_controller() == &from) {
			province->set_controller(&to);
		}
		province->set_owner(&to);
	}

	if (switch_cores) {
		memory::vector<ProvinceInstance*> cores;
		cores.reserve(from.get_core_provinces().size());
		for (ProvinceInstance* province : from.get_core_provinces()) {
			cores.emplace_back(province);
		}
		for (ProvinceInstance* province : cores) {
			if (!to.get_core_provinces().contains(province)) {
				to.add_core_province(*province);
			}
			from.remove_core_province(*province);
		}
	}

	/* Headline scalar state so the new tag keeps the country's standing. */
	const fixed_point_t cash = from.get_cash_stockpile();
	if (cash != fixed_point_t { 0 }) {
		to.add_money(cash);
		from.add_money(-cash);
	}
	const fixed_point_t prestige = from.get_prestige_untracked();
	if (prestige != fixed_point_t { 0 }) {
		to.add_prestige(prestige);
		from.add_prestige(-prestige);
	}
	const fixed_point_t infamy = from.get_infamy_untracked();
	if (infamy != fixed_point_t { 0 }) {
		to.add_infamy(infamy);
		from.add_infamy(-infamy);
	}
	const fixed_point_t leadership = from.get_leadership_point_stockpile();
	if (leadership != fixed_point_t { 0 }) {
		to.set_leadership_point_stockpile(to.get_leadership_point_stockpile() + leadership);
		from.set_leadership_point_stockpile(fixed_point_t { 0 });
	}
	to.set_plurality(from.get_plurality_untracked());

	return true;
}

void CountryInstanceManager::update_gamestate(const Date today, MapInstance& map_instance) {
	for (CountryInstance& country : country_instances) {
		country.update_gamestate(today, map_instance);
	}

	// TODO - work out how to have ranking effects applied (e.g. static modifiers) applied at game start
	// we can't just move update_rankings to the top of this function as it will choose initial GPs based on
	// incomplete scores. Although we should check if the base game includes all info or if it really does choose
	// starting GPs based purely on stuff like prestige which is set by history before the first game update.
	update_rankings(today);
}

void CountryInstanceManager::country_manager_tick_before_map() {
	thread_pool.process_country_ticks_before_map();
}

void CountryInstanceManager::country_manager_tick_after_map() {
	thread_pool.process_country_ticks_after_map();
	shared_country_values.update_costs();
}
