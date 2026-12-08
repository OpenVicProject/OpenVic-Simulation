#pragma once

#include <cstdint>

#include <fmt/base.h>

#include <type_safe/strong_typedef.hpp>

namespace OpenVic::dataloader {
	struct diagnostic_code_t : type_safe::strong_typedef<diagnostic_code_t, std::uint32_t>,
							   type_safe::strong_typedef_op::equality_comparison<diagnostic_code_t>,
							   type_safe::strong_typedef_op::mixed_equality_comparison<diagnostic_code_t, std::uint32_t> {
		using strong_typedef::strong_typedef;
	};
}

template<>
struct fmt::formatter<OpenVic::dataloader::diagnostic_code_t> {
	constexpr fmt::format_parse_context::iterator parse(fmt::format_parse_context& ctx) {
		_specs.set_type(presentation_type::hex);

		// fmt's parse context is the remainder of the format string; parse_format_specs is nesting-aware
		// (handles "{:0{}x}") and returns an iterator just before the field's closing '}', so the
		// presentation-type character, if any, is the one right before it.
		auto const spec_end = fmt::detail::parse_format_specs(
			ctx.begin(), ctx.end(), _specs, ctx,
			fmt::detail::type_constant<type_safe::underlying_type<OpenVic::dataloader::diagnostic_code_t>, char>::value
		);
		if (spec_end == ctx.begin()) {
			_specs.set_upper();
			return spec_end;
		}

		// 'x'/'b' preserve lowercase, everything else defaults to uppercase. Case must come from the
		// trailing type character: fmt sets the upper flag for 'X' but never clears it for 'x', so a
		// width/fill prefix (e.g. "{:08x}") would otherwise keep the uppercase default.
		switch (fmt::detail::to_ascii(*(spec_end - 1))) {
		case 'x': break;
		case 'b': break;
		default:  _specs.set_upper(); break;
		}

		return spec_end;
	}

	fmt::format_context::iterator format(OpenVic::dataloader::diagnostic_code_t value, fmt::format_context& ctx) const;

private:
	fmt::detail::dynamic_format_specs<char> _specs;
};
