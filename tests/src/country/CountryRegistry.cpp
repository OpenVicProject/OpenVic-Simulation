#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/country/CountryDefinition.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/countries.txt maps tags to common/countries/*.txt data files; each data file needs a
 * colour and a graphical culture type (loaded first), and country_colors.txt then assigns the
 * three unit colours per tag. */
TEST_CASE("countries.txt and country_colors.txt load the country registry", "[countries.txt][country_colors.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "countries" / "common";

	Dataloader dataloader {};
	REQUIRE(dataloader.set_roots(Dataloader::path_vector_t { fixture_root.parent_path() }, {}));

	DefinitionManager definition_manager {};
	CultureManager& culture_manager = definition_manager.get_pop_manager().get_culture_manager();
	auto graphical_cultures_parser = Dataloader::parse_defines(fixture_root / "graphicalculturetype.txt");
	REQUIRE(culture_manager.load_graphical_culture_type_file(graphical_cultures_parser.get_file_node()));

	CountryDefinitionManager& country_definition_manager = definition_manager.get_country_definition_manager();
	auto countries_parser = Dataloader::parse_defines(fixture_root / "countries.txt");
	REQUIRE(country_definition_manager.load_countries(definition_manager, dataloader, countries_parser.get_file_node()));

	auto colours_parser = Dataloader::parse_defines(fixture_root / "country_colors.txt");
	REQUIRE(country_definition_manager.load_country_colours(colours_parser.get_file_node()));

	const CountryDefinitionManager& country_definitions = country_definition_manager;
	const CountryDefinition* country = country_definitions.get_country_definition_by_identifier("TST");
	REQUIRE(country != nullptr);
	CHECK(country->get_identifier() == "TST");
	CHECK(country->get_primary_unit_colour() != colour_t::null());
}
