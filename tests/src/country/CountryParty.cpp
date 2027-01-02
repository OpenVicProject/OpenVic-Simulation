#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/country/CountryDefinition.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/politics/IssueManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* Country data files (common/countries/*.txt) declare each political party: name, term dates,
 * ideology, and one policy per party policy group. Policies and ideologies must be loaded
 * first, following the real load order. */
TEST_CASE("country data files load political parties", "[country_party]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR };

	Dataloader dataloader {};
	REQUIRE(dataloader.set_roots(Dataloader::path_vector_t { fixture_root / "country_parties" }, {}));

	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_modifier_manager().setup_modifier_effects());

	auto graphical_cultures_parser = Dataloader::parse_defines(
		fixture_root / "country_parties" / "common" / "graphicalculturetype.txt"
	);
	REQUIRE(definition_manager.get_pop_manager().get_culture_manager().load_graphical_culture_type_file(
		graphical_cultures_parser.get_file_node()
	));

	auto ideologies_parser = Dataloader::parse_defines(fixture_root / "politics" / "ideologies.txt");
	REQUIRE(definition_manager.get_politics_manager().get_ideology_manager().load_ideology_file(
		ideologies_parser.get_file_node()
	));
	auto issues_parser = Dataloader::parse_defines(fixture_root / "politics" / "issues.txt");
	REQUIRE(definition_manager.get_politics_manager().get_issue_manager().load_issues_file(
		definition_manager.get_modifier_manager(), issues_parser.get_file_node()
	));

	CountryDefinitionManager& country_definition_manager = definition_manager.get_country_definition_manager();
	auto countries_parser = Dataloader::parse_defines(
		fixture_root / "country_parties" / "common" / "countries.txt"
	);
	REQUIRE(country_definition_manager.load_countries(
		definition_manager, dataloader, countries_parser.get_file_node()
	));

	const CountryDefinitionManager& country_definitions = country_definition_manager;
	const CountryDefinition* country = country_definitions.get_country_definition_by_identifier("TST");
	REQUIRE(country != nullptr);

	const CountryParty* party = country->get_party_by_identifier("TST_party");
	REQUIRE(party != nullptr);
	REQUIRE(party->ideology != nullptr);
	CHECK(party->ideology->get_identifier() == "test_ideology");
}
