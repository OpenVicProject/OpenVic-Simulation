#include <filesystem>
#include <fstream>
#include <string>

#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticBag.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticRenderer.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_misc.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

TEST_CASE("Every level renders its word prefix and codes render as uppercase hex", "[TextSink]") {
	SECTION("Zero codes render bare word prefixes for every level") {
		DiagnosticBag bag { nullptr };
		bag.fatal(nullptr).with_message("fatal message");
		bag.error(nullptr).with_message("error message");
		bag.warning(nullptr).with_message("warning message");
		bag.info(nullptr).with_message("info message");
		bag.hint(nullptr).with_message("hint message");
		bag.suggestion(nullptr).with_message("suggest message");

		std::string const out = render_bag(bag);
		CHECK(text_contains(out, "fatal: fatal message"));
		CHECK(text_contains(out, "error: error message"));
		CHECK(text_contains(out, "warning: warning message"));
		CHECK(text_contains(out, "info: info message"));
		CHECK(text_contains(out, "hint: hint message"));
		CHECK(text_contains(out, "suggestion: suggest message"));
		CHECK(!text_contains(out, "suggest: "));
		CHECK(!text_contains(out, "suggest C"));
	}

	SECTION("Codes render in uppercase hex after the level word") {
		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_code(0xC0300).with_message("expected keys message");
		bag.warning(nullptr).with_code(0xC0402).with_message("map key message");
		bag.suggestion(nullptr).with_code(0xC0400u).with_message("coded form message");

		std::string const out = render_bag(bag);
		CHECK(text_contains(out, "error C0300: expected keys message"));
		CHECK(text_contains(out, "warning C0402: map key message"));
		CHECK(text_contains(out, "suggestion C0400: coded form message"));
		CHECK(!text_contains(out, "suggest C"));
	}
}

TEST_CASE("A null-parser item renders a degenerate annotation without a file", "[TextSink]") {
	SECTION("The sentinel header and caret rows render") {
		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_message("null-parser message");

		std::string const out = render_bag(bag);
		CHECK(text_contains(out, "error: null-parser message"));
		CHECK(text_contains(out, ":4294967295:4294967295"));
		CHECK(text_contains(out, "     │\n"));
		CHECK(text_contains(out, "4294967295 │ \n"));
		CHECK(text_contains(out, "     │ ^ here"));
		CHECK(!text_contains(out, "ovsim-traverse-test"));
	}

	SECTION("Every item of one bag accumulates into a single render") {
		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_message("first message");
		bag.warning(nullptr).with_message("second message");
		bag.info(nullptr).with_message("third message");

		std::string const out = render_bag(bag);
		CHECK(text_contains(out, "error: first message"));
		CHECK(text_contains(out, "warning: second message"));
		CHECK(text_contains(out, "info: third message"));
		CHECK(count_occurrences(out, "     │\n") == 3);
	}

	SECTION("Output carries no ANSI escapes or control characters") {
		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_code(0xC0300).with_message("style message").hint(nullptr).with_message("style hint");

		std::string const out = render_bag(bag);
		CHECK(out.find('\033') == std::string::npos);
		for (char c : out) {
			CAPTURE(c);
			CHECK(c == '\n' || static_cast<unsigned char>(c) >= 0x20);
		}
	}
}

TEST_CASE("Secondaries render inline under the primary", "[TextSink]") {
	SECTION("A null-parser secondary underlines with a tilde and no word prefix") {
		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_code(0xC0300).with_message("primary message").hint(nullptr).with_message("hint message");

		std::string const out = render_bag(bag);
		CHECK(text_contains(out, "error C0300: primary message"));
		CHECK(text_contains(out, "     │ ^ here"));
		CHECK(text_contains(out, "     │ ~ hint message"));
		CHECK(!text_contains(out, "hint: hint message"));
		CHECK(count_occurrences(out, "~ hint message") == 1);
		CHECK(count_occurrences(out, "primary message") == 1);
	}

	SECTION("A secondary sharing the primary filepath renders with no second header") {
		TestParser parser { "key = value\nnested = x\n" };
		REQUIRE(parser.parsed());

		ovdl::v2script::ast::Statement const* first = statement_at(parser.root(), 0);
		ovdl::v2script::ast::Statement const* second = statement_at(parser.root(), 1);
		REQUIRE(first != nullptr);
		REQUIRE(second != nullptr);

		DiagnosticBag& bag = parser.bag();
		DiagnosticItem& primary = bag.error(first).with_message("primary message");
		primary.hint(second).with_message("related hint");

		std::string const out = render_bag(bag);
		// The rendered header uses the parser's canonicalised file path (set_file_path applies
		// weakly_canonical), which differs from the raw temp path when canonicalisation alters the string
		// (e.g. GitHub Actions' 8.3-short-name TEMP), so compare against that rather than parser.path().
		CHECK(count_occurrences(out, parser.parser()->get_file_path()) == 1);
		CHECK(text_contains(out, "   1 │ key = value⏎"));
		CHECK(text_contains(out, "     │ ^ here"));
		CHECK(text_contains(out, "   2 │ nested = x⏎"));
		CHECK(text_contains(out, "     │ ~ related hint"));
		CHECK(!text_contains(out, "hint: related hint"));
	}
}

TEST_CASE("Annotated rendering against a real parsed file", "[TextSink]") {
	SECTION("A point location extends to exactly one code unit") {
		TestParser parser { "key = value\nnested = {\n\tinner = x\n}\n" };
		REQUIRE(parser.parsed());

		ovdl::v2script::ast::Statement const* first = statement_at(parser.root(), 0);
		REQUIRE(first != nullptr);

		ovdl::FilePosition const pos = parser.parser()->get_position(first);
		CHECK(pos.start_line == 1);
		CHECK(pos.start_line == pos.end_line);
		CHECK(pos.start_column == 1);
		CHECK(pos.start_column == pos.end_column);

		DiagnosticBag& bag = parser.bag();
		bag.error(first).with_code(0xC0300).with_message("single line error");

		std::string const out = render_bag(bag);
		// Compare against the parser's canonicalised path, matching what the renderer emits.
		std::string const header = std::string { parser.parser()->get_file_path() } + ":1:1";
		CHECK(text_contains(out, "error C0300: single line error"));
		CHECK(text_contains(out, header));
		CHECK(text_contains(out, "     │\n"));
		CHECK(text_contains(out, "   1 │ key = value⏎"));
		CHECK(text_contains(out, "     │ ^ here"));
		CHECK(count_occurrences(out, "^") == 1);
	}

	SECTION("A multi-line range truncates at the first newline") {
		TestParser parser { "key = value\nnested = {\n\tinner = x\n}\n" };
		REQUIRE(parser.parsed());

		ovdl::v2script::ast::Statement const* second = statement_at(parser.root(), 1);
		REQUIRE(second != nullptr);
		CHECK(second->kind() == ovdl::v2script::ast::NodeKind::AssignStatement);
		auto const* assign = static_cast<ovdl::v2script::ast::AssignStatement const*>(second);
		ovdl::v2script::ast::Value const* right = assign->right();
		REQUIRE(right != nullptr);
		CHECK(right->kind() == ovdl::v2script::ast::NodeKind::ListValue);

		ovdl::FilePosition const pos = parser.parser()->get_position(right);
		CHECK(pos.start_line == 2);
		CHECK(pos.start_column == 10);
		CHECK(pos.end_line == 4);

		DiagnosticBag& bag = parser.bag();
		bag.warning(right).with_message("multiline truncation message");

		std::string const out = render_bag(bag);
		// Compare against the parser's canonicalised path, matching what the renderer emits.
		std::string const header = std::string { parser.parser()->get_file_path() } + ":2:10";
		CHECK(text_contains(out, "warning: multiline truncation message"));
		CHECK(text_contains(out, header));
		CHECK(text_contains(out, "   2 │ nested = {⏎"));
		CHECK(text_contains(out, "     │          ^^^ here"));
		CHECK(count_occurrences(out, "^") == 3);
		CHECK(!text_contains(out, "inner = x"));
	}

	SECTION("Non-ASCII code points render as U+XXXX glyphs") {
		TestParser parser { "café = value\n" };
		REQUIRE(parser.parsed());

		ovdl::v2script::ast::Statement const* first = statement_at(parser.root(), 0);
		REQUIRE(first != nullptr);

		DiagnosticBag& bag = parser.bag();
		bag.error(first).with_message("non ascii message");

		std::string const out = render_bag(bag);
		CHECK(text_contains(out, "caf⟨U+00E9⟩ = value⏎")); // spellchecker:disable-line
		CHECK(text_contains(out, "     │ ^ here"));
	}

	SECTION("Re-renders reproduce identical output from the file-content cache") {
		TestParser parser { "key = value\nnested = {\n\tinner = x\n}\n" };
		REQUIRE(parser.parsed());

		ovdl::v2script::ast::Statement const* first = statement_at(parser.root(), 0);
		ovdl::v2script::ast::Statement const* second = statement_at(parser.root(), 1);
		REQUIRE(first != nullptr);
		REQUIRE(second != nullptr);

		DiagnosticBag& bag = parser.bag();
		bag.error(first).with_message("cache message one");
		bag.warning(second).with_message("cache message two");

		std::string const out_first = render_bag(bag);
		CHECK(text_contains(out_first, "cache message one"));
		CHECK(text_contains(out_first, "cache message two"));
		CHECK(text_contains(out_first, "   1 │ key = value⏎"));
		CHECK(text_contains(out_first, "   2 │ nested = {⏎"));

		std::string const out_second = render_bag(bag);
		CHECK(out_second == out_first);
	}
}

TEST_CASE("A readable but not writable source file still renders full annotations", "[TextSink]") {
	TestParser parser { "key = value\n" };
	REQUIRE(parser.parsed());
	std::filesystem::permissions(parser.path(), std::filesystem::perms::owner_read);

	ovdl::v2script::ast::Statement const* first = statement_at(parser.root(), 0);
	REQUIRE(first != nullptr);

	DiagnosticBag& bag = parser.bag();
	bag.error(first).with_message("readonly message");

	std::string const out = render_bag(bag);
	CHECK(text_contains(out, "error: readonly message"));
	CHECK(text_contains(out, "   1 │ key = value⏎"));
	CHECK(text_contains(out, "     │ ^ here"));
}

TEST_CASE("A missing source file degrades cleanly instead of aborting", "[TextSink]") {
	TestParser parser { "key = value\n" };
	REQUIRE(parser.parsed());
	REQUIRE(std::filesystem::remove(parser.path()));

	ovdl::v2script::ast::Statement const* first = statement_at(parser.root(), 0);
	REQUIRE(first != nullptr);

	DiagnosticBag& bag = parser.bag();
	bag.error(first).with_message("missing file message");

	std::string const out = render_bag(bag);
	CHECK(text_contains(out, "error: missing file message"));
	CHECK(!text_contains(out, "key = value"));
}

TEST_CASE("Invalid and control bytes in source content render as visible escapes", "[TextSink]") {
	auto render_with_raw_content = [](std::string_view raw) -> std::string {
		TestParser parser { "key = value\n" };
		{
			std::ofstream file(parser.path(), std::ios::binary | std::ios::trunc);
			file.write(raw.data(), std::streamsize(raw.size()));
		}
		ovdl::v2script::ast::Statement const* first = statement_at(parser.root(), 0);
		if (first == nullptr) {
			return {};
		}
		DiagnosticBag& bag = parser.bag();
		bag.error(first).with_message("invalid byte message");
		return render_bag(bag);
	};

	SECTION("A stray continuation byte renders as a hex escape") {
		std::string const out = render_with_raw_content(
			"a\x80"
			"b = value\n"
		);
		REQUIRE(!out.empty());
		CHECK(text_contains(out, "a0x80b = value⏎"));
	}

	SECTION("A lead byte whose continuation is missing renders only the lead byte") {
		std::string const out = render_with_raw_content(
			"a\xC3"
			"b = value\n"
		);
		REQUIRE(!out.empty());
		CHECK(text_contains(out, "a0xC3b = value⏎"));
	}

	SECTION("A truncated multi-byte sequence at true EOF renders its consumed lead byte") {
		std::string const out = render_with_raw_content("key = calf\xC3");
		REQUIRE(!out.empty());
		CHECK(text_contains(out, "key = calf"));
		CHECK(text_contains(out, "0xC3"));
	}

	SECTION("A surrogate half renders as three hex escapes") {
		std::string const out = render_with_raw_content(
			"a\xED\xA0\x80"
			"b = value\n"
		);
		REQUIRE(!out.empty());
		CHECK(text_contains(out, "a0xED0xA00x80b = value⏎"));
	}

	SECTION("An overlong sequence renders both bytes as hex escapes") {
		std::string const out = render_with_raw_content(
			"a\xC0\xAF"
			"b = value\n"
		);
		REQUIRE(!out.empty());
		CHECK(text_contains(out, "a0xC00xAFb = value⏎"));
	}

	SECTION("An out-of-range code point renders all four bytes as hex escapes") {
		std::string const out = render_with_raw_content(
			"a\xF4\x90\x80\x80"
			"b = value\n"
		);
		REQUIRE(!out.empty());
		CHECK(text_contains(out, "a0xF40x900x800x80b = value⏎"));
	}

	SECTION("A C1 control encoded as valid UTF-8 renders as a U+ glyph") {
		std::string const out = render_with_raw_content(
			"a\xC2\x80"
			"b = value\n"
		);
		REQUIRE(!out.empty());
		CHECK(text_contains(out, "a⟨U+0080⟩b = value⏎"));
	}

	SECTION("NUL and TAB render as named control glyphs") {
		// Explicit length: string_view(const char*) is strlen-based and would truncate at the
		// embedded NUL (the raw bytes must reach the file byte-exact).
		std::string const out = render_with_raw_content(
			std::string_view { "a\x00"
							   "b\tc = value\n",
							   14 }
		);
		REQUIRE(!out.empty());
		CHECK(text_contains(out, "a⟨NUL⟩b⇨c = value⏎"));
	}

	SECTION("An end-of-file byte stops rendering the rest of the line") {
		std::string const out = render_with_raw_content(
			"ke\xFF"
			"ep = value\n"
		);
		REQUIRE(!out.empty());
		CHECK(text_contains(out, "│ ke"));
		CHECK(!text_contains(out, "ep = value"));
	}

	SECTION("CRLF content still resolves markers and renders the anchored line") {
		TestParser parser { "key = value\nnested = x\n" };
		REQUIRE(parser.parsed());

		ovdl::v2script::ast::Statement const* second = statement_at(parser.root(), 1);
		REQUIRE(second != nullptr);

		{
			std::string const crlf = "key = value\r\nnested = x\r\n";
			std::ofstream file(parser.path(), std::ios::binary | std::ios::trunc);
			file.write(crlf.data(), std::streamsize(crlf.size()));
		}

		DiagnosticBag& bag = parser.bag();
		bag.warning(second).with_message("crlf message");

		std::string const out = render_bag(bag);
		CHECK(text_contains(out, "warning: crlf message"));
		CHECK(text_contains(out, "nested = x"));
		CHECK(text_contains(out, "     │ ^ here"));
		CHECK(out.find('\r') == std::string::npos);
	}
}
