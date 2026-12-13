#include "openvic-simulation/core/object/Date.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/defines/Define.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/defines.lua carries the simulation constants: a start/end date plus seven define
 * groups (ai/country/diplomacy/economy/graphics/military/pops), every key ONE_EXACTLY. The
 * fixture mirrors the vanilla key set with placeholder values so no Victoria II install is
 * needed and the strict expectations of the real loader are exercised. */
TEST_CASE("defines.lua loads every define group", "[defines.lua]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "defines" / "defines.lua";

	DefineManager define_manager {};
	REQUIRE(define_manager.load_defines_file(Dataloader::parse_lua_defines(fixture_path).get_file_node()));

	CHECK(define_manager.get_start_date() == Date { 1836, 1, 1 });
	CHECK(define_manager.get_end_date() == Date { 1935, 12, 31 });
	CHECK(define_manager.get_country_defines().get_great_power_rank() == 1);
	CHECK(define_manager.get_country_defines().get_gold_to_cash_rate() == fixed_point_t { 1 });
	CHECK(define_manager.get_country_defines().get_max_secondary_power_count() == 0);
	CHECK(define_manager.get_military_defines().get_leader_recruit_cost() == fixed_point_t { 1 });
	CHECK(define_manager.get_diplomacy_defines().get_max_influence() == fixed_point_t { 1 });
	CHECK(define_manager.in_game_period(Date { 1836, 1, 1 }));
	CHECK(!define_manager.in_game_period(Date { 1936, 1, 1 }));
}
