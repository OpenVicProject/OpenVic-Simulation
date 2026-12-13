#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/map/MapDefinition.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* map/definition.csv defines the province registry: identifier, colour columns, then per-row
 * data. The loader locks the registry once every row has been read. */
TEST_CASE("definition.csv loads the province registry", "[definition.csv]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "map" / "definition.csv";

	MapDefinition map_definition {};
	REQUIRE(map_definition.set_max_provinces(province_index_t(4)));

	auto parser = Dataloader::parse_csv(fixture_path);
	REQUIRE(map_definition.load_province_definitions(parser.get_lines()));

	const MapDefinition& provinces = map_definition;
	CHECK(provinces.get_province_definition_from_number(1) != nullptr);
	CHECK(provinces.get_province_definition_from_number(3) != nullptr);
	CHECK(provinces.get_province_definition_from_number(4) == nullptr);

	const ProvinceDefinition* first = provinces.get_province_definition_from_number(1);
	REQUIRE(first != nullptr);
	CHECK(first->get_identifier() == "1");
	CHECK(first->get_province_number() == 1);
	const ProvinceDefinition* third = provinces.get_province_definition_from_number(3);
	REQUIRE(third != nullptr);
	CHECK(third->get_province_number() == 3);
}
