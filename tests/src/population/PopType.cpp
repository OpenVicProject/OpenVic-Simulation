#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/economy/GoodDefinition.hpp"
#include "openvic-simulation/politics/Ideology.hpp"
#include "openvic-simulation/population/PopManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/pop_types.txt sets the pop promotion/demotion/migration conditional weights and
 * poptypes/*.txt define the pop types themselves (sprite, colour, strata, needs and weights). */
TEST_CASE("pop_types.txt and poptypes files load pop chances and pop types", "[pop_types.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR };

	GoodDefinitionManager good_definition_manager {};
	auto goods_parser = Dataloader::parse_defines(fixture_root / "goods" / "goods.txt");
	REQUIRE(good_definition_manager.load_goods_file(goods_parser.get_file_node()));

	IdeologyManager ideology_manager {};
	auto ideologies_parser = Dataloader::parse_defines(fixture_root / "politics" / "ideologies.txt");
	REQUIRE(ideology_manager.load_ideology_file(ideologies_parser.get_file_node()));

	PopManager pop_manager {};
	REQUIRE(pop_manager.setup_stratas());

	auto chances_parser = Dataloader::parse_defines(fixture_root / "pop_types" / "pop_types.txt");
	REQUIRE(pop_manager.load_pop_type_chances_file(chances_parser.get_file_node()));

	auto pop_type_parser = Dataloader::parse_defines(fixture_root / "pop_types" / "poptype_farmer.txt");
	REQUIRE(pop_manager.load_pop_type_file(
		"test_farmer", good_definition_manager, ideology_manager, pop_type_parser.get_file_node()
	));

	const PopManager& pops = pop_manager;
	const PopType* pop_type = pops.get_pop_type_by_identifier("test_farmer");
	REQUIRE(pop_type != nullptr);
	CHECK(pop_type->strata.get_identifier() == "poor");
	CHECK(pops.get_promotion_chance().get_base() == fixed_point_t { 1 });
}
