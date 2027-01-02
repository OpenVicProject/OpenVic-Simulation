#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"
#include "openvic-simulation/politics/NationalValue.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/nationalvalues.txt maps a national value to a base-country modifier applied while it
 * is active. */
TEST_CASE("nationalvalues.txt loads national value modifiers", "[nationalvalues.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "politics" / "nationalvalues.txt";

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	NationalValueManager national_value_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(national_value_manager.load_national_values_file(modifier_manager, parser.get_file_node()));

	const NationalValueManager& national_values = national_value_manager;
	const NationalValue* national_value = national_values.get_national_value_by_identifier("test_value");
	REQUIRE(national_value != nullptr);
	const ModifierEffectCache& effects = modifier_manager.get_modifier_effect_cache();
	CHECK(national_value->get_effect(*effects.get_tax_efficiency()) == fixed_point_t { 3 });
}
