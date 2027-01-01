#include "openvic-simulation/core/object/FixedPoint.hpp"

#include <cstdint>
#include <limits>
#include <numbers>
#include <source_location>
#include <string_view>
#include <system_error>
#include <type_traits>

#include "openvic-simulation/core/object/FixedPoint/Math.hpp"
#include "openvic-simulation/core/object/FixedPoint/String.hpp"

#include "core/object/Approx.hpp"
#include "core/object/Numeric.hpp" // IWYU pragma: keep
#include "Helper.hpp" // IWYU pragma: keep
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_constexpr.hpp>
#include <snitch/snitch_macros_misc.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::testing::approx_literal;
using namespace std::string_view_literals;

TEST_CASE("fixed_point_t Constructor methods", "[fixed_point_t][fixed_point_t-constructor]") {
	static constexpr fixed_point_t empty = fixed_point_t();
	static constexpr fixed_point_t zero = fixed_point_t(0);
	static constexpr fixed_point_t constant_zero = fixed_point_t::_0;
	static constexpr fixed_point_t one = 1;
	static constexpr fixed_point_t constant_one = fixed_point_t::_1;
	static constexpr fixed_point_t usable_max = 32768;
	static constexpr fixed_point_t constant_usable_max = fixed_point_t::usable_max;
	static constexpr fixed_point_t usable_min = -32768;
	static constexpr fixed_point_t constant_usable_min = fixed_point_t::usable_min;
	CONSTEXPR_CHECK(empty == zero);
	CONSTEXPR_CHECK(empty == constant_zero);
	CONSTEXPR_CHECK(zero == constant_zero);
	CONSTEXPR_CHECK(one == constant_one);
	CONSTEXPR_CHECK(usable_max == constant_usable_max);
	CONSTEXPR_CHECK(usable_min == constant_usable_min);
}

TEST_CASE("fixed_point_t Linear algebra methods", "[fixed_point_t][fixed_point_t-linear-algebra]") {
	static constexpr fixed_point_t one = 1;
	static constexpr fixed_point_t two = 2;
	static constexpr fixed_point_t three = 3;
	CONSTEXPR_CHECK(fp::sin(one) == 0.8414306640625_a);
	CONSTEXPR_CHECK(fp::sin(two) == 0.9093170166015625_a);
	CONSTEXPR_CHECK(fp::sin(three) == 0.1412200927734375_a);
	CONSTEXPR_CHECK(fp::cos(one) == 0.5403900146484375_a);
	CONSTEXPR_CHECK(fp::cos(two) == -0.4160003662109375_a);
	CONSTEXPR_CHECK(fp::cos(three) == -0.989959716796875_a);

	CONSTEXPR_CHECK(fp::sin(fixed_point_t::_0_50) == 0.4793853759765625_a);
	CONSTEXPR_CHECK(fp::cos(fixed_point_t::_0_50) == 0.87762451171875_a);
}

TEST_CASE("fixed_point_t Constant methods", "[fixed_point_t][fixed_point_t-constants]") {
	CONSTEXPR_CHECK(fixed_point_t::max.get_raw_value() == std::numeric_limits<int64_t>::max());
	CONSTEXPR_CHECK(fixed_point_t::min.get_raw_value() == std::numeric_limits<int64_t>::min());
	CONSTEXPR_CHECK(fixed_point_t::usable_max == 32768);
	CONSTEXPR_CHECK(fixed_point_t::usable_min == -32768);
	CONSTEXPR_CHECK(fixed_point_t::epsilon == 0.0000152587890625_a);
	CONSTEXPR_CHECK(fixed_point_t::_0 == 0);
	CONSTEXPR_CHECK(fixed_point_t::_1 == 1);
	CONSTEXPR_CHECK(fixed_point_t::_2 == 2);
	CONSTEXPR_CHECK(fixed_point_t::_4 == 4);
	CONSTEXPR_CHECK(fixed_point_t::_10 == 10);
	CONSTEXPR_CHECK(fixed_point_t::_100 == 100);
	CONSTEXPR_CHECK(fixed_point_t::_0_01 == 0.01_a);
	CONSTEXPR_CHECK(fixed_point_t::_0_10 == 0.1_a);
	CONSTEXPR_CHECK(fixed_point_t::_0_20 == 0.2_a);
	CONSTEXPR_CHECK(fixed_point_t::_0_25 == 0.25_a);
	CONSTEXPR_CHECK(fixed_point_t::_0_50 == 0.5_a);
	CONSTEXPR_CHECK(fixed_point_t::_1_50 == 1.5_a);
	CONSTEXPR_CHECK(fixed_point_t::minus_one == -1);
	CONSTEXPR_CHECK(fixed_point_t::pi == testing::approx(std::numbers::pi));
	CONSTEXPR_CHECK(fixed_point_t::pi2 == testing::approx(std::numbers::pi * 2));
	CONSTEXPR_CHECK(fixed_point_t::pi_quarter == testing::approx(std::numbers::pi / 4));
	CONSTEXPR_CHECK(fixed_point_t::pi_half == testing::approx(std::numbers::pi / 2));
	CONSTEXPR_CHECK(fixed_point_t::one_div_pi2 == testing::approx(1 / (std::numbers::pi * 2)));
	CONSTEXPR_CHECK(fixed_point_t::deg2rad == 0.0174407958984375_a);
	CONSTEXPR_CHECK(fixed_point_t::rad2deg == 57.2957763671875_a);
	CONSTEXPR_CHECK(fixed_point_t::e == testing::approx(std::numbers::e));
}

TEST_CASE("fixed_point_t Rounding methods", "[fixed_point_t][fixed_point_t-rounding]") {
	static constexpr fixed_point_t neg_one = -1;
	static constexpr fixed_point_t neg_two = -2;
	static constexpr fixed_point_t neg_three = -3;

	static constexpr fixed_point_t _2_55 = fixed_point_t::_1_50 + fixed_point_t::_1 + fixed_point_t::_1 / 20;
	static constexpr fixed_point_t neg_2_55 = -_2_55;

	CONSTEXPR_CHECK(neg_one.abs() == 1);
	CONSTEXPR_CHECK(neg_two.abs() == 2);
	CONSTEXPR_CHECK(neg_three.abs() == 3);
	CONSTEXPR_CHECK(neg_2_55.abs() == 2.55_a);

	CONSTEXPR_CHECK(_2_55.floor() == 2);
	CONSTEXPR_CHECK(_2_55.ceil() == 3);
	CONSTEXPR_CHECK(_2_55.round() == 3);
	CONSTEXPR_CHECK((_2_55 - fixed_point_t::_0_10).round() == 2);
	CONSTEXPR_CHECK(_2_55.truncate() == 2);
	CONSTEXPR_CHECK(-_2_55.truncate() == -2);
	CONSTEXPR_CHECK(_2_55.round<midpoint_rounding::AWAY_ZERO>(3) == 0);
	CONSTEXPR_CHECK(_2_55.round<midpoint_rounding::TO_ZERO>(5) == 5);
	CONSTEXPR_CHECK(_2_55.round<midpoint_rounding::AWAY_ZERO>(fixed_point_t::_0_25) == 2.50_a);
	CONSTEXPR_CHECK(_2_55.round<midpoint_rounding::TO_ZERO>(fixed_point_t::_1_50) == 3);

	CONSTEXPR_CHECK((fixed_point_t::_0_50 - fixed_point_t::epsilon).round<int32_t>() == 0);
	CONSTEXPR_CHECK(fixed_point_t::_0_50.round<int32_t>() == 1);
	CONSTEXPR_CHECK((-fixed_point_t::_0_50).round<int32_t>() == -1);
	CONSTEXPR_CHECK(fixed_point_t::_1_50.round<int32_t>() == 2);
	CONSTEXPR_CHECK((-fixed_point_t::_1_50).round<int32_t>() == -2);
	CONSTEXPR_CHECK(_2_55.round<int32_t>() == 3);

	CONSTEXPR_CHECK((fixed_point_t::_0_50 - fixed_point_t::epsilon).round<int64_t>() == 0);
	CONSTEXPR_CHECK(fixed_point_t::_0_50.round<int64_t>() == 1);
	CONSTEXPR_CHECK((-fixed_point_t::_0_50).round<int64_t>() == -1);
	CONSTEXPR_CHECK(fixed_point_t::_1_50.round<int64_t>() == 2);
	CONSTEXPR_CHECK((-fixed_point_t::_1_50).round<int64_t>() == -2);
	CONSTEXPR_CHECK(_2_55.round<int64_t>() == 3);
}

TEST_CASE("fixed_point_t Parse methods", "[fixed_point_t][fixed_point_t-parse]") {
	CONSTEXPR_CHECK(fixed_point_t(1) == 1);
	CONSTEXPR_CHECK(fixed_point_t(2) == 2);
	CONSTEXPR_CHECK(fixed_point_t(3) == 3);
	CONSTEXPR_CHECK(fixed_point_t(4) == 4);
	CONSTEXPR_CHECK(fixed_point_t(5) == 5);
	CONSTEXPR_CHECK(fixed_point_t(6) == 6);
	CONSTEXPR_CHECK(fixed_point_t(7) == 7);
	CONSTEXPR_CHECK(fixed_point_t(8) == 8);
	CONSTEXPR_CHECK(fixed_point_t(9) == 9);
	CONSTEXPR_CHECK(fixed_point_t(10) == 10);
	CONSTEXPR_CHECK(fixed_point_t::parse_raw(10) == fixed_point_t::epsilon * 10);

	CHECK(fixed_point_t::parse_capped(140737488355328LL) == fixed_point_t::max);
	CHECK(fixed_point_t::parse_capped(140737488355327LL) == fixed_point_t::max);
	CHECK(fixed_point_t::parse_capped(140737488355326LL).truncate<int64_t>() == 140737488355326LL);

	static constexpr std::string_view plus_fixed_point_str = "+4.5432"sv;
	fixed_point_t fp = fixed_point_t::_0;
	CHECK(
		fp::from_chars(fp, plus_fixed_point_str.data(), plus_fixed_point_str.data() + plus_fixed_point_str.size()).ec ==
		std::errc::invalid_argument
	);
	CHECK(fp == fixed_point_t::parse_raw(0));
	CHECK(
		fp::from_chars_with_plus(fp, plus_fixed_point_str.data(), plus_fixed_point_str.data() + plus_fixed_point_str.size())
			.ec == std::errc {}
	);
	CHECK(fp == fixed_point_t::parse_raw(297743));

	struct Result {
		std::from_chars_result result;
		fixed_point_t parsed;
	};

	static constexpr auto check_parse_constexpr = [](std::string_view view, size_t expected_offset) constexpr {
		Result result { .parsed = fixed_point_t::_0 };
		result.result = fp::from_chars(result.parsed, view.data(), view.data() + view.size());
		return result;
	};

	static constexpr auto check_parse_runtime = [](std::string_view view, size_t expected_offset, std::source_location loc) {
		INFO("loc := ", loc.file_name(), ":", loc.line());

		Result result = check_parse_constexpr(view, expected_offset);
		CAPTURE(result.parsed.get_raw_value());
		CHECK_IF(result.result.ec == std::errc {});
		else {
			return result.parsed;
		}
		CAPTURE(result.result.ptr - view.data());
		CHECK(result.result.ptr == view.data() + expected_offset);
		return result.parsed;
	};

	static constexpr auto check_parse = [](std::string_view view, size_t expected_offset,
										   std::source_location loc = std::source_location::current()) constexpr {
		if (std::is_constant_evaluated()) {
			return check_parse_constexpr(view, expected_offset).parsed;
		} else {
			return check_parse_runtime(view, expected_offset, loc);
		}
	};

	CONSTEXPR_CHECK(check_parse("-5.543"sv, 6) == fixed_point_t::parse_raw(-363266));
	CONSTEXPR_CHECK(check_parse("1.00000000000000005"sv, 19) == fixed_point_t::parse_raw(65536));
	CONSTEXPR_CHECK(check_parse("1.50000000000005555"sv, 19) == fixed_point_t::parse_raw(98304));
	CONSTEXPR_CHECK(check_parse("1.60000000000005555"sv, 19) == fixed_point_t::parse_raw(104858));
	CONSTEXPR_CHECK(check_parse("1x"sv, 1) == fixed_point_t::parse_raw(65536));
	CONSTEXPR_CHECK(check_parse("1.2x"sv, 3) == fixed_point_t::parse_raw(78643));
	CONSTEXPR_CHECK(check_parse("1-"sv, 1) == fixed_point_t::parse_raw(65536));
	CONSTEXPR_CHECK(check_parse("1x.2"sv, 1) == fixed_point_t::parse_raw(65536));
	CONSTEXPR_CHECK(check_parse("1.x"sv, 2) == fixed_point_t::parse_raw(65536));
	CONSTEXPR_CHECK(check_parse("1.00000000000000005x"sv, 19) == fixed_point_t::parse_raw(65536));
	CONSTEXPR_CHECK(check_parse("12.3456789012"sv, 13) == fixed_point_t::parse_raw(809086));
	CONSTEXPR_CHECK(check_parse("12.34567890e12"sv, 11) == fixed_point_t::parse_raw(809086));
	CONSTEXPR_CHECK(check_parse("000000000000000000012.34567890e12"sv, 30) == fixed_point_t::parse_raw(809086));
	CONSTEXPR_CHECK(check_parse("0"sv, 1) == fixed_point_t::parse_raw(0));
	CONSTEXPR_CHECK(check_parse("-0"sv, 2) == fixed_point_t::parse_raw(0));
	CONSTEXPR_CHECK(check_parse("0.0"sv, 3) == fixed_point_t::parse_raw(0));
	CONSTEXPR_CHECK(check_parse("-0.0"sv, 4) == fixed_point_t::parse_raw(0));
	CONSTEXPR_CHECK(check_parse(".5"sv, 2) == fixed_point_t::parse_raw(32768));
	CONSTEXPR_CHECK(check_parse("-.5"sv, 3) == fixed_point_t::parse_raw(-32768));
	CONSTEXPR_CHECK(check_parse("0.00000762939453125"sv, 19) == fixed_point_t::parse_raw(0));
	CONSTEXPR_CHECK(check_parse("0.00002288818359375"sv, 19) == fixed_point_t::parse_raw(2));
	CONSTEXPR_CHECK(check_parse("0.00003814697265625"sv, 19) == fixed_point_t::parse_raw(2));
	CONSTEXPR_CHECK(check_parse("0.0000076293945312500001"sv, 24) == fixed_point_t::parse_raw(1));
	CONSTEXPR_CHECK(check_parse("-0.00000762939453125"sv, 20) == fixed_point_t::parse_raw(0));
	CONSTEXPR_CHECK(check_parse("-0.00002288818359375"sv, 20) == fixed_point_t::parse_raw(-2));
	CONSTEXPR_CHECK(check_parse("140737488355327.9999847412109375"sv, 32) == fixed_point_t::max);
	CONSTEXPR_CHECK(check_parse("-140737488355328"sv, 16) == fixed_point_t::min);
	CONSTEXPR_CHECK(check_parse("-140737488355328.0"sv, 18) == fixed_point_t::min);
	CONSTEXPR_CHECK(check_parse("0.000000000000000000000001"sv, 26) == fixed_point_t::parse_raw(0));
	CONSTEXPR_CHECK(check_parse("0.100000000000000000000000"sv, 26) == fixed_point_t::parse_raw(6554));
	CONSTEXPR_CHECK(check_parse("0.010000000000000000000000"sv, 26) == fixed_point_t::parse_raw(655));
	CONSTEXPR_CHECK(check_parse("1000.00000762939453125"sv, 22) == fixed_point_t::parse_raw(65536000));
	CONSTEXPR_CHECK(check_parse("1000.00000762939453126"sv, 22) == fixed_point_t::parse_raw(65536001));
	CONSTEXPR_CHECK(check_parse("0.1234567890123456789"sv, 21) == fixed_point_t::parse_raw(8091));
	CONSTEXPR_CHECK(check_parse("00000000000000000001"sv, 20) == fixed_point_t::parse_raw(65536));
	CONSTEXPR_CHECK(check_parse("100000000000000.00002288818359375"sv, 33) == fixed_point_t::parse_raw(6553600000000000002));

	static constexpr auto check_parse_error_constexpr = [](std::string_view view) constexpr {
		Result result { .parsed = fixed_point_t::parse_raw(42) }; // sentinel to ensure untouched on error
		result.result = fp::from_chars(result.parsed, view.data(), view.data() + view.size());
		return result;
	};

	static constexpr auto check_parse_error_runtime = [](std::string_view view, std::source_location loc) {
		INFO("loc := ", loc.file_name(), ":", loc.line());

		Result result = check_parse_error_constexpr(view);
		CAPTURE(result.parsed.get_raw_value());
		CHECK_IF(result.parsed.get_raw_value() == 42);
		else {
			return result.result.ec;
		}
		CAPTURE(result.result.ptr - view.data());
		CHECK(result.result.ptr == view.data());
		return result.result.ec;
	};

	static constexpr auto check_parse_error = [](std::string_view view,
												 std::source_location loc = std::source_location::current()) constexpr {
		if (std::is_constant_evaluated()) {
			return check_parse_error_constexpr(view).result.ec;
		} else {
			return check_parse_error_runtime(view, loc);
		}
	};

	CONSTEXPR_CHECK(check_parse_error(""sv) == std::errc::invalid_argument);
	CONSTEXPR_CHECK(check_parse_error("-"sv) == std::errc::invalid_argument);
	CONSTEXPR_CHECK(check_parse_error("+"sv) == std::errc::invalid_argument);
	CONSTEXPR_CHECK(check_parse_error("."sv) == std::errc::invalid_argument);
	CONSTEXPR_CHECK(check_parse_error("-."sv) == std::errc::invalid_argument);
	CONSTEXPR_CHECK(check_parse_error("+1.0"sv) == std::errc::invalid_argument);
	CONSTEXPR_CHECK(check_parse_error("abc"sv) == std::errc::invalid_argument);
	CONSTEXPR_CHECK(check_parse_error("140737488355328"sv) == std::errc::result_out_of_range);
	CONSTEXPR_CHECK(check_parse_error("140737488355327.999999"sv) == std::errc::result_out_of_range);
	CONSTEXPR_CHECK(check_parse_error("-140737488355328.0000152587890625"sv) == std::errc::result_out_of_range);
	CONSTEXPR_CHECK(check_parse_error("-140737488355329"sv) == std::errc::result_out_of_range);
	CONSTEXPR_CHECK(check_parse_error("999999999999999999999999"sv) == std::errc::result_out_of_range);
	CONSTEXPR_CHECK(check_parse_error("-999999999999999999999999"sv) == std::errc::result_out_of_range);
	CONSTEXPR_CHECK(check_parse_error("281474976710655.999999"sv) == std::errc::result_out_of_range);
}

TEST_CASE("fixed_point_t string methods", "[fixed_point_t][fixed_point_t-string]") {
	static constexpr fixed_point_t constant_zero = fixed_point_t::_0;
	static constexpr fixed_point_t one = 1;
	static constexpr fixed_point_t constant_one = fixed_point_t::_1;
	static constexpr fixed_point_t neg_one = -1;
	static constexpr fixed_point_t neg_two = -2;
	static constexpr fixed_point_t neg_three = -3;
	static constexpr fixed_point_t _2_55 = fixed_point_t::_1_50 + fixed_point_t::_1 + fixed_point_t::_1 / 20;
	static constexpr fixed_point_t neg_2_55 = -_2_55;
	static constexpr fixed_point_t _0_55 = fixed_point_t::_0_50 + fixed_point_t::_1 / 20;
	static constexpr fixed_point_t neg_0_55 = -_0_55;

	CONSTEXPR_CHECK(fp::to_array(constant_zero) == "0"sv);
	CONSTEXPR_CHECK(fp::to_array(one) == "1"sv);
	CONSTEXPR_CHECK(fp::to_array(constant_one) == "1"sv);
	CONSTEXPR_CHECK(fp::to_array(neg_one) == "-1"sv);
	CONSTEXPR_CHECK(fp::to_array(neg_two) == "-2"sv);
	CONSTEXPR_CHECK(fp::to_array(neg_three) == "-3"sv);
	CONSTEXPR_CHECK(fp::to_array(_2_55) == "2.54998779296875"sv);
	CONSTEXPR_CHECK(fp::to_array(neg_2_55) == "-2.54998779296875"sv);
	CONSTEXPR_CHECK(fp::to_array(_2_55, 2) == "2.55"sv);
	CONSTEXPR_CHECK(fp::to_array(neg_2_55, 2) == "-2.55"sv);
	CONSTEXPR_CHECK(fp::to_array(_0_55, 2) == "0.55"sv);
	CONSTEXPR_CHECK(fp::to_array(neg_0_55, 2) == "-0.55"sv);
}

TEST_CASE("fixed_point_t Other methods", "[fixed_point_t][fixed_point_t-other]") {
	CONSTEXPR_CHECK_FALSE(fixed_point_t::_1.is_negative());
	CONSTEXPR_CHECK(fixed_point_t::minus_one.is_negative());
	CONSTEXPR_CHECK(fixed_point_t::_1.is_integer());
	CONSTEXPR_CHECK(fixed_point_t::_2.is_integer());
	CONSTEXPR_CHECK(fixed_point_t::_4.is_integer());
	CONSTEXPR_CHECK_FALSE(fixed_point_t::_1_50.is_integer());
	CONSTEXPR_CHECK_FALSE(fixed_point_t::_0_50.is_integer());
	CONSTEXPR_CHECK_FALSE(fixed_point_t::_0_01.is_integer());
	CONSTEXPR_CHECK(fp::sqrt(fixed_point_t::_0_50) == 0.7071075439453125_a);
	CONSTEXPR_CHECK(fp::sqrt(-fixed_point_t::_0_50) == 0);
}

TEST_CASE("fixed_point_t Operators", "[fixed_point_t][fixed_point_t-operators]") {
	static constexpr fixed_point_t decimal1 = fixed_point_t::_2 + fixed_point_t::_0_20 + fixed_point_t::_0_10;
	static constexpr fixed_point_t decimal2 = fixed_point_t::_0_20 * 6;
	static constexpr fixed_point_t decimal3 = fixed_point_t::_4 + fixed_point_t::_0_50 + fixed_point_t::_0_20 * 2;
	static constexpr fixed_point_t decimal4 = fixed_point_t::_0_20 * 17;

	static constexpr fixed_point_t power1 = fixed_point_t::_0_25 * 3;
	static constexpr fixed_point_t power2 = fixed_point_t::_0_50;
	static constexpr fixed_point_t power3 = fixed_point_t::_1_50;
	static constexpr fixed_point_t power4 = fixed_point_t::_1 / 8;

	static constexpr fixed_point_t int1 = 4;
	static constexpr fixed_point_t int2 = 1;
	static constexpr fixed_point_t int3 = 5;
	static constexpr fixed_point_t int4 = 2;

	CONSTEXPR_CHECK(decimal1 + decimal2 == 3.5_a);
	CONSTEXPR_CHECK(decimal3 + decimal4 == 8.3_a);
	CONSTEXPR_CHECK(power1 + power2 == 1.25_a);
	CONSTEXPR_CHECK(power3 + power4 == 1.625_a);
	CONSTEXPR_CHECK(int1 + int2 == 5);
	CONSTEXPR_CHECK(int1 + int2 == 5.0);
	CONSTEXPR_CHECK(int3 + int4 == 7);
	CONSTEXPR_CHECK(int3 + int4 == 7.0);

	CONSTEXPR_CHECK(decimal1 - decimal2 == (1.1_a).epsilon(testing::INACCURATE_EPSILON));
	CONSTEXPR_CHECK(decimal3 - decimal4 == (1.5_a).epsilon(testing::INACCURATE_EPSILON));
	CONSTEXPR_CHECK(power1 - power2 == 0.25_a);
	CONSTEXPR_CHECK(power3 - power4 == 1.375_a);
	CONSTEXPR_CHECK(int1 - int2 == 3);
	CONSTEXPR_CHECK(int1 - int2 == 3.0);
	CONSTEXPR_CHECK(int4 - int3 == -3);
	CONSTEXPR_CHECK(int4 - int3 == -3.0);

	CONSTEXPR_CHECK(decimal1 * decimal2 == (2.76_a).epsilon(testing::INACCURATE_EPSILON));
	CONSTEXPR_CHECK(decimal3 * decimal4 == (16.66_a).epsilon(testing::INACCURATE_EPSILON));
	CONSTEXPR_CHECK(power1 * power2 == 0.375_a);
	CONSTEXPR_CHECK(power3 * power4 == 0.1875_a);
	CONSTEXPR_CHECK(int1 * int2 == 4);
	CONSTEXPR_CHECK(int3 * int4 == 10);

	CONSTEXPR_CHECK(decimal1 / decimal2 == 1.91666666666666666_a);
	CONSTEXPR_CHECK(decimal3 / decimal4 == 1.44117647058823529_a);
	CONSTEXPR_CHECK(power1 / power2 == 1.5_a);
	CONSTEXPR_CHECK(power3 / power4 == 12);
	CONSTEXPR_CHECK(power3 / power4 == 12.0);
	CONSTEXPR_CHECK(int1 / int2 == 4);
	CONSTEXPR_CHECK(int1 / int2 == 4.0);
	CONSTEXPR_CHECK(int3 / int4 == 2.5_a);

	CONSTEXPR_CHECK(decimal1 * 2 == 4.6_a);
	CONSTEXPR_CHECK(decimal3 * 2 == 9.8_a);
	CONSTEXPR_CHECK(power1 * 2 == 1.5_a);
	CONSTEXPR_CHECK(power3 * 2 == 3);
	CONSTEXPR_CHECK(power3 * 2 == 3.0);
	CONSTEXPR_CHECK(int1 * 2 == 8);
	CONSTEXPR_CHECK(int1 * 2 == 8.0);
	CONSTEXPR_CHECK(int3 * 2 == 10);
	CONSTEXPR_CHECK(int3 * 2 == 10.0);

	CONSTEXPR_CHECK(decimal1 / 2 == 1.15_a);
	CONSTEXPR_CHECK(decimal3 / 2 == 2.45_a);
	CONSTEXPR_CHECK(power1 / 2 == 0.375_a);
	CONSTEXPR_CHECK(power3 / 2 == 0.75_a);
	CONSTEXPR_CHECK(int1 / 2 == 2);
	CONSTEXPR_CHECK(int1 / 2 == 2.0);
	CONSTEXPR_CHECK(int3 / 2 == 2.5_a);

	CONSTEXPR_CHECK(((int32_t)decimal1) == 2);
	CONSTEXPR_CHECK(((int32_t)decimal2) == 1);
	CONSTEXPR_CHECK(((int32_t)decimal3) == 4);
	CONSTEXPR_CHECK(((int32_t)decimal4) == 3);

	CONSTEXPR_CHECK(
		fp::mul_div(
			fixed_point_t::parse_raw(2),
			fixed_point_t::parse_raw(3),
			fixed_point_t::parse_raw(6)
		) == fixed_point_t::parse_raw(1)
	);

	CONSTEXPR_CHECK(
		fp::multiply_truncate<int64_t>(
			4294967295LL, //2^32 - 1
			fixed_point_t::usable_max //2^31 / 2^16
		) == 140737488322560LL //2^47 - 2^15
	);
	CONSTEXPR_CHECK(
		fp::multiply_truncate<int64_t>(
			281474976710655LL, //2^48 - 1
			fixed_point_t::_0_50
		) == 140737488355327LL //2^47 - 1
	);
}

TEST_CASE("fixed_point_t Formatting", "[fixed_point_t][fixed_point_t-formatting]") {
	static constexpr fixed_point_t decimal1 = fixed_point_t::_2 + fixed_point_t::_0_20 + fixed_point_t::_0_10;
	static constexpr fixed_point_t int1 = 4;

	CHECK(fmt::format("{}", decimal1) == "2.29998779296875"sv);
	CHECK(fmt::format("{}", int1) == "4"sv);

	CHECK(fmt::format("{:.0}", decimal1) == "2"sv);
	CHECK(fmt::format("{:.0}", int1) == "4"sv);
	CHECK(fmt::format("{:.0}", -decimal1) == "-2"sv);
	CHECK(fmt::format("{:.0}", -int1) == "-4"sv);
	CHECK(fmt::format("{:.1}", decimal1) == "2.3"sv);
	CHECK(fmt::format("{:.1}", int1) == "4.0"sv);
	CHECK(fmt::format("{:.1}", -decimal1) == "-2.3"sv);
	CHECK(fmt::format("{:.1}", -int1) == "-4.0"sv);
	CHECK(fmt::format("{:.2}", decimal1) == "2.30"sv);
	CHECK(fmt::format("{:.2}", int1) == "4.00"sv);
	CHECK(fmt::format("{:.2}", -decimal1) == "-2.30"sv);
	CHECK(fmt::format("{:.2}", -int1) == "-4.00"sv);
	CHECK(fmt::format("{:.3}", decimal1) == "2.300"sv);
	CHECK(fmt::format("{:.3}", int1) == "4.000"sv);
	CHECK(fmt::format("{:.3}", -decimal1) == "-2.300"sv);
	CHECK(fmt::format("{:.3}", -int1) == "-4.000"sv);
	CHECK(fmt::format("{:.4}", decimal1) == "2.3000"sv);
	CHECK(fmt::format("{:.4}", int1) == "4.0000"sv);
	CHECK(fmt::format("{:.4}", -decimal1) == "-2.3000"sv);
	CHECK(fmt::format("{:.4}", -int1) == "-4.0000"sv);
	CHECK(fmt::format("{:.5}", decimal1) == "2.29998"sv);
	CHECK(fmt::format("{:.5}", int1) == "4.00000"sv);
	CHECK(fmt::format("{:.5}", -decimal1) == "-2.29998"sv);
	CHECK(fmt::format("{:.5}", -int1) == "-4.00000"sv);

	CHECK(fmt::format("{: .0}", decimal1) == " 2"sv);
	CHECK(fmt::format("{: .0}", int1) == " 4"sv);
	CHECK(fmt::format("{: .0}", -decimal1) == "-2"sv);
	CHECK(fmt::format("{: .0}", -int1) == "-4"sv);
	CHECK(fmt::format("{: .1}", decimal1) == " 2.3"sv);
	CHECK(fmt::format("{: .1}", int1) == " 4.0"sv);
	CHECK(fmt::format("{: .1}", -decimal1) == "-2.3"sv);
	CHECK(fmt::format("{: .1}", -int1) == "-4.0"sv);
	CHECK(fmt::format("{: .2}", decimal1) == " 2.30"sv);
	CHECK(fmt::format("{: .2}", int1) == " 4.00"sv);
	CHECK(fmt::format("{: .2}", -decimal1) == "-2.30"sv);
	CHECK(fmt::format("{: .2}", -int1) == "-4.00"sv);
	CHECK(fmt::format("{: .3}", decimal1) == " 2.300"sv);
	CHECK(fmt::format("{: .3}", int1) == " 4.000"sv);
	CHECK(fmt::format("{: .3}", -decimal1) == "-2.300"sv);
	CHECK(fmt::format("{: .3}", -int1) == "-4.000"sv);
	CHECK(fmt::format("{: .4}", decimal1) == " 2.3000"sv);
	CHECK(fmt::format("{: .4}", int1) == " 4.0000"sv);
	CHECK(fmt::format("{: .4}", -decimal1) == "-2.3000"sv);
	CHECK(fmt::format("{: .4}", -int1) == "-4.0000"sv);
	CHECK(fmt::format("{: .5}", decimal1) == " 2.29998"sv);
	CHECK(fmt::format("{: .5}", int1) == " 4.00000"sv);
	CHECK(fmt::format("{: .5}", -decimal1) == "-2.29998"sv);
	CHECK(fmt::format("{: .5}", -int1) == "-4.00000"sv);

	CHECK(fmt::format("{:+.0}", decimal1) == "+2"sv);
	CHECK(fmt::format("{:+.0}", int1) == "+4"sv);
	CHECK(fmt::format("{:+.0}", -decimal1) == "-2"sv);
	CHECK(fmt::format("{:+.0}", -int1) == "-4"sv);
	CHECK(fmt::format("{:+.1}", decimal1) == "+2.3"sv);
	CHECK(fmt::format("{:+.1}", int1) == "+4.0"sv);
	CHECK(fmt::format("{:+.1}", -decimal1) == "-2.3"sv);
	CHECK(fmt::format("{:+.1}", -int1) == "-4.0"sv);
	CHECK(fmt::format("{:+.2}", decimal1) == "+2.30"sv);
	CHECK(fmt::format("{:+.2}", int1) == "+4.00"sv);
	CHECK(fmt::format("{:+.2}", -decimal1) == "-2.30"sv);
	CHECK(fmt::format("{:+.2}", -int1) == "-4.00"sv);
	CHECK(fmt::format("{:+.3}", decimal1) == "+2.300"sv);
	CHECK(fmt::format("{:+.3}", int1) == "+4.000"sv);
	CHECK(fmt::format("{:+.3}", -decimal1) == "-2.300"sv);
	CHECK(fmt::format("{:+.3}", -int1) == "-4.000"sv);
	CHECK(fmt::format("{:+.4}", decimal1) == "+2.3000"sv);
	CHECK(fmt::format("{:+.4}", int1) == "+4.0000"sv);
	CHECK(fmt::format("{:+.4}", -decimal1) == "-2.3000"sv);
	CHECK(fmt::format("{:+.4}", -int1) == "-4.0000"sv);
	CHECK(fmt::format("{:+.5}", decimal1) == "+2.29998"sv);
	CHECK(fmt::format("{:+.5}", int1) == "+4.00000"sv);
	CHECK(fmt::format("{:+.5}", -decimal1) == "-2.29998"sv);
	CHECK(fmt::format("{:+.5}", -int1) == "-4.00000"sv);

	CHECK(fmt::format("{:A< 10.5}", decimal1) == " 2.29998AA"sv);
	CHECK(fmt::format("{:A< 10.5}", int1) == " 4.00000AA"sv);
	CHECK(fmt::format("{:A> 10.5}", decimal1) == "AA 2.29998"sv);
	CHECK(fmt::format("{:A> 10.5}", int1) == "AA 4.00000"sv);
	CHECK(fmt::format("{:A^ 10.5}", decimal1) == "A 2.29998A"sv);
	CHECK(fmt::format("{:A^ 10.5}", int1) == "A 4.00000A"sv);

	CHECK(fmt::format("{:A<10.5}", decimal1) == "2.29998AAA"sv);
	CHECK(fmt::format("{:A<10.5}", int1) == "4.00000AAA"sv);
	CHECK(fmt::format("{:A>10.5}", decimal1) == "AAA2.29998"sv);
	CHECK(fmt::format("{:A>10.5}", int1) == "AAA4.00000"sv);
	CHECK(fmt::format("{:A^10.5}", decimal1) == "A2.29998AA"sv);
	CHECK(fmt::format("{:A^10.5}", int1) == "A4.00000AA"sv);

	CHECK(fmt::format("{:A<10.5}", -decimal1) == "-2.29998AA"sv);
	CHECK(fmt::format("{:A<10.5}", -int1) == "-4.00000AA"sv);
	CHECK(fmt::format("{:A>10.5}", -decimal1) == "AA-2.29998"sv);
	CHECK(fmt::format("{:A>10.5}", -int1) == "AA-4.00000"sv);
	CHECK(fmt::format("{:A^10.5}", -decimal1) == "A-2.29998A"sv);
	CHECK(fmt::format("{:A^10.5}", -int1) == "A-4.00000A"sv);

	int prec = 8;
	int width = 12;
	CHECK(fmt::format("{:A^{}.{}}", -decimal1, width, prec) == "-2.29998779A"sv);
	++prec;
	CHECK(fmt::format("{:A^{}.{}}", -decimal1, width, prec) == "-2.299987792"sv);
	++width;
	CHECK(fmt::format("{:A^{}.{}}", -decimal1, width, prec) == "-2.299987792A"sv);
	prec -= 2;
	CHECK(fmt::format("{:A^{}.{}}", -decimal1, width, prec) == "A-2.2999877AA"sv);
	width += 2;
	CHECK(fmt::format("{:A^{}.{}}", -decimal1, width, prec) == "AA-2.2999877AAA"sv);
	CHECK(fmt::format("{0:A^{2}.{1}}", -decimal1, prec, width) == "AA-2.2999877AAA"sv);

	CHECK(fmt::format("{:010.5}", -decimal1) == "-002.29998"sv);
	CHECK(fmt::format("{:010.5}", decimal1) == "0002.29998"sv);
	CHECK(fmt::format("{: 010.5}", decimal1) == " 002.29998"sv);
	CHECK(fmt::format("{:+010.5}", decimal1) == "+002.29998"sv);
}
