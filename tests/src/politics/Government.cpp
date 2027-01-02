#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/politics/Government.hpp"
#include "openvic-simulation/politics/Ideology.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/governments.txt declares government types: appoint_ruling_party is mandatory, the
 * election/duration/flagType keys are optional, and every other key names an ideology the
 * government allows. Ideologies must be loaded first. */
TEST_CASE("governments.txt loads government types", "[governments.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "politics";

	IdeologyManager ideology_manager {};
	auto ideologies_parser = Dataloader::parse_defines(fixture_root / "ideologies.txt");
	REQUIRE(ideology_manager.load_ideology_file(ideologies_parser.get_file_node()));

	GovernmentTypeManager government_type_manager {};
	auto parser = Dataloader::parse_defines(fixture_root / "governments.txt");
	REQUIRE(government_type_manager.load_government_types_file(ideology_manager, parser.get_file_node()));

	const GovernmentTypeManager& governments = government_type_manager;
	const GovernmentType* monarchy = governments.get_government_type_by_identifier("test_monarchy");
	REQUIRE(monarchy != nullptr);
	CHECK(!monarchy->holds_elections);
	CHECK(monarchy->can_appoint_ruling_party);
	CHECK(monarchy->get_flag_type() == "monarchy");

	const GovernmentType* republic = governments.get_government_type_by_identifier("test_republic");
	REQUIRE(republic != nullptr);
	CHECK(republic->holds_elections);
	CHECK(!republic->can_appoint_ruling_party);
}
