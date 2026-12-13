#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/economy/BuildingType.hpp"
#include "openvic-simulation/economy/GoodDefinition.hpp"
#include "openvic-simulation/economy/production/ProductionType.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/buildings.txt defines the building types: type/max_level/goods_cost/time plus the
 * visibility/onmap presentation flags; unrecognised keys are base-province modifiers. */
TEST_CASE("buildings.txt loads building types", "[buildings.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "buildings" / "buildings.txt";

	GoodDefinitionManager good_definition_manager {};
	ProductionTypeManager production_type_manager {};
	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	BuildingTypeManager building_type_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(building_type_manager.load_buildings_file(
		good_definition_manager, production_type_manager, modifier_manager, parser.get_file_node()
	));

	const BuildingType* building = building_type_manager.get_building_type_by_identifier("test_building");
	REQUIRE(building != nullptr);
	CHECK(building->get_identifier() == "test_building");
	CHECK(building->max_level == building_level_t { 2 });

	CHECK(building_type_manager.get_infrastructure_building_type() != nullptr);
	CHECK(building_type_manager.get_infrastructure_building_type()->get_identifier() == "test_infrastructure");
	CHECK(building_type_manager.get_port_building_type() != nullptr);
	CHECK(building_type_manager.get_port_building_type()->get_identifier() == "test_port");
}
