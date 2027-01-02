#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/history/ProvinceHistory.hpp"
#include "openvic-simulation/population/Religion.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* history/pops/*.txt maps province identifiers to pop-type dictionaries; each pop type holds
 * its pop bases (culture/religion/size/militancy/consciousness). Pop types, cultures and
 * religions must all be loaded first. */
TEST_CASE("pop history files load province pop bases", "[pop_history]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR };

	DefinitionManager definition_manager {};
	{
		auto defines_parser = Dataloader::parse_lua_defines(
			std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "defines" / "defines.lua"
		);
		REQUIRE(definition_manager.get_define_manager().load_defines_file(defines_parser.get_file_node()));
	}

	MapDefinition& map_definition = definition_manager.get_map_definition();
	REQUIRE(map_definition.set_max_provinces(province_index_t(4)));
	auto definitions_parser = Dataloader::parse_csv(fixture_root / "map" / "definition.csv");
	REQUIRE(map_definition.load_province_definitions(definitions_parser.get_lines()));

	ReligionManager& religion_manager = definition_manager.get_pop_manager().get_religion_manager();
	auto religions_parser = Dataloader::parse_defines(fixture_root / "religions" / "religion.txt");
	REQUIRE(religion_manager.load_religion_file(religions_parser.get_file_node()));

	CultureManager& culture_manager = definition_manager.get_pop_manager().get_culture_manager();
	auto graphical_cultures_parser = Dataloader::parse_defines(
		fixture_root / "cultures" / "graphicalculturetype.txt"
	);
	REQUIRE(culture_manager.load_graphical_culture_type_file(graphical_cultures_parser.get_file_node()));
	auto cultures_parser = Dataloader::parse_defines(fixture_root / "cultures" / "cultures.txt");
	REQUIRE(culture_manager.load_culture_file(
		definition_manager.get_country_definition_manager(), cultures_parser.get_file_node()
	));

	GoodDefinitionManager& good_definition_manager = definition_manager.get_economy_manager().get_good_definition_manager();
	auto goods_parser = Dataloader::parse_defines(fixture_root / "goods" / "goods.txt");
	REQUIRE(good_definition_manager.load_goods_file(goods_parser.get_file_node()));

	IdeologyManager& ideology_manager = definition_manager.get_politics_manager().get_ideology_manager();
	auto ideologies_parser = Dataloader::parse_defines(fixture_root / "politics" / "ideologies.txt");
	REQUIRE(ideology_manager.load_ideology_file(ideologies_parser.get_file_node()));

	PopManager& pop_manager = definition_manager.get_pop_manager();
	REQUIRE(pop_manager.setup_stratas());
	auto pop_type_parser = Dataloader::parse_defines(fixture_root / "pop_types" / "poptype_farmer.txt");
	REQUIRE(pop_manager.load_pop_type_file(
		"test_farmer", good_definition_manager, ideology_manager, pop_type_parser.get_file_node()
	));

	ProvinceHistoryManager province_history_manager { definition_manager };
	auto pop_history_parser = Dataloader::parse_defines(fixture_root / "pop_history" / "pop_history.txt");
	REQUIRE(province_history_manager.load_pop_history_file(
		definition_manager, Date { 1836, 1, 1 }, pop_history_parser.get_file_node(), nullptr
	));

	const MapDefinition& provinces = map_definition;
	const ProvinceDefinition* province = provinces.get_province_definition_from_number(1);
	REQUIRE(province != nullptr);
	const ProvinceHistoryMap* history = province_history_manager.get_province_history(province);
	REQUIRE(history != nullptr);
	const ProvinceHistoryEntry* entry = history->get_entry(Date { 1836, 1, 1 });
	REQUIRE(entry != nullptr);
	CHECK(entry->get_pops().size() == 1);
}
