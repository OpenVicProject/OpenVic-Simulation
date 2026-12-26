#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/map/MapDefinition.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* map/adjacencies.csv adds special adjacencies on top of the standard ones generated from the
 * province image. The fixture map is 4x1 with provinces [1, 1, 2, 3], so 1-2 and 2-3 are
 * generated, and the CSV adds a land adjacency 1-3. */
TEST_CASE("adjacencies.csv adds adjacencies to the generated map", "[adjacencies.csv]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "map";

	MapDefinition map_definition {};
	REQUIRE(map_definition.set_max_provinces(province_index_t(4)));

	auto definitions_parser = Dataloader::parse_csv(fixture_root / "definition.csv");
	REQUIRE(map_definition.load_province_definitions(definitions_parser.get_lines()));

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());
	auto terrain_parser = Dataloader::parse_defines(fixture_root / "terrain.txt");
	REQUIRE(map_definition.get_terrain_type_manager().load_terrain_types(
		modifier_manager, terrain_parser.get_file_node()
	));

	REQUIRE(map_definition.load_map_images(
		fixture_root / "province.bmp", fixture_root / "terrain.bmp", fixture_root / "rivers.bmp", true
	));
	CHECK(map_definition.get_width() == 4);
	CHECK(map_definition.get_height() == 1);

	auto adjacencies_parser = Dataloader::parse_csv(fixture_root / "adjacencies.csv");
	REQUIRE(map_definition.generate_and_load_province_adjacencies(adjacencies_parser.get_lines()));

	const MapDefinition& provinces = map_definition;
	const ProvinceDefinition* first = provinces.get_province_definition_from_number(1);
	const ProvinceDefinition* second = provinces.get_province_definition_from_number(2);
	const ProvinceDefinition* third = provinces.get_province_definition_from_number(3);
	REQUIRE(first != nullptr);
	REQUIRE(second != nullptr);
	REQUIRE(third != nullptr);

	CHECK(first->is_adjacent_to(*second));
	CHECK(second->is_adjacent_to(*third));

	const ProvinceDefinition::adjacency_t* special = first->get_adjacency_to(*third);
	REQUIRE(special != nullptr);
	CHECK(special->get_type() == ProvinceDefinition::adjacency_t::type_t::LAND);
}
