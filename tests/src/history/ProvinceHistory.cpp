#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/history/ProvinceHistory.hpp"
#include "openvic-simulation/map/MapDefinition.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* history/provinces files load per-province history entries into the ProvinceHistoryManager;
 * a bare (undated) file populates the start-date entry. */
TEST_CASE("province history files load province history entries", "[province_history]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "province_history";
	const std::filesystem::path definitions_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "map" / "definition.csv";

	DefinitionManager definition_manager {};
	MapDefinition& map_definition = definition_manager.get_map_definition();
	REQUIRE(map_definition.set_max_provinces(province_index_t(4)));

	auto definitions_parser = Dataloader::parse_csv(definitions_path);
	REQUIRE(map_definition.load_province_definitions(definitions_parser.get_lines()));

	const MapDefinition& provinces = map_definition;
	const ProvinceDefinition* province = provinces.get_province_definition_from_number(1);
	REQUIRE(province != nullptr);

	ProvinceHistoryManager history_manager { definition_manager };
	auto history_parser = Dataloader::parse_defines(fixture_root / "province_1.txt");
	REQUIRE(history_manager.load_province_history_file(
		definition_manager, *province, history_parser.get_file_node()
	));

	const ProvinceHistoryMap* history = history_manager.get_province_history(province);
	REQUIRE(history != nullptr);
	REQUIRE(history->get_entries().size() == 1);

	const ProvinceHistoryEntry& entry = *history->get_entries().begin()->second;
	REQUIRE(entry.get_life_rating().has_value());
	CHECK(*entry.get_life_rating() == life_rating_t { 4 });
	REQUIRE(entry.get_slave().has_value());
	CHECK(!*entry.get_slave());
}
