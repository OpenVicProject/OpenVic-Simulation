#include "CrisisManager.hpp"

#include <algorithm>

#include "openvic-simulation/country/CountryInstance.hpp"

using namespace OpenVic;

void CrisisManager::add_crisis_temperature(fixed_point_t delta) {
	temperature = std::clamp(temperature + delta, fixed_point_t { 0 }, fixed_point_t { 100 });
}

bool CrisisManager::add_crisis_interest(CountryInstance& country) {
	interested_countries.emplace(&country);
	return true;
}

bool CrisisManager::has_crisis_interest(CountryInstance const& country) const {
	return interested_countries.contains(&country);
}
