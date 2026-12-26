#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/country/CountryDefinition.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/history/CountryHistory.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* history/countries/*.txt holds dated country history entries (prestige, plurality, government,
 * upper house, ...); the loader requires the ideology and government type key sets up front. */
TEST_CASE("country history files load dated country entries", "[country_history]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR };

	Dataloader dataloader {};
	REQUIRE(dataloader.set_roots(Dataloader::path_vector_t { fixture_root / "countries" }, {}));

	DefinitionManager definition_manager {};
	{
		auto defines_parser = Dataloader::parse_lua_defines(
			fixture_root / "defines" / "defines.lua"
		);
		REQUIRE(definition_manager.get_define_manager().load_defines_file(defines_parser.get_file_node()));
	}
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
	auto colours_parser = Dataloader::parse_defines(
		fixture_root / "countries" / "common" / "country_colors.txt"
	);
	REQUIRE(definition_manager.get_country_definition_manager().load_country_colours(
		colours_parser.get_file_node()
	));

	auto ideologies_parser = Dataloader::parse_defines(fixture_root / "politics" / "ideologies.txt");
	REQUIRE(definition_manager.get_politics_manager().get_ideology_manager().load_ideology_file(
		ideologies_parser.get_file_node()
	));
	auto governments_parser = Dataloader::parse_defines(fixture_root / "politics" / "governments.txt");
	REQUIRE(definition_manager.get_politics_manager().get_government_type_manager().load_government_types_file(
		definition_manager.get_politics_manager().get_ideology_manager(), governments_parser.get_file_node()
	));

	DefinitionManager const& const_definition_manager = definition_manager;
	const CountryDefinition* country =
		const_definition_manager.get_country_definition_manager().get_country_definition_by_identifier("TST");
	REQUIRE(country != nullptr);

	CountryHistoryManager country_history_manager {};
	auto history_parser = Dataloader::parse_defines(fixture_root / "country_history" / "TST.txt");
	REQUIRE(country_history_manager.load_country_history_file(
		definition_manager, dataloader, *country,
		const_definition_manager.get_politics_manager().get_ideology_manager().get_ideologies(),
		const_definition_manager.get_politics_manager().get_government_type_manager().get_government_types(),
		history_parser.get_file_node()
	));

	const CountryHistoryMap* history = country_history_manager.get_country_history(*country);
	REQUIRE(history != nullptr);
	const CountryHistoryEntry* entry = history->get_entry(Date { 1836, 1, 1 });
	REQUIRE(entry != nullptr);
	REQUIRE(entry->get_prestige().has_value());
	CHECK(*entry->get_prestige() == fixed_point_t { 10 });
	REQUIRE(entry->get_plurality().has_value());
	CHECK(*entry->get_plurality() == fixed_point_t { 1 });
}
