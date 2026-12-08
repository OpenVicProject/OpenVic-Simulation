#pragma once

#include <utility>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <range/v3/view/filter.hpp>

#include "openvic-simulation/core/memory/Colony.hpp"
#include "openvic-simulation/core/Typedefs.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticCode.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticItem.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticLevel.hpp"

namespace spdlog {
	class logger;
}

namespace OpenVic::dataloader {
	class DiagnosticBag {
	public:
		friend class DiagnosticItem;

		DiagnosticBag(ovdl::v2script::Parser const* parser);

		DiagnosticBag(DiagnosticBag const& other);
		DiagnosticBag& operator=(DiagnosticBag const& other);
		DiagnosticBag(DiagnosticBag&& other);
		DiagnosticBag& operator=(DiagnosticBag&& other);

		DiagnosticItem& fatal(ovdl::v2script::ast::Node const* node) OV_LIFETIME_BOUND;
		DiagnosticItem& error(ovdl::v2script::ast::Node const* node) OV_LIFETIME_BOUND;
		DiagnosticItem& warning(ovdl::v2script::ast::Node const* node) OV_LIFETIME_BOUND;
		DiagnosticItem& info(ovdl::v2script::ast::Node const* node) OV_LIFETIME_BOUND;
		DiagnosticItem& hint(ovdl::v2script::ast::Node const* node) OV_LIFETIME_BOUND;
		DiagnosticItem& suggestion(ovdl::v2script::ast::Node const* node) OV_LIFETIME_BOUND;
		DiagnosticItem& report(DiagnosticLevel level, ovdl::v2script::ast::Node const* node) OV_LIFETIME_BOUND;

		void clear();
		void sort();

		DiagnosticBag as_sorted() const;

		void log_to(spdlog::logger* logger) const;

		ovdl::v2script::Parser const* parser() const;

		memory::colony<DiagnosticItem> const& diagnostics() const & OV_LIFETIME_BOUND;
		memory::colony<DiagnosticItem> diagnostics() &&;

		size_t error_count() const;
		size_t warning_count() const;
		bool has_fatal_error() const;

		template<typename Predicate>
		auto filter(Predicate&& predicate) const OV_LIFETIME_BOUND {
			return _diagnostics | ranges::views::filter(std::forward<Predicate>(predicate));
		}

		auto errors() const OV_LIFETIME_BOUND {
			return filter([](DiagnosticItem const& d) {
				return d.level() <= DiagnosticLevel::ERROR;
			});
		}

		auto warnings() const OV_LIFETIME_BOUND {
			return filter([](DiagnosticItem const& d) {
				return d.level() == DiagnosticLevel::WARN;
			});
		}

		auto of_level(DiagnosticLevel level) const OV_LIFETIME_BOUND {
			return filter([level](DiagnosticItem const& d) {
				return d.level() == level;
			});
		}

		auto of_code(diagnostic_code_t code) const OV_LIFETIME_BOUND {
			return filter([code](DiagnosticItem const& d) {
				return d.diagnostic_code() == code;
			});
		}

	private:
		memory::colony<DiagnosticItem> _diagnostics;
		ovdl::v2script::Parser const* _parser;

		DiagnosticItem& _report(DiagnosticItem&& item) OV_LIFETIME_BOUND;

		void adopt_items_copy(memory::colony<DiagnosticItem> const& source);
		void adopt_items_move(memory::colony<DiagnosticItem>& source);
		void rebind_adopted_items(std::pair<DiagnosticItem const*, DiagnosticItem*> const* address_map_first,
		                          size_t address_map_count);

		template<bool IsParserNullptr>
		void log_to_impl(spdlog::logger* logger) const;
	};
}
