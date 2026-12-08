#include <atomic>
#include <cstdio>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
// Minimal declarations so this test does not have to include windows.h, whose ERROR macro
// collides with DiagnosticLevel::ERROR and other project identifiers.
extern "C" _declspec(dllimport) int __stdcall CreatePipe(void**, void**, void*, unsigned long);
extern "C" _declspec(dllimport) int __stdcall CloseHandle(void*);
#else
#include <unistd.h>
#endif
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticRenderer.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/FileSink.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_constexpr.hpp>
#include <snitch/snitch_macros_misc.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

namespace {
	struct TempFile {
		std::filesystem::path path;
		std::FILE* file = nullptr;

		explicit TempFile(std::string_view tag) {
			static std::atomic<unsigned> counter {};
			path = std::filesystem::temp_directory_path() /
				("ovsim-filesink-test-" + std::to_string(counter.fetch_add(1)) + "-" + std::string(tag) + ".txt");
			file = std::fopen(path.string().c_str(), "wb");
		}

		void close() {
			if (file != nullptr) {
				std::fclose(file);
				file = nullptr;
			}
		}

		~TempFile() {
			close();
			std::error_code ec;
			std::filesystem::remove(path, ec);
		}

		TempFile(TempFile const&) = delete;
		TempFile& operator=(TempFile const&) = delete;
	};

	std::string read_file(std::filesystem::path const& path) {
		std::ifstream file(path, std::ios::binary);
		return std::string { std::istreambuf_iterator<char> { file }, std::istreambuf_iterator<char> {} };
	}

	void break_underlying_fd(std::FILE* file) {
#if defined(_WIN32)
		// Make stdio writes to the file fail while keeping the CRT file descriptor registered and
		// the backing handle valid. _close() would unregister the descriptor, and the MSVC debug
		// CRT treats subsequent stdio calls on it as an invalid parameter and aborts
		void* pipe_read {};
		void* pipe_write {};
		::CreatePipe(&pipe_read, &pipe_write, nullptr, 0);
		::CloseHandle(pipe_read);
		const int pipe_fd = ::_open_osfhandle(
		    reinterpret_cast<intptr_t>(pipe_write), _O_WRONLY); // spellchecker:disable-line
		::_dup2(pipe_fd, ::_fileno(file)); // closes the real file's descriptor and reuses its number
		::_close(pipe_fd); // release the temporary descriptor
#else
		::close(::fileno(file));
#endif
	}
}

TEST_CASE("FileSink renders consumed items byte-exact as unstyled plain text", "[FileSink]") {
	CONSTEXPR_CHECK(!FileSink::Options {}.use_styles);

	SECTION("An explicit unstyled round-trip equals the captured render") {
		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_code(0xC0300u).with_message("sink message one");
		bag.warning(nullptr).with_message("sink message two");
		bag.info(nullptr).with_message("sink message three");

		TempFile temp { "roundtrip" };
		REQUIRE(temp.file != nullptr);

		{
			DiagnosticRenderer renderer;
			renderer.emplace_sink<FileSink>(temp.file, FileSink::Options { .use_styles = false });
			renderer.render(bag);
		} // renderer + FileSink destroyed here; the FILE* stays caller-owned and open

		temp.close();
		std::string const contents = read_file(temp.path);

		std::string const expected = render_bag(bag);
		REQUIRE(!expected.empty());
		CHECK(contents == expected);

		CHECK(contents.find('\033') == std::string::npos);

		CHECK(text_contains(contents, "error C0300: sink message one"));
		CHECK(text_contains(contents, "warning: sink message two"));
		CHECK(text_contains(contents, "info: sink message three"));
		CHECK(count_occurrences(contents, "sink message one") == 1);
		CHECK(count_occurrences(contents, "sink message two") == 1);
		CHECK(count_occurrences(contents, "sink message three") == 1);
	}

	SECTION("Default construction writes plain text with no ANSI escapes") {
		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_code(0xC0300u).with_message("default style message");
		std::vector<DiagnosticItem const*> const items = collect(bag);
		REQUIRE(items.size() == 1);

		TempFile temp { "default-styles" };
		REQUIRE(temp.file != nullptr);
		{
			FileSink sink { temp.file };
			sink.begin();
			sink.consume(*items[0]);
			sink.flush();
			sink.end();
		}

		temp.close();
		std::string const contents = read_file(temp.path);

		REQUIRE(!contents.empty());
		CHECK(contents.find('\033') == std::string::npos);
		CHECK(text_contains(contents, "error C0300: default style message"));
	}
}

TEST_CASE("FileSink with use_styles opts into ANSI-styled output", "[FileSink]") {
	DiagnosticBag bag { nullptr };
	bag.error(nullptr).with_code(0xC0300u).with_message("styled message");

	TempFile temp { "styled" };
	REQUIRE(temp.file != nullptr);
	{
		DiagnosticRenderer renderer;
		renderer.emplace_sink<FileSink>(temp.file, FileSink::Options { .use_styles = true });
		renderer.render(bag);
	} // renderer + FileSink destroyed here; the FILE* stays caller-owned and open

	temp.close();
	std::string const contents = read_file(temp.path);

	REQUIRE(!contents.empty());
	CHECK(text_contains(contents, "\033["));
	CHECK(text_contains(contents, "styled message"));
	CHECK(text_contains(contents, "C0300"));
	CHECK(count_occurrences(contents, "styled message") == 1);
	CHECK(contents != render_bag(bag));
}

TEST_CASE("FileSink begin flush and end are no-ops that never corrupt the file", "[FileSink]") {
	DiagnosticBag bag { nullptr };
	DiagnosticItem& first = bag.error(nullptr).with_message("before no-op message");
	DiagnosticItem& second = bag.warning(nullptr).with_message("after no-op message");

	TempFile temp { "lifecycle" };
	REQUIRE(temp.file != nullptr);

	{
		FileSink sink { temp.file, FileSink::Options { .use_styles = false } };

		sink.begin();
		sink.flush();
		sink.end();
		std::fflush(temp.file);
		CHECK(read_file(temp.path).empty());

		sink.consume(first);
		sink.flush();
		sink.end(); // TextSink::end clears the file-content cache
		sink.begin();

		sink.consume(second);
	}

	temp.close();
	std::string const contents = read_file(temp.path);

	std::string const expected = render_bag(bag);
	REQUIRE(!expected.empty());
	CHECK(contents == expected);
	CHECK(contents.find('\033') == std::string::npos);
	CHECK(text_contains(contents, "error: before no-op message"));
	CHECK(text_contains(contents, "warning: after no-op message"));
	CHECK(count_occurrences(contents, "before no-op message") == 1);
	CHECK(count_occurrences(contents, "after no-op message") == 1);
}

TEST_CASE("FileSink latches a stdio write failure through has_write_error", "[FileSink]") {
	DiagnosticBag bag { nullptr };
	bag.error(nullptr).with_message("write error message");
	std::vector<DiagnosticItem const*> const items = collect(bag);
	REQUIRE(items.size() == 1);

	TempFile temp { "write-error" };
	REQUIRE(temp.file != nullptr);
	std::fputc('x', temp.file);
	std::fflush(temp.file);
	break_underlying_fd(temp.file);

	bool write_error = false;
	bool clean_before_latch = false;
	{
		FileSink sink { temp.file }; // default Options{ .use_styles = false }
		sink.begin();
		sink.consume(*items[0]); // fmt formats into the still-valid stdio buffer; no syscall yet
		clean_before_latch = !sink.has_write_error();
		REQUIRE(std::fflush(temp.file) != 0);
		sink.consume(*items[0]); // render_to() re-checks std::ferror() and latches it here
		sink.flush();
		sink.end();
		write_error = sink.has_write_error();
	}
	CHECK(clean_before_latch);
	CHECK(write_error);

	TempFile writable { "write-ok" };
	REQUIRE(writable.file != nullptr);
	{
		FileSink sink { writable.file };
		sink.begin();
		sink.consume(*items[0]);
		std::fflush(writable.file);
		sink.flush();
		sink.end();
		CHECK_FALSE(sink.has_write_error());
	}
}
