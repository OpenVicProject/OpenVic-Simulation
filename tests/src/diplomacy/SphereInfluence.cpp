#include "openvic-simulation/country/CountryInstanceManager.hpp"

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* Monthly sphere influence accumulates within [0, MAX_INFLUENCE]: the monthly tick adds the
 * great-power base gain (with neighbour/sphere bonuses) and decays rival-sphere influence. */
TEST_CASE("monthly sphere influence accumulates and clamps", "[sphere_influence]") {
	CHECK(CountryInstanceManager::calculate_monthly_influence(90, 15, 100) == 100);
	CHECK(CountryInstanceManager::calculate_monthly_influence(10, 15, 100) == 25);
	CHECK(CountryInstanceManager::calculate_monthly_influence(5, -10, 100) == 0);
	CHECK(CountryInstanceManager::calculate_monthly_influence(100, -20, 100) == 80);
	CHECK(CountryInstanceManager::calculate_monthly_influence(0, 0, 50) == 0);
}
