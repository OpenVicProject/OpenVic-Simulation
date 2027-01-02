#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/misc/Event.hpp"
#include "openvic-simulation/politics/PoliticsManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/on_actions.txt maps an on_action hook to weighted event identifiers; the referenced
 * events must already be registered, so the fixture loads an event file first. */
TEST_CASE("on_actions.txt loads weighted event hooks", "[on_actions.txt]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "on_actions";

	IssueManager issue_manager {};
	EventManager event_manager {};
	REQUIRE(event_manager.load_event_file(
		issue_manager, Dataloader::parse_defines(fixture_root / "events.txt").get_file_node()
	));
	REQUIRE(event_manager.get_event_by_identifier("test.1") != nullptr);
	REQUIRE(event_manager.load_on_action_file(
		Dataloader::parse_defines(fixture_root / "on_actions.txt").get_file_node()
	));

	const OnAction* on_action = event_manager.get_on_action_by_identifier("on_test_action");
	REQUIRE(on_action != nullptr);
	CHECK(on_action->get_weighted_events().size() == 1);
}
