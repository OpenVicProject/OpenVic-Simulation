#include "CountryInstanceManager.hpp"

#include <algorithm>
#include <functional>
#include <limits>

#include "openvic-simulation/core/object/Timespan.hpp"
#include "openvic-simulation/country/CountryDefinition.hpp"
#include "openvic-simulation/defines/CountryDefines.hpp"
#include "openvic-simulation/defines/DiplomacyDefines.hpp"
#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/InstanceManager.hpp"
#include "openvic-simulation/history/CountryHistory.hpp"
#include "openvic-simulation/military/Deployment.hpp"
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

uint16_t CountryInstanceManager::calculate_monthly_influence(
	uint16_t current_influence, int32_t influence_change, uint16_t max_influence
) {
	const int32_t result = static_cast<int32_t>(current_influence) + influence_change;
	if (result <= 0) {
		return 0;
	}
	return static_cast<uint16_t>(std::min<int32_t>(result, max_influence));
}

bool CountryInstanceManager::apply_sphere_of_influence(
	InstanceManager& instance_manager, CountryInstance& owner, Deployment const& deployment
) {
	CountryDefinitionManager const& country_definition_manager =
		instance_manager.definition_manager.get_country_definition_manager();
	bool ret = true;

	for (SphereOfInfluence const& sphere : deployment.get_sphere_of_influence()) {
		CountryDefinition const* const target_definition =
			country_definition_manager.get_country_definition_by_identifier(sphere.get_identifier());

		if (target_definition == nullptr) {
			spdlog::warn_s(
				"Sphere-of-influence target \"{}\" in OOB \"{}\" is not a defined country.",
				sphere.get_identifier(), deployment.get_identifier()
			);
			ret = false;
			continue;
		}

		CountryInstance& target = get_country_instance_by_definition(*target_definition);
		const uint16_t influence = static_cast<uint16_t>(
			std::max<int32_t>(0, sphere.get_influence().round<int32_t>())
		);
		owner.set_influence_with(target, CountryRelationManager::influence_value_type { influence });

		if (!target.has_sphere_owner()) {
			ret &= owner.add_to_sphere(target);
		} else if (target.get_sphere_owner_untracked() != &owner) {
			spdlog::warn_s(
				"Sphere-of-influence target {} in OOB \"{}\" already belongs to another sphere.",
				target, deployment.get_identifier()
			);
		}
	}

	return ret;
}

void CountryInstanceManager::update_sphere_influence(InstanceManager const& instance_manager, Date today) {
	(void)today; /* the tick date is part of the interface; influence uses deterministic 30-day months */
	DefinitionManager const& definition_manager = instance_manager.definition_manager;
	CountryDefines const& country_defines = definition_manager.get_define_manager().get_country_defines();
	DiplomacyDefines const& diplomacy_defines = definition_manager.get_define_manager().get_diplomacy_defines();

	const fixed_point_t base_daily_influence = country_defines.get_base_greatpower_daily_influence();
	if (base_daily_influence <= fixed_point_t::_0) {
		return;
	}

	/* Deterministic monthly tick: 30-day months and integer influence. */
	const uint16_t monthly_gain = static_cast<uint16_t>(
		std::max<int32_t>(0, (base_daily_influence * fixed_point_t { 30 }).round<int32_t>())
	);
	const uint16_t max_influence = static_cast<uint16_t>(
		std::max<int32_t>(1, diplomacy_defines.get_max_influence().round<int32_t>())
	);
	const int32_t neighbour_bonus_percent =
		diplomacy_defines.get_neighbour_bonus_influence_percent().round<int32_t>();
	const int32_t sphere_bonus_percent =
		diplomacy_defines.get_sphere_neighbour_bonus_influence_percent().round<int32_t>();
	const int32_t decay_percent = diplomacy_defines.get_removefromsphere_influence_cost().round<int32_t>();

	CountryRelationManager::influence_priority_value_type priority = 0;

	for (std::reference_wrapper<CountryInstance> const& gp_ref : get_great_powers()) {
		CountryInstance& gp = gp_ref.get();
		if (priority < std::numeric_limits<CountryRelationManager::influence_priority_value_type>::max()) {
			++priority;
		}

		for (CountryInstance& target : country_instances) {
			if (&target == &gp || target.is_great_power()) {
				continue;
			}

			int32_t change = monthly_gain;

			if (gp.get_neighbouring_countries().contains(&target)) {
				change += monthly_gain * neighbour_bonus_percent / 100;
			}

			CountryInstance const* const sphere_owner = target.get_sphere_owner_untracked();
			if (sphere_owner == &gp) {
				change += monthly_gain * sphere_bonus_percent / 100;
			} else if (sphere_owner != nullptr) {
				/* Influence in a rival's sphere decays. */
				change -= monthly_gain + monthly_gain * decay_percent / 100;
			}

			const uint16_t current_influence = gp.get_influence_with(target).get_value();
			const uint16_t updated_influence =
				calculate_monthly_influence(current_influence, change, max_influence);
			gp.set_influence_with(target, CountryRelationManager::influence_value_type { updated_influence });
			gp.set_influence_priority_with(target, priority);

			if (target.get_sphere_owner_untracked() == nullptr && updated_influence >= max_influence) {
				gp.add_to_sphere(target);
			}
		}
	}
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
					Deployment const* const initial_oob = oob_history_entry->get_initial_oob();
					ret &= initial_oob != nullptr && unit_instance_manager.generate_deployment(
						map_instance, country_instance, *initial_oob
					);
					if (initial_oob != nullptr) {
						ret &= apply_sphere_of_influence(instance_manager, country_instance, *initial_oob);
					}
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
