#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/modifier/ModifierManager.hpp"
#include "openvic-simulation/politics/IssueManager.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/issues.txt has a two-pass layout: `party_issues` declares the party policy groups and
 * options, and every other root key is a reform type whose groups hold the reforms (reform
 * options accept base-country modifier effects plus allow/rules/on_execute keys). */
TEST_CASE("issues.txt loads party policies and reforms", "[issues.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "politics" / "issues.txt";

	ModifierManager modifier_manager {};
	REQUIRE(modifier_manager.setup_modifier_effects());

	IssueManager issue_manager {};
	auto parser = Dataloader::parse_defines(fixture_path);
	REQUIRE(issue_manager.load_issues_file(modifier_manager, parser.get_file_node()));

	const IssueManager& issues = issue_manager;
	CHECK(issues.get_party_policy_group_by_identifier("trade_policy") != nullptr);
	CHECK(issues.get_party_policy_by_identifier("protectionism") != nullptr);
	CHECK(issues.get_party_policy_by_identifier("free_trade") != nullptr);
	CHECK(issues.get_reform_group_by_identifier("test_reform_group") != nullptr);
	CHECK(issues.get_reform_by_identifier("test_reform") != nullptr);
}
