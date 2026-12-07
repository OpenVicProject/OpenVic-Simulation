#include "openvic-simulation/economy/GoodDefinition.hpp"
#include "openvic-simulation/economy/trading/GoodMarket.hpp"

#include <array>
#include <optional>

#include "openvic-simulation/core/object/Colour.hpp"
#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/core/stl/containers/TypedSpan.hpp"
#include "openvic-simulation/misc/GameRulesManager.hpp"
#include "openvic-simulation/types/TypedIndices.hpp"

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

GoodCategory good_category {"test_good_category", good_category_index_t{0}};

const fixed_point_t base_price = 16;
constexpr bool is_not_available_from_start = false;
constexpr bool is_tradeable = true;
constexpr bool is_not_money = false;
constexpr bool does_not_counter_overseas_penalty = false;

GoodDefinition good_definition {
	"test_good",
	colour_rgb_t {},
	good_index_t{0},
	good_category,
	base_price,
	is_not_available_from_start,
	is_tradeable,
	is_not_money,
	does_not_counter_overseas_penalty
};
GameRulesManager game_rules_manager {};

// A good with a base price of exactly 1 so that `quantity * price` and
// `money / price` round-trip without any truncation, isolating the seller-side
// fair-share arithmetic from price rounding.
const fixed_point_t unit_base_price = 1;
constexpr bool is_available_from_start = true;
constexpr good_index_t available_good_index { 1 };

GoodDefinition available_good_definition {
	"test_available_good",
	colour_rgb_t {},
	available_good_index,
	good_category,
	unit_base_price,
	is_available_from_start,
	is_tradeable,
	is_not_money,
	does_not_counter_overseas_penalty
};

struct Trader {
public:
	std::function<void(BuyResult const&)> buy_callback = [](
		BuyResult const& buy_result
	) -> void {
		FAIL("Did not expect buy callback");
	};
	std::function<void(SellResult const&, memory::vector<fixed_point_t>&)> sell_callback = [](
		SellResult const& sell_result, memory::vector<fixed_point_t>& reusable_vector
	) -> void {
		FAIL("Did not expect sell callback");
	};

	static void after_buy(void* actor, BuyResult const& buy_result) {
	}
	static void after_sell(void* actor, SellResult const& sell_result, memory::vector<fixed_point_t>& reusable_vector) {
	}
};

TEST_CASE("GoodMarket no trading when good isn't available", "[GoodMarket]") {
	GoodMarket good_market { game_rules_manager, good_definition };
	const std::optional<country_index_t> country_index_optional = std::nullopt;

	Trader buyer {
		.buy_callback=[](BuyResult const& buy_result) -> void {
			CHECK(buy_result.good_index == good_definition.index);
			CHECK(buy_result.quantity_bought == 0);
			CHECK(buy_result.money_spent_total == 0);
			CHECK(buy_result.money_spent_on_imports == 0);
		}
	};
	const fixed_point_t quantity_to_buy = 1;
	const fixed_point_t money_to_spend = quantity_to_buy * good_market.get_max_next_price();
	good_market.add_buy_up_to_order({
		country_index_optional,
		quantity_to_buy,
		money_to_spend,
		&buyer,
		Trader::after_buy
	});

	Trader seller {
		.sell_callback=[](SellResult const& sell_result, memory::vector<fixed_point_t>& reusable_vector) -> void {
			CHECK(sell_result.good_index == good_definition.index);
			CHECK(sell_result.quantity_sold == 0);
			CHECK(sell_result.money_gained == 0);
		}
	};
	const fixed_point_t quantity_to_sell = 1;
	good_market.add_market_sell_order({
		country_index_optional,
		quantity_to_sell,
		&seller,
		Trader::after_sell
	});

	TypedSpan<country_index_t, fixed_point_t> reusable_country_map_0 {};
	TypedSpan<country_index_t, fixed_point_t> reusable_country_map_1 {};
	std::array<memory::vector<fixed_point_t>, GoodMarket::VECTORS_FOR_EXECUTE_ORDERS> reusable_vectors;
	good_market.execute_orders(
		reusable_country_map_0,
		reusable_country_map_1,
		reusable_vectors
	);

	CHECK(good_market.get_price() == base_price);
	CHECK(good_market.get_price_change_yesterday() == 0);
}

// Regression for the artisan stockpile underflow reported as
//   "[ArtisanalProducer.cpp:435] Attempted to subtract more 0.5500030517578125
//    of lumber from artisan stockpile than it has 0.54998779296875."
// A seller may never be reported as having sold more than it offered. When the
// buyers' aggregate affordable quantity overshoots the offered supply by a few
// fixed-point ULPs (2^-16), the export fair-share ratio
// (traded_as_export / offered_as_export) became > 1 and the reported
// quantity_sold exceeded the offered stockpile, underflowing it by 1-3 ULPs.
TEST_CASE("GoodMarket seller never sells more than it offered", "[GoodMarket]") {
	struct StockpileRoundingCase {
		// Raw fixed-point values (n / 2^16) taken from the bug report.
		fixed_point_t::value_type stockpile_raw;
		fixed_point_t::value_type affordable_raw;
	};

	// 0.54998779296875 offered vs 0.5500030517578125 affordable (1 ULP),
	// 1.649993896484375 offered vs 1.6500091552734375 affordable (1 ULP),
	// 0.4399871826171875 offered vs 0.44000244140625 affordable (1 ULP),
	// and the largest drift seen in the report (3 ULP).
	static constexpr size_t ROUNDING_CASE_COUNT = 4;
	const std::array<StockpileRoundingCase, ROUNDING_CASE_COUNT> cases { {
		{ 36044, 36045 },
		{ 108134, 108135 },
		{ 28835, 28836 },
		{ 28835, 28838 }
	} };

	struct ArtisanStockpileSeller {
		fixed_point_t stockpile;
		fixed_point_t quantity_sold = fixed_point_t::_0;
		bool underflowed = false;

		// Mirrors ArtisanalProducer::subtract_from_stockpile().
		static void after_sell(void* actor, SellResult const& sell_result, memory::vector<fixed_point_t>& reusable_vector) {
			ArtisanStockpileSeller& seller = *static_cast<ArtisanStockpileSeller*>(actor);
			if (seller.stockpile < sell_result.quantity_sold) {
				seller.underflowed = true;
				seller.stockpile = fixed_point_t::_0;
				return;
			}
			seller.stockpile -= sell_result.quantity_sold;
			seller.quantity_sold += sell_result.quantity_sold;
		}
	};

	for (StockpileRoundingCase const& test_case : cases) {
		GoodMarket good_market { game_rules_manager, available_good_definition };
		CHECK(good_market.get_price() == unit_base_price);

		const fixed_point_t offered_quantity = fixed_point_t::parse_raw(test_case.stockpile_raw);
		const fixed_point_t money_to_spend = fixed_point_t::parse_raw(test_case.affordable_raw);
		const std::optional<country_index_t> country_index_optional = std::nullopt;

		ArtisanStockpileSeller seller { offered_quantity };
		good_market.add_market_sell_order({
			country_index_optional,
			offered_quantity,
			&seller,
			ArtisanStockpileSeller::after_sell
		});

		Trader buyer {};
		good_market.add_buy_up_to_order({
			country_index_optional,
			fixed_point_t::_100, // demand for the whole supply
			money_to_spend,
			&buyer,
			Trader::after_buy
		});

		TypedSpan<country_index_t, fixed_point_t> reusable_country_map_0 {};
		TypedSpan<country_index_t, fixed_point_t> reusable_country_map_1 {};
		std::array<memory::vector<fixed_point_t>, GoodMarket::VECTORS_FOR_EXECUTE_ORDERS> reusable_vectors;
		good_market.execute_orders(
			reusable_country_map_0,
			reusable_country_map_1,
			reusable_vectors
		);

		// The buyers wanted the whole supply, so all of it is sold - never a
		// single ULP more, which is what used to underflow the stockpile.
		CHECK_FALSE(seller.underflowed);
		CHECK(seller.quantity_sold == offered_quantity);
		CHECK(seller.stockpile == fixed_point_t::_0);
		CHECK(good_market.get_quantity_traded_yesterday() >= offered_quantity);
	}
}
