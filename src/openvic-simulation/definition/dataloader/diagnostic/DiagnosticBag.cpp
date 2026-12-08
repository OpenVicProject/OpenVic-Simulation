#include "DiagnosticBag.hpp"

#include <fmt/base.h>

#include <range/v3/algorithm/sort.hpp>

#include <spdlog/common.h>
#include <spdlog/logger.h>

#include "openvic-simulation/core/memory/Formatting.hpp"
#include "openvic-simulation/core/memory/Vector.hpp"
#include "openvic-simulation/core/Typedefs.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticItem.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticLevel.hpp"

using namespace OpenVic::dataloader;

DiagnosticBag::DiagnosticBag(ovdl::v2script::Parser const* parser) : _parser(parser) {}

DiagnosticBag::DiagnosticBag(DiagnosticBag const& other) : _parser(other._parser) {
	adopt_items_copy(other._diagnostics);
}

DiagnosticBag& DiagnosticBag::operator=(DiagnosticBag const& other) {
	if (this != &other) {
		_parser = other._parser;
		_diagnostics.clear();
		adopt_items_copy(other._diagnostics);
	}
	return *this;
}

DiagnosticBag::DiagnosticBag(DiagnosticBag&& other) : _parser(std::exchange(other._parser, nullptr)) {
	adopt_items_move(other._diagnostics);
}

DiagnosticBag& DiagnosticBag::operator=(DiagnosticBag&& other) {
	if (this != &other) {
		_parser = std::exchange(other._parser, nullptr);
		_diagnostics.clear();
		adopt_items_move(other._diagnostics);
	}
	return *this;
}

void DiagnosticBag::adopt_items_copy(memory::colony<DiagnosticItem> const& source) {
	memory::vector<std::pair<DiagnosticItem const*, DiagnosticItem*>> address_map;
	address_map.reserve(source.size());
	for (DiagnosticItem const& item : source) {
		address_map.emplace_back(&item, &*_diagnostics.emplace(item));
	}
	rebind_adopted_items(address_map.data(), address_map.size());
}

void DiagnosticBag::adopt_items_move(memory::colony<DiagnosticItem>& source) {
	memory::vector<std::pair<DiagnosticItem const*, DiagnosticItem*>> address_map;
	address_map.reserve(source.size());
	for (DiagnosticItem& item : source) {
		address_map.emplace_back(&item, &*_diagnostics.emplace(OV_MOV(item)));
	}
	rebind_adopted_items(address_map.data(), address_map.size());
	source.clear();
}

void DiagnosticBag::rebind_adopted_items(
    std::pair<DiagnosticItem const*, DiagnosticItem*> const* address_map_first, size_t address_map_count
) {
	for (DiagnosticItem& item : _diagnostics) {
		item._bag = this;
		for (DiagnosticItem const*& related : item._related_items) {
			for (size_t i = 0; i < address_map_count; ++i) {
				if (address_map_first[i].first == related) {
					related = address_map_first[i].second;
					break;
				}
			}
		}
	}
}

DiagnosticItem& DiagnosticBag::fatal(ovdl::v2script::ast::Node const* node) {
	return report(DiagnosticLevel::FATAL, node);
}

DiagnosticItem& DiagnosticBag::error(ovdl::v2script::ast::Node const* node) {
	return report(DiagnosticLevel::ERROR, node);
}

DiagnosticItem& DiagnosticBag::warning(ovdl::v2script::ast::Node const* node) {
	return report(DiagnosticLevel::WARN, node);
}

DiagnosticItem& DiagnosticBag::info(ovdl::v2script::ast::Node const* node) {
	return report(DiagnosticLevel::INFO, node);
}

DiagnosticItem& DiagnosticBag::hint(ovdl::v2script::ast::Node const* node) {
	return report(DiagnosticLevel::HINT, node);
}

DiagnosticItem& DiagnosticBag::suggestion(ovdl::v2script::ast::Node const* node) {
	return report(DiagnosticLevel::SUGGEST, node);
}

DiagnosticItem& DiagnosticBag::report(DiagnosticLevel level, ovdl::v2script::ast::Node const* node) {
	return _report({ *this, node }).with_level(level);
}

DiagnosticItem& DiagnosticBag::_report(DiagnosticItem&& item) {
	DiagnosticItem& report = *_diagnostics.emplace(std::move(item));
	report._bag = this;
	return report;
}

void DiagnosticBag::clear() {
	_diagnostics.clear();
}

void DiagnosticBag::sort() {
	_diagnostics.sort([](DiagnosticItem const& a, DiagnosticItem const& b) -> bool {
		if (a.is_primary() != b.is_primary()) {
			return a.is_primary();
		}

		const ovdl::FilePosition a_location = a.location();
		const ovdl::FilePosition b_location = b.location();
		if (a_location.start_line != b_location.start_line) {
			return a_location.start_line < b_location.start_line;
		}
		if (a_location.start_column != b_location.start_column) {
			return a_location.start_column < b_location.start_column;
		}

		return a.level() > b.level();
	});
}

DiagnosticBag DiagnosticBag::as_sorted() const {
	DiagnosticBag sorted(*this);
	sorted.sort();
	return sorted;
}

template<bool IsParserNullptr>
void DiagnosticBag::log_to_impl(spdlog::logger* logger) const {
	for (DiagnosticItem const& item : _diagnostics) {
		if (item.is_secondary()) {
			continue;
		}

		spdlog::level::level_enum log_level;
		switch (item.level()) {
		case DiagnosticLevel::NONE:    continue;
		case DiagnosticLevel::FATAL:
		case DiagnosticLevel::ERROR:   log_level = spdlog::level::err; break;
		case DiagnosticLevel::WARN:    log_level = spdlog::level::warn; break;
		case DiagnosticLevel::INFO:
		case DiagnosticLevel::HINT:
		case DiagnosticLevel::SUGGEST: log_level = spdlog::level::info; break;
		}

		if (item.related_items().empty()) {
			if constexpr (IsParserNullptr) {
				logger->log(log_level, item.message());
			} else {
				logger->log(
				    log_level,
				    "{}:{}:{}: {}",
				    item.filepath(),
				    item.location().start_line,
				    item.location().start_column,
				    item.message()
				);
			}
		} else {
			memory::fmt::basic_memory_buffer<char, 250> buf;
			auto out = fmt::appender(buf);

			DiagnosticItem const* last = item.related_items().back();
			for (DiagnosticItem const* sec : item.related_items()) {
				switch (sec->level()) {
				case DiagnosticLevel::NONE:    break;
				case DiagnosticLevel::FATAL:   out = fmt::detail::write<char>(out, "fatal: "); break;
				case DiagnosticLevel::ERROR:   out = fmt::detail::write<char>(out, "error: "); break;
				case DiagnosticLevel::WARN:    out = fmt::detail::write<char>(out, "warning: "); break;
				case DiagnosticLevel::INFO:    out = fmt::detail::write<char>(out, "info: "); break;
				case DiagnosticLevel::HINT:    out = fmt::detail::write<char>(out, "hint: "); break;
				case DiagnosticLevel::SUGGEST: out = fmt::detail::write<char>(out, "suggestion: "); break;
				}
				if constexpr (IsParserNullptr) {
					out = fmt::detail::write<char>(out, sec->message());
				} else {
					out = fmt::detail::write<char>(out, sec->filepath());
					out = fmt::detail::write<char>(out, ':');
					out = fmt::detail::write<char>(out, sec->location().start_line);
					out = fmt::detail::write<char>(out, ':');
					out = fmt::detail::write<char>(out, sec->location().start_column);
					out = fmt::detail::write<char>(out, ": ");
					out = fmt::detail::write<char>(out, sec->message());
				}
				if (last != sec) {
					out = fmt::detail::write<char>(out, "\n\t");
				}
			}

			std::string_view sv { buf.data(), buf.size() };
			if constexpr (IsParserNullptr) {
				logger->log(log_level, "{}\n\t{}", item.message(), sv);
			} else {
				logger->log(
				    log_level,
				    "{}:{}:{}: {}\n\t{}",
				    item.filepath(),
				    item.location().start_line,
				    item.location().start_column,
				    item.message(),
				    sv
				);
			}
		}
	}
}

void DiagnosticBag::log_to(spdlog::logger* logger) const {
	if (parser() == nullptr) {
		log_to_impl<true>(logger);
		return;
	}

	log_to_impl<false>(logger);
}

ovdl::v2script::Parser const* DiagnosticBag::parser() const {
	return _parser;
}

OpenVic::memory::colony<DiagnosticItem> const& DiagnosticBag::diagnostics() const& {
	return _diagnostics;
}

OpenVic::memory::colony<DiagnosticItem> DiagnosticBag::diagnostics() && {
	return OV_MOV(_diagnostics);
}

size_t DiagnosticBag::error_count() const {
	size_t count = 0;
	for (DiagnosticItem const& item : _diagnostics) {
		switch (item.level()) {
		case DiagnosticLevel::FATAL: [[fallthrough]];
		case DiagnosticLevel::ERROR: ++count; break;
		default: break;
		}
	}
	return count;
}

size_t DiagnosticBag::warning_count() const {
	size_t count = 0;
	for (DiagnosticItem const& item : _diagnostics) {
		if (item.level() == DiagnosticLevel::WARN) {
			++count;
		}
	}
	return count;
}

bool DiagnosticBag::has_fatal_error() const {
	for (DiagnosticItem const& item : _diagnostics) {
		if (item.level() == DiagnosticLevel::FATAL) {
			return true;
		}
	}
	return false;
}
