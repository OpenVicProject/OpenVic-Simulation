#pragma once

#include <algorithm>
#include <functional>

#include <fmt/base.h>

#include "openvic-simulation/core/memory/Colony.hpp"
#include "openvic-simulation/core/memory/FixedVector.hpp"
#include "openvic-simulation/core/memory/String.hpp"
#include "openvic-simulation/core/memory/Vector.hpp"
#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/core/portable/ForwardableSpan.hpp"
#include "openvic-simulation/population/PopsAggregate.hpp"
#include "openvic-simulation/types/ColonyStatus.hpp"
#include "openvic-simulation/types/TypedIndices.hpp"
#include "openvic-simulation/utility/Getters.hpp"

namespace OpenVic {
	struct BaseIssue;
	struct CountryInstance;
	struct CountryParty;
	struct Culture;
	struct MapDefinition;
	struct Pop;
	struct PopsAggregateDeps;
	struct PopType;
	struct ProvinceInstance;
	struct Religion;
	struct StateManager;
	struct StateSet;
	struct Strata;

	struct State : PopsAggregate {
		friend struct StateManager;

	private:
		CountryInstance* previous_country_ptr = nullptr;
		/* Runtime region display-name override from `change_region_name`; empty means use the region
		 * definition's name + localisation. */
		memory::string custom_name;

		ProvinceInstance* PROPERTY_PTR(capital);
		memory::vector<std::reference_wrapper<ProvinceInstance>> SPAN_PROPERTY(provinces);
		colony_status_t PROPERTY(colony_status);
		fixed_point_t PROPERTY(industrial_power);
		/* Crisis flashpoint tension for this state (`flashpoint_tension` effect/condition), 0-100. */
		fixed_point_t PROPERTY(flashpoint_tension);
		bool PROPERTY_CUSTOM_PREFIX(coastal, is, false);

		memory::FixedVector<
			memory::vector<std::reference_wrapper<Pop>>,
			pop_type_index_t
		> SPAN_PROPERTY(pops_cache_by_type);

		void _update_country();

	public:
		StateSet const& state_set;

		State(
			StateSet const& new_state_set,
			ProvinceInstance* new_capital,
			memory::vector<std::reference_wrapper<ProvinceInstance>>&& new_provinces,
			colony_status_t new_colony_status,
			PopsAggregateDeps const& pops_aggregate_deps
		);
		State(State&&) = delete;
		State(State const&) = delete;
		State& operator=(State&&) = delete;
		State& operator=(State const&) = delete;

		memory::string get_identifier() const;
		CountryInstance* get_owner() const;

		/* Runtime display-name override from `change_region_name`; empty means the region definition's
		 * name + localisation applies. */
		void set_custom_name(std::string_view new_name) {
			custom_name = memory::string { new_name };
		}
		[[nodiscard]] std::string_view get_custom_name() const {
			return custom_name;
		}
		[[nodiscard]] bool has_custom_name() const {
			return !custom_name.empty();
		}

		/* `flashpoint_tension` effect: clamps the resulting tension to [0, 100]. */
		void change_flashpoint_tension(fixed_point_t delta) {
			flashpoint_tension = std::clamp(flashpoint_tension + delta, fixed_point_t { 0 }, fixed_point_t { 100 });
		}

		constexpr bool is_colonial_state() const {
			return is_colonial(colony_status);
		}

		void update_gamestate();
	};

	struct Region;

	struct StateSet {
		friend struct StateManager;

		using states_t = memory::colony<State>;

	private:
		states_t PROPERTY(states);

	public:
		Region const& region;

		StateSet(Region const& new_region);

		size_t get_state_count() const;

		void update_gamestate();
	};

	struct MapInstance;

	/* Contains all current states.*/
	struct StateManager {
	private:
		memory::vector<StateSet> SPAN_PROPERTY(state_sets);

		bool add_state_set(
			MapInstance& map_instance, Region const& region,
			PopsAggregateDeps const& pops_aggregate_deps,
			forwardable_span<const Strata> strata_keys,
			forwardable_span<const PopType> pop_type_keys
		);

	public:
		/* Creates states from current province gamestate & regions, sets province state value.
		 * After this function, the `regions` property is unmanaged and must be carefully updated and
		 * validated by functions that modify it. */
		bool generate_states(
			MapDefinition const& map_definition,
			MapInstance& map_instance,
			PopsAggregateDeps const& pops_aggregate_deps,
			forwardable_span<const Strata> strata_keys,
			forwardable_span<const PopType> pop_type_keys
		);

		void reset();

		void update_gamestate();
	};
}

template<>
struct fmt::formatter<OpenVic::State> : fmt::formatter<string_view> {
	format_context::iterator format(OpenVic::State const& state, fmt::format_context& ctx) const;
};
