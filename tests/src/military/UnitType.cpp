#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/economy/GoodDefinition.hpp"
#include "openvic-simulation/map/TerrainType.hpp"
#include "openvic-simulation/military/UnitType.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* units/*.txt declares land regiments and naval ships; the shared keys (icon/sprite/priority/
 * strength/speed/costs) are mandatory for both branches, the combat stats differ per branch. */
TEST_CASE("units files load land regiment types", "[unit_type]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "units" / "artillery.txt";

	GoodDefinitionManager good_definition_manager {};
	TerrainTypeManager terrain_type_manager {};
	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	UnitTypeManager unit_type_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(unit_type_manager.load_unit_type_file(
		good_definition_manager, terrain_type_manager, modifier_manager, parser
	));

	const UnitTypeManager& unit_types = unit_type_manager;
	const RegimentType* regiment = unit_types.get_regiment_type_by_identifier("test_unit");
	REQUIRE(regiment != nullptr);
	CHECK(regiment->get_identifier() == "test_unit");
}
