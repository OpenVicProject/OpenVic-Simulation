#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticRenderer.hpp"

#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticBag.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticLevel.hpp"
#include "openvic-simulation/definition/dataloader/diagnostic/DiagnosticSink.hpp"

#include "../TestHelpers.hpp"
#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_misc.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::dataloader;
using namespace OpenVic::dataloader::test;

TEST_CASE("render emits the documented sink call sequence to every sink", "[DiagnosticRenderer]") {
	SECTION("a single item fans out as consume-only to every sink") {
		DiagnosticBag bag { nullptr };
		DiagnosticItem& item = bag.error(nullptr).with_code(0xC0DE0u).with_message("solo item");

		DiagnosticRenderer renderer;
		AccumulatingMockSink& first = add_mock_sink(renderer);
		AccumulatingMockSink& second = add_mock_sink(renderer);

		renderer.render(item);

		CHECK(first.calls == std::vector<std::string> { "consume" });
		CHECK(second.calls == std::vector<std::string> { "consume" });

		REQUIRE(first.records.size() == 1);
		CHECK(first.records[0].message == "solo item");
		CHECK(first.records[0].code == 0xC0DE0u);
		CHECK(first.records[0].level == DiagnosticLevel::ERROR);
		CHECK(first.records[0].primary);
		CHECK(second.records.size() == 1);
		CHECK(second.records[0].message == "solo item");
		CHECK(second.records[0].code == 0xC0DE0u);
	}

	SECTION("a bag fans out as begin, one consume per item, end, flush") {
		DiagnosticBag bag { nullptr };
		DiagnosticItem& primary = bag.error(nullptr).with_code(0xC0300u).with_message("first");
		bag.warning(nullptr).with_message("second");
		primary.hint().with_message("related hint");
		bag.info(nullptr).with_message("third");

		DiagnosticRenderer renderer;
		AccumulatingMockSink& sink = add_mock_sink(renderer);

		renderer.render(bag);

		CHECK(sink.calls == std::vector<std::string> { "begin", "consume", "consume", "consume", "consume", "end", "flush" });

		REQUIRE(sink.records.size() == 4);
		CHECK(sink.records[0].message == "first");
		CHECK(sink.records[0].code == 0xC0300u);
		CHECK(sink.records[0].level == DiagnosticLevel::ERROR);
		CHECK(sink.records[0].primary);
		CHECK(sink.records[0].related_count == 1);
		CHECK(sink.records[1].message == "second");
		CHECK(sink.records[1].level == DiagnosticLevel::WARN);
		CHECK(sink.records[2].message == "related hint");
		CHECK(sink.records[2].level == DiagnosticLevel::HINT);
		CHECK_FALSE(sink.records[2].primary);
		CHECK(sink.records[3].message == "third");
		CHECK(sink.records[3].level == DiagnosticLevel::INFO);
	}

	SECTION("an empty bag fans out as begin, end, flush with zero consumes") {
		DiagnosticBag bag { nullptr };

		DiagnosticRenderer renderer;
		AccumulatingMockSink& sink = add_mock_sink(renderer);

		renderer.render(bag);

		CHECK(sink.calls == std::vector<std::string> { "begin", "end", "flush" });
		CHECK(sink.records.empty());
	}

	SECTION("consecutive renders re-emit two independent full batches") {
		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_message("one");
		bag.warning(nullptr).with_message("two");

		DiagnosticRenderer renderer;
		AccumulatingMockSink& sink = add_mock_sink(renderer);

		renderer.render(bag);
		renderer.render(bag);

		CHECK(
			sink.calls ==
			std::vector<std::string> {
				"begin",
				"consume",
				"consume",
				"end",
				"flush",
				"begin",
				"consume",
				"consume",
				"end",
				"flush",
			}
		);

		REQUIRE(sink.records.size() == 4);
		CHECK(sink.records[0].message == "one");
		CHECK(sink.records[1].message == "two");
		CHECK(sink.records[2].message == "one");
		CHECK(sink.records[3].message == "two");
	}
}

TEST_CASE("emplace_sink append_sink and make add owned sinks and return typed pointers", "[DiagnosticRenderer]") {
	SECTION("emplace_sink and append_sink coexist in insertion order and both fan out") {
		DiagnosticRenderer renderer;
		AccumulatingMockSink* emplaced = renderer.emplace_sink<AccumulatingMockSink>();
		DiagnosticSink* appended = renderer.append_sink(memory::make_unique<AccumulatingMockSink>());

		REQUIRE(renderer.get_sinks().size() == 2);
		CHECK(renderer.get_sinks()[0].get() == emplaced);
		CHECK(renderer.get_sinks()[1].get() == appended);

		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_message("fanned out");
		renderer.render(bag);

		CHECK(emplaced->records.size() == 1);
		CHECK(emplaced->records[0].message == "fanned out");
		auto* appended_mock = static_cast<AccumulatingMockSink*>(appended);
		CHECK(appended_mock->records.size() == 1);
		CHECK(appended_mock->records[0].message == "fanned out");
	}

	SECTION("make<T> constructs a renderer preloaded with one sink of T") {
		DiagnosticRenderer renderer = DiagnosticRenderer::make<AccumulatingMockSink>();
		REQUIRE(renderer.get_sinks().size() == 1);

		DiagnosticBag bag { nullptr };
		bag.warning(nullptr).with_message("via make");
		renderer.render(bag);

		auto* sink = static_cast<AccumulatingMockSink*>(renderer.get_sinks()[0].get());
		REQUIRE(sink->records.size() == 1);
		CHECK(sink->records[0].message == "via make");
		CHECK(sink->records[0].level == DiagnosticLevel::WARN);
		CHECK(sink->calls == std::vector<std::string> { "begin", "consume", "end", "flush" });
	}
}

TEST_CASE("erase_sink and clear_sinks remove sinks from the collection", "[DiagnosticRenderer]") {
	SECTION("erase_sink removes one sink and returns an iterator to the next survivor") {
		DiagnosticRenderer renderer;
		renderer.emplace_sink<AccumulatingMockSink>();
		AccumulatingMockSink* second = renderer.emplace_sink<AccumulatingMockSink>();
		REQUIRE(renderer.get_sinks().size() == 2);

		DiagnosticRenderer::sink_vector::const_iterator it = renderer.erase_sink(renderer.get_sinks().begin());
		CHECK(renderer.get_sinks().size() == 1);
		REQUIRE(it != renderer.get_sinks().end());
		CHECK(it->get() == second);

		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_message("x");
		renderer.render(bag);

		REQUIRE(second->records.size() == 1);
		CHECK(second->records[0].message == "x");
		CHECK(second->calls == std::vector<std::string> { "begin", "consume", "end", "flush" });

		renderer.erase_sink(renderer.get_sinks().begin());
		CHECK(renderer.get_sinks().empty());
	}

	SECTION("clear_sinks empties the list and stops all fan-out") {
		DiagnosticRenderer renderer;
		renderer.emplace_sink<AccumulatingMockSink>();
		renderer.emplace_sink<AccumulatingMockSink>();

		renderer.clear_sinks();
		CHECK(renderer.get_sinks().empty());

		DiagnosticBag bag { nullptr };
		bag.error(nullptr).with_message("dropped");
		renderer.render(bag);
		renderer.flush();

		CHECK(renderer.get_sinks().empty());
	}
}

TEST_CASE("flush propagates to every sink", "[DiagnosticRenderer]") {
	DiagnosticRenderer renderer;
	AccumulatingMockSink* first = renderer.emplace_sink<AccumulatingMockSink>();
	AccumulatingMockSink* second = renderer.emplace_sink<AccumulatingMockSink>();

	renderer.flush();

	CHECK(first->calls == std::vector<std::string> { "flush" });
	CHECK(second->calls == std::vector<std::string> { "flush" });
}
