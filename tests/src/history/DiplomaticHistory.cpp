#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/history/DiplomaticHistory.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* history/diplomacy/*.txt declares starting alliances/vassals with start/end dates, and
 * history/wars/*.txt declares wars as dated blocks of attacker/defender changes. */
TEST_CASE("diplomacy history files load starting diplomacy and wars", "[Alliances.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR };

	Dataloader dataloader {};
	REQUIRE(dataloader.set_roots(Dataloader::path_vector_t { fixture_root / "countries" }, {}));

	DefinitionManager definition_manager {};
	auto graphical_cultures_parser = Dataloader::parse_defines(
		fixture_root / "countries" / "common" / "graphicalculturetype.txt"
	);
	REQUIRE(definition_manager.get_pop_manager().get_culture_manager().load_graphical_culture_type_file(
		graphical_cultures_parser.get_file_node()
	));
	auto countries_parser = Dataloader::parse_defines(fixture_root / "countries" / "common" / "countries.txt");
	REQUIRE(definition_manager.get_country_definition_manager().load_countries(
		definition_manager, dataloader, countries_parser.get_file_node()
	));

	auto wargoals_parser = Dataloader::parse_defines(fixture_root / "wargoals" / "cb_types.txt");
	REQUIRE(definition_manager.get_military_manager().get_wargoal_type_manager().load_wargoal_file(
		wargoals_parser
	));

	DefinitionManager const& const_definition_manager = definition_manager;
	DiplomaticHistoryManager diplomatic_history_manager {};

	auto alliances_parser = Dataloader::parse_defines(fixture_root / "diplomacy" / "Alliances.txt");
	REQUIRE(diplomatic_history_manager.load_diplomacy_history_file(
		const_definition_manager.get_country_definition_manager(), alliances_parser.get_file_node()
	));
	auto wars_parser = Dataloader::parse_defines(fixture_root / "diplomacy" / "TestWar.txt");
	REQUIRE(diplomatic_history_manager.load_war_history_file(
		definition_manager, wars_parser.get_file_node()
	));

	const Date start_date { 1836, 1, 1 };
	CHECK(diplomatic_history_manager.get_alliances(start_date).size() == 1);
	CHECK(diplomatic_history_manager.get_subjects(start_date).size() == 1);
	CHECK(diplomatic_history_manager.get_wars(start_date).size() == 1);
}
