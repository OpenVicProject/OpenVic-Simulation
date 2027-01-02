#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/population/Religion.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/religion.txt declares religion groups that own their religions; each religion needs an
 * icon, colour and optional pagan flag. */
TEST_CASE("religion.txt loads religion groups and religions", "[religion.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "religions" / "religion.txt";

	ReligionManager religion_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(religion_manager.load_religion_file(parser.get_file_node()));

	const ReligionManager& religions = religion_manager;
	CHECK(religions.get_religion_group_by_identifier("test_group") != nullptr);
	const Religion* religion = religions.get_religion_by_identifier("test_religion");
	REQUIRE(religion != nullptr);
	CHECK(religion->get_identifier() == "test_religion");
	CHECK(!religion->pagan);
}
