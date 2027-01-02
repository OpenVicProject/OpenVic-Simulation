#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/economy/GoodDefinition.hpp"
#include "openvic-simulation/economy/production/ProductionType.hpp"
#include "openvic-simulation/misc/GameRulesManager.hpp"
#include "openvic-simulation/politics/Ideology.hpp"
#include "openvic-simulation/population/PopManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/production_types.txt defines production types (rgo/factory/artisan) whose
 * owner/employee jobs reference loaded pop types and whose output_goods references a loaded
 * good; the RGO owner's pop type sprite is captured for rendering. Following the real load
 * order, ideologies and goods load before pop types, and pop types before production types. */
TEST_CASE("production_types.txt loads production types", "[production_types.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR };

	GoodDefinitionManager good_definition_manager {};
	auto goods_parser = Dataloader::parse_defines(fixture_root / "goods" / "goods.txt");
	REQUIRE(good_definition_manager.load_goods_file(goods_parser.get_file_node()));

	IdeologyManager ideology_manager {};
	auto ideologies_parser = Dataloader::parse_defines(fixture_root / "production_types" / "ideologies.txt");
	REQUIRE(ideology_manager.load_ideology_file(ideologies_parser.get_file_node()));

	PopManager pop_manager {};
	REQUIRE(pop_manager.setup_stratas());
	auto pop_type_parser = Dataloader::parse_defines(fixture_root / "production_types" / "poptype_farmer.txt");
	REQUIRE(pop_manager.load_pop_type_file(
		"test_farmer", good_definition_manager, ideology_manager, pop_type_parser.get_file_node()
	));

	GameRulesManager game_rules_manager {};
	ProductionTypeManager production_type_manager {};
	auto parser = Dataloader::parse_defines(fixture_root / "production_types" / "production_types.txt");
	REQUIRE(production_type_manager.load_production_types_file(
		game_rules_manager, good_definition_manager, pop_manager, parser
	));

	const ProductionTypeManager& production_types = production_type_manager;
	const ProductionType* rgo = production_types.get_production_type_by_identifier("test_rgo");
	REQUIRE(rgo != nullptr);
	CHECK(rgo->template_type == ProductionType::template_type_t::RGO);
	CHECK(rgo->base_workforce_size == pop_size_t { 1000 });
	CHECK(rgo->base_output_quantity == fixed_point_t { 2 });
	REQUIRE(rgo->owner.has_value());
}
