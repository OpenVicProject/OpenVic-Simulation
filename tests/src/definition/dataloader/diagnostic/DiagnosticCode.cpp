#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticCode.hpp"

#include <fmt/format.h>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_misc.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic::dataloader;

TEST_CASE("Diagnostic codes format as uppercase hex by default", "[DiagnosticCode]") {
	constexpr diagnostic_code_t code { 0xC0DE0u };

	CHECK(fmt::format("{}", code) == "C0DE0");

	CHECK(fmt::format("error {}:", code) == "error C0DE0:");

	CHECK(fmt::format("{}", diagnostic_code_t { 0u }) == "0");

	CHECK(fmt::format("{}", diagnostic_code_t { 0xBEEFu }) == "BEEF");
}

TEST_CASE("Explicit presentation types select base and case", "[DiagnosticCode]") {
	constexpr diagnostic_code_t code { 0xC0DE0u };

	SECTION("The type character alone decides hex case") {
		CHECK(fmt::format("{:x}", code) == "c0de0");
		CHECK(fmt::format("{:X}", code) == "C0DE0");
	}

	SECTION("The binary presentation stays lowercase") {
		CHECK(fmt::format("{:b}", code) == "11000000110111100000");
	}

	SECTION("Width and fill prefixes keep the trailing type's case") {
		CHECK(fmt::format("{:08x}", code) == "000c0de0");
		CHECK(fmt::format("{:8x}", code) == "   c0de0");
		CHECK(fmt::format("{:<8x}", code) == "c0de0   ");
		CHECK(fmt::format("{:08}", code) == "000C0DE0");
	}

	SECTION("Dynamic widths compose with the case rules") {
		CHECK(fmt::format("{:{}}", code, 10) == "     C0DE0");
		CHECK(fmt::format("{:0{}}", code, 8) == "000C0DE0");
		CHECK(fmt::format("{:0{}x}", code, 8) == "000c0de0");
	}

	SECTION("An explicit alignment overrides zero fill") {
		CHECK(fmt::format("{:>08X}", code) == "   C0DE0");
	}
}
