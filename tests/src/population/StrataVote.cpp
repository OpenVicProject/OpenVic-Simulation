#include "openvic-simulation/population/PopValuesFromProvince.hpp"

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* The strata-scoped `<strata>_vote` modifier scales the strata's relative voting weight
 * (weight = 1 + modifier). */
TEST_CASE("strata vote modifiers scale voting weight", "[strata_vote]") {
	CHECK(PopStrataValuesFromProvince::calculate_voting_weight(fixed_point_t::_0) == fixed_point_t::_1);
	CHECK(PopStrataValuesFromProvince::calculate_voting_weight(fixed_point_t::_0_50) ==
		fixed_point_t::_1 + fixed_point_t::_0_50);
	CHECK(PopStrataValuesFromProvince::calculate_voting_weight(fixed_point_t::_1) ==
		fixed_point_t { 2 });
}
