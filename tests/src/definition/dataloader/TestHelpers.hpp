#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <openvic-dataloader/detail/SymbolIntern.hpp>
#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <dryad/tree.hpp>

#include "openvic-simulation/core/memory/String.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticBag.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticItem.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticLevel.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticRenderer.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/StringSink.hpp"
#include "openvic-simulation/definition/dataloader/dsl/Diagnostics.hpp"

namespace OpenVic::dataloader::test {
	namespace ast = ovdl::v2script::ast;

	inline std::vector<DiagnosticItem const*> collect(DiagnosticBag const& bag) {
		std::vector<DiagnosticItem const*> out;
		for (DiagnosticItem const& item : bag.diagnostics()) {
			out.push_back(&item);
		}
		return out;
	}

	inline bool code_is(DiagnosticItem const& item, diagnostic::code_type::code_type_t code) {
		return item.diagnostic_code() == static_cast<std::uint32_t>(code);
	}

	inline bool msg_is(DiagnosticItem const& item, std::string_view expected) {
		return item.message() == expected;
	}

	inline bool msg_has(DiagnosticItem const& item, std::string_view needle) {
		return std::string_view(item.message().data(), item.message().size()).find(needle) != std::string_view::npos;
	}

	inline DiagnosticItem const* primary_with_code(DiagnosticBag const& bag, diagnostic::code_type::code_type_t code) {
		for (DiagnosticItem const& item : bag.diagnostics()) {
			if (item.is_primary() && code_is(item, code)) {
				return &item;
			}
		}
		return nullptr;
	}

	inline std::size_t count_code(DiagnosticBag const& bag, diagnostic::code_type::code_type_t code) {
		std::size_t count = 0;
		for (DiagnosticItem const& item : bag.diagnostics()) {
			if (code_is(item, code)) {
				++count;
			}
		}
		return count;
	}

	inline std::size_t count_primaries(DiagnosticBag const& bag, diagnostic::code_type::code_type_t code) {
		std::size_t count = 0;
		for (DiagnosticItem const& item : bag.diagnostics()) {
			if (item.is_primary() && code_is(item, code)) {
				++count;
			}
		}
		return count;
	}

	inline ast::Statement const* statement_at(ast::FileTree const* root, std::size_t index) {
		std::size_t i = 0;
		for (ast::Statement const* statement : root->statements()) {
			if (i == index) {
				return statement;
			}
			++i;
		}
		return nullptr;
	}

	inline bool text_contains(std::string_view haystack, std::string_view needle) {
		return haystack.find(needle) != std::string_view::npos;
	}

	inline std::size_t count_occurrences(std::string_view haystack, std::string_view needle) {
		std::size_t count = 0;
		std::size_t pos = 0;
		while ((pos = haystack.find(needle, pos)) != std::string_view::npos) {
			++count;
			pos += needle.size();
		}
		return count;
	}

	struct TestParser {
		ovdl::v2script::Parser const* parser() const {
			return &_parser;
		}

		ast::FileTree const* root() const {
			return _parser.get_file_node();
		}

		DiagnosticBag const& bag() const {
			return _bag;
		}

		DiagnosticBag& bag() {
			return _bag;
		}

		bool parsed() const {
			return _parsed;
		}

		std::filesystem::path const& path() const {
			return _path;
		}

		explicit TestParser(std::string_view source) : _parser(_error_stream), _bag(&_parser) {
			static std::atomic<unsigned> counter {};
			std::ostringstream name_stream;
			name_stream << "ovsim-traverse-test-" << counter.fetch_add(1) << '-'
						<< std::hash<std::thread::id> {}(std::this_thread::get_id()) << ".v2script";
			_path = std::filesystem::temp_directory_path() / name_stream.str();

			{
				// on Windows, text mode would rewrite '\n' as '\r\n'
				std::ofstream file(_path, std::ios::binary);
				file << source;
			}

			_parser.load_from_file(_path);
			_parsed = _parser.simple_parse();
		}

		~TestParser() {
			std::error_code ec;
#if defined(_WIN32)
			// Windows refuses to delete read-only files.
			std::filesystem::permissions(
			    _path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, ec
			);
#endif
			std::filesystem::remove(_path, ec);
		}

		TestParser(TestParser const&) = delete;
		TestParser& operator=(TestParser const&) = delete;

	private:
		std::ostringstream _error_stream; // swallow parser diagnostics to keep test output quiet
		std::filesystem::path _path;
		ovdl::v2script::Parser _parser;
		bool _parsed = false;
		dataloader::DiagnosticBag _bag;
	};

	struct TestAst : ovdl::SymbolIntern {
		dryad::tree<ast::FileTree> tree;
		symbol_interner_type symbol_interner;

		template<typename T, typename... Args>
		T* create(Args&&... args) {
			return tree.template create<T>(DRYAD_FWD(args)...);
		}

		template<typename T>
		T* create_with_intern(std::string_view view) {
			auto interned = symbol_interner.intern(view.data(), view.size());
			return create<T>(interned);
		}

		ast::IdentifierValue* create_identifier(std::string_view view) {
			return create_with_intern<ast::IdentifierValue>(view);
		}

		ast::StringValue* create_string(std::string_view view) {
			return create_with_intern<ast::StringValue>(view);
		}

		ast::AssignStatement* create_assign(std::string_view lhs, std::string_view rhs) {
			auto* left = create_identifier(lhs);
			auto* right = create_identifier(rhs);
			return create<ast::AssignStatement>(left, right);
		}

		ast::ValueStatement* create_value_statement(std::string_view view) {
			auto* value = create_identifier(view);
			return create<ast::ValueStatement>(value);
		}

		ast::ListValue* create_list(std::initializer_list<ast::Statement*> statements) {
			ast::StatementList slist;
			for (ast::Statement* statement : statements) {
				slist.push_back(statement);
			}
			return create<ast::ListValue>(slist);
		}

		ast::FileTree* create_file_tree(std::initializer_list<ast::Statement*> statements) {
			ast::StatementList slist;
			for (ast::Statement* statement : statements) {
				slist.push_back(statement);
			}
			return create<ast::FileTree>(slist);
		}

		ast::FileTree* create_root() {
			return create<ast::FileTree>();
		}
	};

	class AccumulatingMockSink final : public DiagnosticSink {
	public:
		struct Record {
			memory::string message;
			diagnostic_code_t code { 0u };
			DiagnosticLevel level { DiagnosticLevel::NONE };
			bool primary = true;
			size_t related_count = 0;
		};

		std::vector<Record> records;
		std::vector<std::string> calls;

		void begin() override {
			calls.emplace_back("begin");
		}

		void consume(DiagnosticItem const& item) override {
			const auto message = item.message();
			records.push_back(
				Record {
					.message = memory::string { message.data(), message.size() },
					.code = item.diagnostic_code(),
					.level = item.level(),
					.primary = item.is_primary(),
					.related_count = item.related_items().size(),
				}
			);
			calls.emplace_back("consume");
		}

		void end() override {
			calls.emplace_back("end");
		}

		void flush() override {
			calls.emplace_back("flush");
		}
	};

	class CapturingStringSink final : public DiagnosticSink {
	public:
		CapturingStringSink() : _text_sink(_render_buffer) {}

		void consume(DiagnosticItem const& item) override {
			_text_sink.consume(item);
			_captured.append(_render_buffer.data(), _render_buffer.size());
			_render_buffer.clear();
		}

		void end() override {
			_text_sink.end(); // clears TextSink's file-content cache between batches
		}

		std::string_view captured() const {
			return _captured;
		}

	private:
		memory::string _render_buffer;
		memory::string _captured;
		StringSink _text_sink;
	};

	inline AccumulatingMockSink& add_mock_sink(DiagnosticRenderer& renderer) {
		return *static_cast<AccumulatingMockSink*>(renderer.append_sink(memory::make_unique<AccumulatingMockSink>()));
	}

	inline CapturingStringSink& add_capturing_sink(DiagnosticRenderer& renderer) {
		return *static_cast<CapturingStringSink*>(renderer.append_sink(memory::make_unique<CapturingStringSink>()));
	}

	inline std::string render_bag(DiagnosticBag const& bag) {
		DiagnosticRenderer renderer;
		CapturingStringSink& sink = add_capturing_sink(renderer);
		renderer.render(bag);
		return std::string { sink.captured() };
	}
}
