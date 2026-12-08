#pragma once

#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>

#include "openvic-simulation/definition/dataloader/dsl/TraverseContext.hpp"

namespace OpenVic::dataloader::dsl::detail {
	template<typename... Ts>
	struct type_list {};

	template<typename T, typename List>
	inline constexpr bool contains_v = false;
	template<typename T, typename... Ts>
	inline constexpr bool contains_v<T, type_list<Ts...>> = (std::is_same_v<T, Ts> || ...);

	template<typename List, typename T>
	struct append_unique {
		using type = List;
	};
	template<typename... Ts, typename T>
	struct append_unique<type_list<Ts...>, T> {
		using type = std::conditional_t<contains_v<T, type_list<Ts...>>, type_list<Ts...>, type_list<Ts..., T>>;
	};

	template<typename Tuple>
	struct to_list;
	template<typename... Ts>
	struct to_list<std::tuple<Ts...>> {
		using type = type_list<std::decay_t<Ts>...>;
	};

	// Detection uses partial specialization, not a requires-probe of std::tuple_cat: tuple_cat is
	// variadic and unconditionally instantiates libc++'s __tuple_cat_return_impl, which hard-errors
	// on non-tuple arguments (MacOSXSDK tuple:1279).
	template<typename T>
	struct is_std_tuple : std::false_type {};
	template<typename... Ts>
	struct is_std_tuple<std::tuple<Ts...>> : std::true_type {};

	template<typename Rule>
	struct contrib {
		static constexpr bool is_void = false;
		static constexpr bool has_generate = false;
		using type = std::tuple<>;
	};

	template<typename Rule>
	requires requires(Rule& r, TraverseContext& c) { r.event_generate_parsers(c); }
	struct contrib<Rule> {
		using R = decltype(std::declval<Rule&>().event_generate_parsers(std::declval<TraverseContext&>()));
		static constexpr bool is_void = std::is_void_v<R>;
		static constexpr bool has_generate = true;

		using type = std::conditional_t<is_void, std::tuple<>, std::conditional_t<is_std_tuple<R>::value, R, std::tuple<R>>>;
	};

	template<typename IndexSeq, std::size_t I>
	struct append_index;
	template<std::size_t... Js, std::size_t I>
	struct append_index<std::index_sequence<Js...>, I> {
		using type = std::index_sequence<Js..., I>;
	};

	template<typename Seen, typename RuleSeen, typename Acc, std::size_t I, typename Tuple>
	struct keep_new;

	template<typename Seen, typename RuleSeen, typename Acc, std::size_t I>
	struct keep_new<Seen, RuleSeen, Acc, I, std::tuple<>> {
		using type = Acc;
	};

	template<typename Seen, typename RuleSeen, typename Acc, std::size_t I, typename Head, typename... Tail>
	struct keep_new<Seen, RuleSeen, Acc, I, std::tuple<Head, Tail...>> {
		using T = std::decay_t<Head>;
		static constexpr bool keep = !contains_v<T, Seen> && !contains_v<T, RuleSeen>;
		using type = typename keep_new<
		    Seen,
		    typename append_unique<RuleSeen, T>::type,
		    std::conditional_t<keep, typename append_index<Acc, I>::type, Acc>,
		    I + 1,
		    std::tuple<Tail...>>::type;
	};

	template<typename Seen, typename RulesTuple, std::size_t I, std::size_t N>
	struct gather;

	template<typename Seen, typename RulesTuple, std::size_t N>
	struct gather<Seen, RulesTuple, N, N> {
		static auto call(TraverseContext&, RulesTuple&) {
			return std::tuple {};
		}
	};

	template<typename Seen, typename RulesTuple, std::size_t I, std::size_t N>
	struct gather {
		using Rule = std::tuple_element_t<I, RulesTuple>;
		using C = contrib<Rule>;
		using contrib_t = typename C::type;
		using CL = typename to_list<contrib_t>::type;

		template<typename L, typename... Us>
		struct app;
		template<typename L>
		struct app<L> {
			using type = L;
		};
		template<typename L, typename U, typename... Us>
		struct app<L, U, Us...> {
			using type = typename app<typename append_unique<L, U>::type, Us...>::type;
		};
		template<typename... Us>
		static auto next(type_list<Us...>) -> typename app<Seen, Us...>::type;
		using next_seen = std::conditional_t<C::is_void, Seen, decltype(next(CL {}))>;

		using kept = typename keep_new<Seen, type_list<>, std::index_sequence<>, 0, contrib_t>::type;

		template<typename ContribTuple, typename Result, std::size_t... Js>
		static auto pick(Result&& result, std::index_sequence<Js...>) {
			if constexpr (std::is_same_v<std::decay_t<Result>, ContribTuple>) {
				return std::tuple_cat(std::make_tuple(std::get<Js>(std::move(result)))...);
			} else if constexpr (sizeof...(Js) == 0) {
				return std::tuple {};
			} else {
				return std::tuple_cat(std::make_tuple(std::move(result)));
			}
		}

		static auto call(TraverseContext& ctx, RulesTuple& rules) {
			if constexpr (!C::has_generate) {
				return gather<next_seen, RulesTuple, I + 1, N>::call(ctx, rules);
			} else {
				auto& rule = std::get<I>(rules);
				if constexpr (C::is_void) {
					rule.event_generate_parsers(ctx);
					return std::tuple_cat(std::tuple {}, gather<next_seen, RulesTuple, I + 1, N>::call(ctx, rules));
				} else {
					auto result = rule.event_generate_parsers(ctx);
					return std::tuple_cat(
					    pick<contrib_t>(std::move(result), kept {}),
					    gather<next_seen, RulesTuple, I + 1, N>::call(ctx, rules)
					);
				}
			}
		}
	};

	template<typename RulesTuple>
	auto unique_event_generate_parsers(TraverseContext& ctx, RulesTuple& rules) {
		constexpr std::size_t N = std::tuple_size_v<RulesTuple>;
		return gather<type_list<>, RulesTuple, 0, N>::call(ctx, rules);
	}
}
