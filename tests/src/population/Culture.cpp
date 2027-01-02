#include "openvic-simulation/country/CountryDefinition.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/population/Culture.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/cultures.txt declares culture groups that own their cultures; loading requires the
 * graphical culture types to be locked first (culture groups reference them via `unit`). */
TEST_CASE("cultures.txt loads culture groups and cultures", "[cultures.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "cultures";

	CultureManager culture_manager {};
	REQUIRE(culture_manager.load_graphical_culture_type_file(
		Dataloader::parse_defines(fixture_root / "graphicalculturetype.txt").get_file_node()
	));

	CountryDefinitionManager country_definition_manager {};
	REQUIRE(culture_manager.load_culture_file(
		country_definition_manager, Dataloader::parse_defines(fixture_root / "cultures.txt").get_file_node()
	));

	const CultureGroup* culture_group = culture_manager.get_culture_group_by_identifier("test_group");
	REQUIRE(culture_group != nullptr);
	CHECK(culture_group->get_leader() == "test_leader");

	const Culture* culture = culture_manager.get_culture_by_identifier("test_culture");
	REQUIRE(culture != nullptr);
	CHECK(culture->radicalism == fixed_point_t { 1 });
	CHECK(culture->group.get_identifier() == "test_group");
}
