#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/map/TerrainType.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* map/terrain.txt first sets the texture limit, then the terrain categories (movement cost,
 * colour, water flag and modifier-style terrain keys), then the terrain type mappings that
 * reference a category. The mappings must follow the categories in the file. */
TEST_CASE("terrain.txt loads terrain categories and mappings", "[terrain.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "map" / "terrain.txt";

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	TerrainTypeManager terrain_type_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(terrain_type_manager.load_terrain_types(modifier_manager, parser.get_file_node()));

	const TerrainType* land = terrain_type_manager.get_terrain_type_by_identifier("test_land");
	REQUIRE(land != nullptr);
	CHECK(!land->is_water);
	CHECK(land->get_movement_cost() == fixed_point_t { 1 });
	CHECK(land->get_defence_bonus() == fixed_point_t::_0_50);

	const TerrainType* water = terrain_type_manager.get_terrain_type_by_identifier("test_water");
	REQUIRE(water != nullptr);
	CHECK(water->is_water);

	CHECK(terrain_type_manager.get_terrain_type_mapping_count() == 1);
	const TerrainTypeMapping* mapping =
		terrain_type_manager.get_terrain_type_mapping_by_identifier("test_land_mapping");
	REQUIRE(mapping != nullptr);
	CHECK(mapping->type.get_identifier() == "test_land");
}
