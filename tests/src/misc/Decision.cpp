#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/misc/Decision.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* decisions/*.txt declares political decisions under a `political_decisions` block; potential,
 * allow and effect are condition/effect syntax trees stored for the scripting layer. */
TEST_CASE("decisions files load political decisions", "[decisions.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "decisions" / "decisions.txt";

	DecisionManager decision_manager {};
	REQUIRE(decision_manager.load_decision_file(Dataloader::parse_defines(fixture_path).get_file_node()));

	const Decision* decision = decision_manager.get_decision_by_identifier("test_decision");
	REQUIRE(decision != nullptr);
	CHECK(decision->get_picture() == "test_picture");
}
