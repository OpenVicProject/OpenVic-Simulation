#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/event_modifiers.txt, static_modifiers.txt and triggered_modifiers.txt all go through
 * ModifierManager: event/triggered blocks are ModifierValues keyed by ModifierEffects, and the
 * static file must define every key the StaticModifierCache requires (ONE_EXACTLY). */
TEST_CASE(
	"Event, static and triggered modifiers load through ModifierManager",
	"[event_modifiers.txt][static_modifiers.txt][triggered_modifiers.txt]"
) {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "modifiers";

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	REQUIRE(modifier_manager.load_event_modifiers(
		Dataloader::parse_defines(fixture_root / "event_modifiers.txt").get_file_node()
	));
	REQUIRE(modifier_manager.load_static_modifiers(
		Dataloader::parse_defines(fixture_root / "static_modifiers.txt").get_file_node()
	));
	modifier_manager.lock_event_modifiers();
	REQUIRE(modifier_manager.load_triggered_modifiers(
		Dataloader::parse_defines(fixture_root / "triggered_modifiers.txt").get_file_node()
	));

	ModifierEffectCache const& effects = modifier_manager.get_modifier_effect_cache();

	const IconModifier* event_modifier = modifier_manager.get_event_modifier_by_identifier("test_event_modifier");
	REQUIRE(event_modifier != nullptr);
	CHECK(event_modifier->icon == 3);
	CHECK(event_modifier->get_effect(*effects.get_movement_cost_percentage_change()) == fixed_point_t { 20 });

	const Modifier& war = modifier_manager.get_static_modifier_cache().get_war();
	CHECK(war.get_effect(*effects.get_tax_efficiency()) == fixed_point_t { 2 });

	const TriggeredModifier* triggered =
		modifier_manager.get_triggered_modifier_by_identifier("test_triggered_modifier");
	REQUIRE(triggered != nullptr);
	CHECK(triggered->get_effect(*effects.get_tax_efficiency()) == fixed_point_t { 1 });
}
