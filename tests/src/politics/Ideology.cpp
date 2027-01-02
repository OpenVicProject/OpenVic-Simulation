#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/politics/Ideology.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/ideologies.txt declares ideology groups that own their ideologies; each ideology needs
 * a colour and the four political/social reform weight blocks. */
TEST_CASE("ideologies.txt loads ideology groups and ideologies", "[ideologies.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "politics" / "ideologies.txt";

	IdeologyManager ideology_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(ideology_manager.load_ideology_file(parser.get_file_node()));

	const IdeologyManager& ideologies = ideology_manager;
	CHECK(ideologies.get_ideology_group_by_identifier("test_group") != nullptr);
	const Ideology* ideology = ideologies.get_ideology_by_identifier("test_ideology");
	REQUIRE(ideology != nullptr);
	CHECK(ideology->get_identifier() == "test_ideology");
}
