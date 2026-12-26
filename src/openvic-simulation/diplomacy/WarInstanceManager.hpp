#pragma once

#include "openvic-simulation/core/memory/Vector.hpp"
#include "openvic-simulation/core/object/Date.hpp"
#include "openvic-simulation/utility/Getters.hpp"

namespace OpenVic {
	struct CountryInstance;
	struct WargoalType;

	/* A justified casus belli held by `owner` against `target`, valid until `expiry_date`. */
	struct CasusBelliInstance {
		CountryInstance* owner = nullptr;
		CountryInstance* target = nullptr;
		WargoalType const* wargoal_type = nullptr;
		Date expiry_date;
	};

	/* An active war between an attacker and a defender (allies and war score are future work). */
	struct WarInstance {
		CountryInstance* attacker = nullptr;
		CountryInstance* defender = nullptr;
		WargoalType const* attacker_goal = nullptr;
		WargoalType const* defender_goal = nullptr;
		Date start_date;
	};

	/* Mutable per-session war and casus belli state, owned by value on InstanceManager (never on
	 * DefinitionManager). Declaring/ending a war keeps CountryInstance::war_enemies and the relation
	 * manager's at_war flag in sync so the `war` condition stays consistent. */
	struct WarInstanceManager {
	private:
		memory::vector<CasusBelliInstance> SPAN_PROPERTY(casus_bellis);
		memory::vector<WarInstance> SPAN_PROPERTY(wars);

	public:
		bool add_casus_belli(
			CountryInstance& owner, CountryInstance& target, WargoalType const& wargoal_type, Date expiry_date
		);
		bool remove_casus_belli(
			CountryInstance const& owner, CountryInstance const& target, WargoalType const& wargoal_type
		);
		[[nodiscard]] bool has_casus_belli(CountryInstance const& owner, CountryInstance const& target) const;

		/* Creates a war and sets the at-war state. Returns null if the pair is already at war or the
		 * countries are identical. */
		WarInstance* declare_war(
			CountryInstance& attacker, CountryInstance& defender, Date today,
			WargoalType const* attacker_goal, WargoalType const* defender_goal
		);
		bool end_war(WarInstance& war);
		[[nodiscard]] WarInstance* get_war_between(CountryInstance const& a, CountryInstance const& b);

		/* Drops casus bellis whose expiry date has passed. */
		void tick(Date today);
	};
}
