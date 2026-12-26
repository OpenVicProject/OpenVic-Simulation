#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/economy/BuildingType.hpp"
#include "openvic-simulation/military/UnitType.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"
#include "openvic-simulation/research/Technology.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/technology.txt declares technology folders/areas and schools (schools carry
 * technology modifier effects such as the research bonuses); technologies/*.txt then define
 * the technologies themselves inside those areas. */
TEST_CASE("technology files load folders, schools and technologies", "[technology.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "technologies";

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	TechnologyManager technology_manager {};
	auto technology_parser = Dataloader::parse_defines(fixture_root / "technology.txt");
	REQUIRE(technology_manager.load_technology_file_folders_and_areas(technology_parser.get_file_node()));
	REQUIRE(technology_manager.load_technology_file_schools(
		modifier_manager, technology_parser.get_file_node()
	));

	UnitTypeManager unit_type_manager {};
	BuildingTypeManager building_type_manager {};
	auto technologies_parser = Dataloader::parse_defines(fixture_root / "test_tech.txt");
	REQUIRE(technology_manager.load_technologies_file(
		modifier_manager, unit_type_manager, building_type_manager, technologies_parser.get_file_node()
	));

	const TechnologyManager& technologies = technology_manager;
	CHECK(technologies.get_technology_folder_by_identifier("test_folder") != nullptr);
	CHECK(technologies.get_technology_area_by_identifier("test_area") != nullptr);
	CHECK(technologies.get_technology_school_by_identifier("test_school") != nullptr);

	const Technology* technology = technologies.get_technology_by_identifier("test_tech");
	REQUIRE(technology != nullptr);
	CHECK(technology->year == 1836);
	CHECK(technology->cost == fixed_point_t { 3600 });
}
