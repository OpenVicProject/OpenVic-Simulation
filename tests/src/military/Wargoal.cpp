#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/military/Wargoal.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/cb_types.txt declares casus belli (wargoals); the peace_order block lists them in
 * peace-deal order and is skipped by the wargoal loader. */
TEST_CASE("cb_types.txt loads wargoal types", "[cb_types.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "wargoals" / "cb_types.txt";

	WargoalTypeManager wargoal_type_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(wargoal_type_manager.load_wargoal_file(parser));

	const WargoalTypeManager& wargoals = wargoal_type_manager;
	const WargoalType* wargoal = wargoals.get_wargoal_type_by_identifier("test_cb");
	REQUIRE(wargoal != nullptr);
	CHECK(wargoal->get_war_name() == "TEST_WAR");
}
