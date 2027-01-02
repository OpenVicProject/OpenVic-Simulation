#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/economy/BuildingType.hpp"
#include "openvic-simulation/map/MapDefinition.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* map/positions.txt stores per-province model positions. Y coordinates are flipped against the
 * map height (zero here, so every y is negated), and text rotation/scale are kept as fixed
 * points. */
TEST_CASE("positions.txt loads per-province model positions", "[positions.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "map";

	MapDefinition map_definition {};
	REQUIRE(map_definition.set_max_provinces(province_index_t(4)));

	auto definitions_parser = Dataloader::parse_csv(fixture_root / "definition.csv");
	REQUIRE(map_definition.load_province_definitions(definitions_parser.get_lines()));

	BuildingTypeManager building_type_manager {};
	auto positions_parser = Dataloader::parse_defines(fixture_root / "positions.txt");
	REQUIRE(map_definition.load_province_positions(building_type_manager, positions_parser.get_file_node()));

	const MapDefinition& provinces = map_definition;
	const ProvinceDefinition* province = provinces.get_province_definition_from_number(1);
	REQUIRE(province != nullptr);

	CHECK(province->get_text_position().x == fixed_point_t { 10 });
	CHECK(province->get_text_position().y == fixed_point_t { -20 });
	CHECK(province->get_text_rotation() == fixed_point_t { 1 });
	CHECK(province->get_text_scale() == fixed_point_t { 2 });
	CHECK(province->get_unit_position().y == fixed_point_t { -40 });
	CHECK(province->get_town_position().y == fixed_point_t { -60 });
	CHECK(province->get_city_position().y == fixed_point_t { -80 });
}
