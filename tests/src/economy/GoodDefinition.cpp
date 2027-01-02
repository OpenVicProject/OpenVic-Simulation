#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/economy/GoodDefinition.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/goods.txt is a dictionary of good categories, each holding its goods; a good carries
 * cost and colour, with availability/tradeability flags optional. */
TEST_CASE("goods.txt loads categories and goods", "[goods.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "goods" / "goods.txt";

	GoodDefinitionManager good_definition_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(good_definition_manager.load_goods_file(parser.get_file_node()));

	CHECK(good_definition_manager.get_good_category_count() == 1);
	const GoodDefinition* good = good_definition_manager.get_good_definition_by_identifier("test_good");
	REQUIRE(good != nullptr);
	CHECK(good->base_price == fixed_point_t { 10 });
	CHECK(good->is_available_from_start);
	CHECK(!good->counters_overseas_penalty);

	const GoodDefinition* good_2 = good_definition_manager.get_good_definition_by_identifier("test_good_2");
	REQUIRE(good_2 != nullptr);
	CHECK(!good_2->is_available_from_start);
}
