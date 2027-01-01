#pragma once

#include <charconv>
#include <compare>
#include <cstdint>
#include <limits>
#include <system_error>
#include <type_traits>

#include <boost/int128/int128.hpp>

#include "openvic-simulation/core/Math.hpp"
#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/core/stl/containers/StackString.hpp"
#include "openvic-simulation/core/string/CharConv.hpp"
#include "openvic-simulation/core/Typedefs.hpp"
#include "openvic-simulation/utility/Logger.hpp"

namespace OpenVic::fp {
	struct stack_string final : public StackString<25> {
	protected:
		using StackString::StackString;
	public:
		constexpr char* front() OV_LIFETIME_BOUND {
			return _array.data();
		}

		constexpr char* back() OV_LIFETIME_BOUND {
			return _array.data() + _array.size();
		}

		constexpr uint8_t& string_size() OV_LIFETIME_BOUND {
			return _string_size;
		}
	};

	OV_SPEED_INLINE static constexpr std::to_chars_result to_chars(
		const fixed_point_t v,
		char* first,
		char* last,
		size_t decimal_places = -1
	) {
		if (first == nullptr || first >= last) {
			return { last, std::errc::value_too_large };
		}

		if (v.is_negative()) {
			*first = '-';
			++first;
			if (last - first <= 1) {
				return { last, std::errc::value_too_large };
			}
		}

		std::to_chars_result result {};
		if (decimal_places == static_cast<size_t>(-1)) {
			result = OpenVic::to_chars(first, last, v.abs().unsafe_truncate<int64_t>());
			if (OV_unlikely(result.ec != std::errc {})) {
				return result;
			}
			if (OV_unlikely(last - result.ptr <= 1)) {
				return result;
			}

			fixed_point_t frac = v.abs().get_frac();
			if (frac != fixed_point_t::_0) {
				*result.ptr = '.';
				++result.ptr;
				do {
					if (OV_unlikely(last - result.ptr <= 1)) {
						return { last, std::errc::value_too_large };
					}
					frac *= 10;
					*result.ptr = static_cast<char>('0' + frac.unsafe_truncate<int64_t>());
					++result.ptr;
					frac = frac.get_frac();
				} while (frac != fixed_point_t::_0);
			}
			return result;
		}

		// Add the specified number of decimal places, potentially 0 (so no decimal point)
		fixed_point_t err = fixed_point_t::_0_50;
		for (size_t i = decimal_places; i > 0; --i) {
			err /= 10;
		}
		fixed_point_t val = v.abs() + err;


		result = OpenVic::to_chars(first, last, val.unsafe_truncate<int64_t>());
		if (OV_unlikely(result.ec != std::errc {})) {
			return result;
		}

		if (decimal_places > 0) {
			if (OV_unlikely(last - result.ptr <= 1)) {
				return result;
			}
			val = val.get_frac();
			*result.ptr = '.';
			result.ptr++;
			do {
				if (OV_unlikely(last - result.ptr <= 1)) {
					return result;
				}
				val *= 10;
				*result.ptr = static_cast<char>('0' + val.unsafe_truncate<int64_t>());
				++result.ptr;
				val = val.get_frac();
			} while (--decimal_places > 0);
		}
		return result;
	}

	OV_SPEED_INLINE static constexpr stack_string to_array(
		const fixed_point_t v,
		size_t decimal_places = -1
	) {
		stack_string str {};
		std::to_chars_result result = OpenVic::fp::to_chars(
			v,
			str.front(),
			str.back(),
			decimal_places
		);
		str.string_size() = result.ptr - str.data();
		return str;
	}

	// Deterministic
	OV_SPEED_INLINE static constexpr std::from_chars_result from_chars(
		fixed_point_t& v,
		char const* begin,
		char const* end
	) {
		static_assert(
			fixed_point_t::PRECISION == 16, "OpenVic::fp::from_chars algorithm expects fixed_point_t::PRECISION to be 16"
		);

		if (begin == nullptr || begin >= end) {
			return { begin, std::errc::invalid_argument };
		}

		char const* p = begin;
		bool negative = *p == '-';

		if (negative) {
			++p;
		}

		// Collect significand + exponent + sticky bit
		uint64_t significand = 0;
		int32_t digits = 0;
		bool saw_digit;

		// Skip leading zeros
		{
			char const* start = p;
			while (p < end && *p == '0') {
				++p;
			}
			saw_digit = start != p;
		}

		// Extra fractional information for correct rounding decisions.
		// We keep up to 13 excess digits; anything beyond becomes a sticky bit.
		uint64_t extra = 0;
		int32_t extra_exp = 0;
		bool sticky = false; // non-zero digit after the extra window

		auto count_digits = [&significand, &extra, &digits, &extra_exp, &p, &end, &sticky,
							 &saw_digit]<bool Integer>(std::bool_constant<Integer>) constexpr {
			int32_t counter = 0;
			while (p < end && *p >= '0' && *p <= '9') {
				saw_digit = true;
				if (digits < 19) {
					significand = significand * 10 + (*p - '0');
					++digits;
					if constexpr (!Integer) {
						++counter;
					}
				} else {
					if constexpr (Integer) {
						++counter;
					}
					// Excess digits
					if (extra_exp < 13) {
						extra = extra * 10 + (*p - '0');
						++extra_exp;
					} else if (*p != '0') {
						sticky = true;
					}
				}
				++p;
			}
			return counter;
		};

		// Integer digits
		int32_t exponent = count_digits(std::true_type {}); // remaining power of ten
		int32_t frac_digits = 0;

		if (p < end && *p == '.') {
			++p;
			frac_digits = count_digits(std::false_type {});
		}

		if (!saw_digit) {
			return { begin, std::errc::invalid_argument };
		}

		exponent -= frac_digits;

		const uint64_t limit = negative ? static_cast<uint64_t>(fixed_point_t::min.get_raw_value())
										: static_cast<uint64_t>(fixed_point_t::max.get_raw_value());

		// Convert significand * 10^exponent -> Q48.16 with correct rounding
		if (exponent >= -19 && exponent <= 18) {
			uint64_t result_raw = 0;

			if (exponent >= 0) {
				// significand * 10^exponent * 2^fixed_point_t::PRECISION
				uint64_t scaled = significand;
				for (uint32_t i = 0; i < exponent; ++i) {
					if (scaled > std::numeric_limits<uint64_t>::max() / 10) {
						return { begin, std::errc::result_out_of_range };
					}
					scaled *= 10;
				}
				if (scaled > (std::numeric_limits<uint64_t>::max() >> fixed_point_t::PRECISION)) {
					return { begin, std::errc::result_out_of_range };
				}
				result_raw = scaled << fixed_point_t::PRECISION;

				if (result_raw > limit) {
					return { begin, std::errc::result_out_of_range };
				}
			} else {
				constexpr uint64_t pow10[] = {
					1ull,
					10ull,
					100ull,
					1000ull,
					10000ull,
					100000ull,
					1000000ull,
					10000000ull,
					100000000ull,
					1000000000ull,
					10000000000ull,
					100000000000ull,
					1000000000000ull,
					10000000000000ull,
					100000000000000ull,
					1000000000000000ull,
					10000000000000000ull,
					100000000000000000ull,
					1000000000000000000ull,
					10000000000000000000ull
				};

				// We need round( significand * 2^fixed_point_t::PRECISION / 10^(-exponent) )
				const uint64_t divisor = pow10[-exponent];

				// Crucial: do the division first on the significand,
				// then scale the remainder. This keeps everything in 64 bits.
				//
				// result = floor(significand / divisor) * 2^fixed_point_t::PRECISION
				//        + round( (significand % divisor) * 2^fixed_point_t::PRECISION / divisor )

				uint64_t q = significand / divisor;
				uint64_t r = significand % divisor;

				// q is the integer part; it must fit after the shift
				if (q > (std::numeric_limits<uint64_t>::max() >> fixed_point_t::PRECISION)) {
					return { begin, std::errc::result_out_of_range };
				}

				result_raw = q << fixed_point_t::PRECISION;

				// Add the fractional contribution from the remainder
				// Compute (r << fixed_point_t::PRECISION) / divisor with correct rounding.

				// Safer order: multiply then divide using 128-bit intermediate
				// (or a careful high/low split). For constexpr-friendliness
				// use a simple but overflow-safe method:

				// Compute (r * 2^fixed_point_t::PRECISION) / divisor
				// = ((r / divisor) * 2^fixed_point_t::PRECISION) + ((r % divisor) * 2^fixed_point_t::PRECISION) / divisor
				// but r < divisor, so first term is 0.

				uint64_t frac_part;
				uint64_t rem;
				{
#if defined(__SIZEOF_INT128__)
					const unsigned __int128 num = static_cast<unsigned __int128>(r) << fixed_point_t::PRECISION;
					frac_part = static_cast<uint64_t>(num / divisor);
					rem = static_cast<uint64_t>(num % divisor);
#else // !defined(__SIZEOF_INT128__)
#if defined(_M_X64) || defined(__x86_64__)
					if (!std::is_constant_evaluated()) {
						const uint64_t full_byte = 64;
						// (r << fixed_point_t::PRECISION) = (a_hi << full_byte) + a_lo
						const uint64_t a_hi = r >> (full_byte - fixed_point_t::PRECISION);
						const uint64_t a_lo = r << fixed_point_t::PRECISION;
#if defined(_MSC_VER)
						frac_part = _udiv128(a_hi, a_lo, divisor, &rem);
#else // !defined(_MSC_VER)
						static constexpr auto udiv128_64 = [](uint64_t hi, uint64_t lo, uint64_t b, uint64_t& r) {
							__asm__("divq %2"
									: "+a"(lo), // rax: dividend low in, quotient out
									  "+d"(hi) // rdx: dividend high in, remainder out
									: "rm"(b)
									: "cc");
							r = hi;
							return lo;
						};

						frac_part = udiv128_64(a_hi, a_lo, divisor, rem);
#endif // defined(_MSC_VER)
					} else
#endif // defined(_M_X64) || defined(__x86_64__)
					{
						const boost::int128::uint128_t num = static_cast<boost::int128::uint128_t>(r)
							<< fixed_point_t::PRECISION;
						frac_part = static_cast<uint64_t>(num / divisor);
						rem = static_cast<uint64_t>(num - frac_part * divisor);
					}
#endif // defined(__SIZEOF_INT128__)
				}

				result_raw += frac_part;

				// Fold the excess digits in at the same scale as `rem`, so they can
				// push whole raw units as well as decide the rounding.
				// extra < 10^max_extra_digits(13), so this stays inside 64 bits.
				uint64_t extra_quot = 0;
				uint64_t extra_rem = 0;
				if (extra_exp > 0) {
					const uint64_t extra_scaled = extra << fixed_point_t::PRECISION;
					extra_quot = extra_scaled / pow10[extra_exp];
					extra_rem = extra_scaled % pow10[extra_exp];
				}

				// rem < divisor <= 10^19 and extra_quot < 2^16, so no overflow here
				const uint64_t total_rem = rem + extra_quot;
				const uint64_t carry = total_rem / divisor;
				rem = total_rem % divisor;

				if (carry > std::numeric_limits<uint64_t>::max() - result_raw) {
					return { begin, std::errc::result_out_of_range };
				}
				result_raw += carry;

				{
					const bool has_tail = rem != 0 || extra_rem != 0 || sticky;
					// The value itself has to fit, not merely its rounding
					const std::strong_ordering compare = result_raw <=> limit;
					if (compare == std::strong_ordering::greater || (compare != std::strong_ordering::less && has_tail)) {
						return { begin, std::errc::result_out_of_range };
					}
				}

				// ----------------------------------------------------------
				// Correct round-to-nearest, ties-to-even using the extra tail
				// ----------------------------------------------------------
				{
					const std::uint64_t half = divisor / 2;
					const std::strong_ordering rem_compare = rem <=> half;
					if (rem_compare == std::strong_ordering::greater) {
						++result_raw;
					} else if (extra_exp == 0) {
						if (rem_compare != std::strong_ordering::less && (sticky || (result_raw & 1) != 0)) {
							++result_raw;
						}
					} else if (
						rem_compare != std::strong_ordering::less && (extra_rem != 0 || sticky || (result_raw & 1) != 0)
					) {
						++result_raw;
					}
				}
			}

			if (negative) {
				if (result_raw == limit) {
					// In the case the value is exactly min, a negation operation overflows
					v = fixed_point_t::parse_raw(static_cast<int64_t>(limit));
				} else {
					v = fixed_point_t::parse_raw(-static_cast<int64_t>(result_raw));
				}
			} else {
				v = fixed_point_t::parse_raw(static_cast<int64_t>(result_raw));
			}

			return { p, std::errc {} };
		}

		// Extreme exponents = out of range
		return { begin, std::errc::result_out_of_range };
	}

	// Deterministic
	OV_SPEED_INLINE static constexpr std::from_chars_result from_chars_with_plus(
		fixed_point_t& v,
		char const* begin,
		char const* end
	) {
		if (begin && *begin == '+') {
			begin++;
			if (begin < end && *begin == '-') {
				return std::from_chars_result { begin, std::errc::invalid_argument };
			}
		}

		return from_chars(v, begin, end);
	}

	// Not Deterministic
	OV_SPEED_INLINE static fixed_point_t parse_unsafe(char const* value) {
		char* endpointer;
		double double_value = std::strtod(value, &endpointer);

		if (*endpointer != '\0') {
			spdlog::error_s("Unsafe fixed point parse failed to parse the end of a string: \"{}\"", endpointer);
		}

		fixed_point_t::value_type integer_value = static_cast<long>(double_value * fixed_point_t::ONE + 0.5 * (double_value < 0 ? -1 : 1));

		return fixed_point_t::parse_raw(integer_value);
	}
}
