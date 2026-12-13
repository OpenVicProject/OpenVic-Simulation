#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/map/Crime.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/crime.txt declares crime modifiers: province modifier effects plus icon/active and a
 * province-scoped trigger that is stored for the scripting layer. */
TEST_CASE("crime.txt loads crime modifiers", "[crime.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "crimes" / "crime.txt";

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	CrimeManager crime_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(crime_manager.load_crime_modifiers(modifier_manager, parser.get_file_node()));

	const Crime* crime = crime_manager.get_crime_modifier_by_identifier("test_crime");
	REQUIRE(crime != nullptr);
	CHECK(crime->icon == 1);
	CHECK(crime->is_default_active);
}
