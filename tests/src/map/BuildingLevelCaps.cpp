#include "openvic-simulation/map/ProvinceInstance.hpp"

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* Building levels are capped by the building type's max level and the owner's technology caps
 * (max_fort/max_naval_base/max_railroad); railroads are additionally floored by the terrain's
 * min_build_railroad. */
TEST_CASE("building level changes respect technology caps and terrain floors", "[building_level_caps]") {
	CHECK(ProvinceInstance::calculate_building_level_cap(
		building_level_t { 2 }, fixed_point_t::_0, building_level_t { 5 }
	) == building_level_t { 2 });
	CHECK(ProvinceInstance::calculate_building_level_cap(
		building_level_t { 5 }, fixed_point_t { 1 }, building_level_t { 3 }
	) == building_level_t { 1 });
	CHECK(ProvinceInstance::calculate_building_level_cap(
		building_level_t { 5 }, fixed_point_t { 3 }, building_level_t { 2 }
	) == building_level_t { 2 });
	CHECK(ProvinceInstance::calculate_building_level_cap(
		building_level_t { 5 }, fixed_point_t::_0, building_level_t { 0 }
	) == building_level_t { 0 });

	CHECK(ProvinceInstance::calculate_railroad_build_floor(
		fixed_point_t::_1, building_level_t { 0 }
	) == building_level_t { 1 });
	CHECK(ProvinceInstance::calculate_railroad_build_floor(
		fixed_point_t::_0, building_level_t { 2 }
	) == building_level_t { 2 });
	CHECK(ProvinceInstance::calculate_railroad_build_floor(
		fixed_point_t { 2 }, building_level_t { 0 }
	) == building_level_t { 2 });
}
