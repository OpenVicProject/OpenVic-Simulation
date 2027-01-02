#include "openvic-simulation/country/CountryInstance.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/modifier/ModifierEffectCache.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"
#include "openvic-simulation/modifier/ModifierValue.hpp"
#include "openvic-simulation/research/Technology.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* Technology school bonuses (`<army|navy|commerce|culture|industry>_tech_research_bonus`) scale
 * the country's daily research points for the folder being researched, and the folder maps onto
 * the matching school effect. */
TEST_CASE("technology folder school bonuses scale daily research", "[research_bonus]") {
	CHECK(CountryInstance::calculate_folder_research_points(
		fixed_point_t { 10 }, fixed_point_t::_0_50
	) == fixed_point_t { 15 });
	CHECK(CountryInstance::calculate_folder_research_points(
		fixed_point_t { 10 }, fixed_point_t::_0
	) == fixed_point_t { 10 });

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());
	TechnologyManager technology_manager {};
	auto parser = Dataloader::parse_defines(
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "technologies" / "technology.txt"
	);
	REQUIRE(technology_manager.load_technology_file_folders_and_areas(parser.get_file_node()));
	REQUIRE(technology_manager.load_technology_file_schools(
		modifier_manager, parser.get_file_node()
	));

	const TechnologyManager& technologies = technology_manager;
	const ModifierEffectCache& effects = modifier_manager.get_modifier_effect_cache();

	const TechnologyFolder* army_folder = technologies.get_technology_folder_by_identifier("army_tech");
	REQUIRE(army_folder != nullptr);
	CHECK(effects.get_technology_folder_school_bonus(*army_folder) == effects.get_army_tech_research_bonus());

	const TechnologyFolder* test_folder = technologies.get_technology_folder_by_identifier("test_folder");
	REQUIRE(test_folder != nullptr);
	CHECK(effects.get_technology_folder_school_bonus(*test_folder) == nullptr);

	/* A school-style modifier value changes the resulting daily research points. */
	ModifierValue school_modifiers {};
	school_modifiers.set_effect(*effects.get_army_tech_research_bonus(), fixed_point_t::_0_50);
	CHECK(CountryInstance::calculate_folder_research_points(
		fixed_point_t { 10 },
		school_modifiers.get_effect(*effects.get_army_tech_research_bonus())
	) == fixed_point_t { 15 });
}
