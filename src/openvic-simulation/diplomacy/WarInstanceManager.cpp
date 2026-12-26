#include "WarInstanceManager.hpp"

#include <algorithm>

#include "openvic-simulation/country/CountryInstance.hpp"

using namespace OpenVic;

bool WarInstanceManager::add_casus_belli(
	CountryInstance& owner, CountryInstance& target, WargoalType const& wargoal_type, Date expiry_date
) {
	if (&owner == &target) {
		return false;
	}
	for (CasusBelliInstance& casus_belli : casus_bellis) {
		if (casus_belli.owner == &owner && casus_belli.target == &target && casus_belli.wargoal_type == &wargoal_type) {
			casus_belli.expiry_date = expiry_date;
			return true;
		}
	}
	casus_bellis.push_back({ &owner, &target, &wargoal_type, expiry_date });
	return true;
}

bool WarInstanceManager::remove_casus_belli(
	CountryInstance const& owner, CountryInstance const& target, WargoalType const& wargoal_type
) {
	return std::erase_if(casus_bellis, [&owner, &target, &wargoal_type](CasusBelliInstance const& casus_belli) -> bool {
		return casus_belli.owner == &owner && casus_belli.target == &target
			&& casus_belli.wargoal_type == &wargoal_type;
	}) > 0;
}

bool WarInstanceManager::has_casus_belli(CountryInstance const& owner, CountryInstance const& target) const {
	for (CasusBelliInstance const& casus_belli : casus_bellis) {
		if (casus_belli.owner == &owner && casus_belli.target == &target) {
			return true;
		}
	}
	return false;
}

WarInstance* WarInstanceManager::get_war_between(CountryInstance const& a, CountryInstance const& b) {
	for (WarInstance& war : wars) {
		if ((war.attacker == &a && war.defender == &b) || (war.attacker == &b && war.defender == &a)) {
			return &war;
		}
	}
	return nullptr;
}

WarInstance* WarInstanceManager::declare_war(
	CountryInstance& attacker, CountryInstance& defender, Date today,
	WargoalType const* attacker_goal, WargoalType const* defender_goal
) {
	if (&attacker == &defender || get_war_between(attacker, defender) != nullptr) {
		return nullptr;
	}
	attacker.set_at_war_with(defender, true);
	wars.push_back({ &attacker, &defender, attacker_goal, defender_goal, today });
	return &wars.back();
}

bool WarInstanceManager::end_war(WarInstance& war) {
	const size_t index = static_cast<size_t>(&war - wars.data());
	if (index >= wars.size()) {
		return false;
	}
	WarInstance& ended = wars[index];
	if (ended.attacker != nullptr && ended.defender != nullptr) {
		ended.attacker->set_at_war_with(*ended.defender, false);
	}
	wars.erase(wars.begin() + static_cast<std::ptrdiff_t>(index));
	return true;
}

void WarInstanceManager::tick(Date today) {
	/* Keep casus bellis valid through their expiry day, dropping them the day after. */
	std::erase_if(casus_bellis, [today](CasusBelliInstance const& casus_belli) -> bool {
		return casus_belli.expiry_date < today;
	});
}
