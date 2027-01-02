#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/economy/GoodDefinition.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"
#include "openvic-simulation/politics/Ideology.hpp"
#include "openvic-simulation/politics/NationalFocus.hpp"
#include "openvic-simulation/population/PopManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/national_focus.txt declares national focus groups that own their foci; a focus needs
 * an icon and may carry a county modifier block, loyalty/railroad/goods/pop encouragement and a
 * limit trigger. */
TEST_CASE("national_focus.txt loads national focus groups", "[national_focus.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "national_focus" / "national_focus.txt";

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	PopManager pop_manager {};
	REQUIRE(pop_manager.setup_stratas());
	IdeologyManager ideology_manager {};
	GoodDefinitionManager good_definition_manager {};

	NationalFocusManager national_focus_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(national_focus_manager.load_national_foci_file(
		pop_manager, ideology_manager, good_definition_manager, modifier_manager, parser.get_file_node()
	));

	const NationalFocusManager& national_foci = national_focus_manager;
	CHECK(national_foci.get_national_focus_group_by_identifier("test_group") != nullptr);
	CHECK(national_foci.get_national_focus_by_identifier("test_focus") != nullptr);
}
