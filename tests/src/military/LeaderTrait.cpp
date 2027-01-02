#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/military/LeaderTrait.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/traits.txt declares the leader personality and background traits with their leader
 * modifier effects. */
TEST_CASE("traits.txt loads leader traits", "[traits.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "leader_traits" / "traits.txt";

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	LeaderTraitManager leader_trait_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(leader_trait_manager.load_leader_traits_file(modifier_manager, parser.get_file_node()));

	const LeaderTraitManager& leader_traits = leader_trait_manager;
	CHECK(leader_traits.get_leader_trait_by_identifier("test_personality") != nullptr);
	CHECK(leader_traits.get_leader_trait_by_identifier("test_background") != nullptr);
	CHECK(leader_traits.get_personality_traits().size() == 1);
	CHECK(leader_traits.get_background_traits().size() == 1);
}
