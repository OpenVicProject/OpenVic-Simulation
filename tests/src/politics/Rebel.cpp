#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/politics/Government.hpp"
#include "openvic-simulation/politics/Ideology.hpp"
#include "openvic-simulation/politics/Rebel.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/rebel_types.txt declares rebel types with the many mandatory flags (area, government
 * map, defection/independence handling, AI behaviour flags) plus conditional weights. The
 * government map maps each government type to the government it rebels into. */
TEST_CASE("rebel_types.txt loads rebel types", "[rebel_types.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "politics";

	IdeologyManager ideology_manager {};
	auto ideologies_parser = Dataloader::parse_defines(fixture_root / "ideologies.txt");
	REQUIRE(ideology_manager.load_ideology_file(ideologies_parser.get_file_node()));

	GovernmentTypeManager government_type_manager {};
	auto governments_parser = Dataloader::parse_defines(fixture_root / "governments.txt");
	REQUIRE(government_type_manager.load_government_types_file(
		ideology_manager, governments_parser.get_file_node()
	));

	RebelManager rebel_manager {};
	auto parser = Dataloader::parse_defines(fixture_root / "rebel_types.txt");
	REQUIRE(rebel_manager.load_rebels_file(ideology_manager, government_type_manager, parser.get_file_node()));

	const RebelManager& rebels = rebel_manager;
	const RebelType* rebel_type = rebels.get_rebel_type_by_identifier("test_rebel");
	REQUIRE(rebel_type != nullptr);
	CHECK(rebel_type->desired_governments.size() == 1);
	REQUIRE(rebel_type->ideology != nullptr);
	CHECK(rebel_type->ideology->get_identifier() == "test_ideology");
}
