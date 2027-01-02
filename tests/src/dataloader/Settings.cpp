#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/dataloader/NodeTools.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;
using namespace OpenVic::NodeTools;

/* settings.txt is accepted as an exception in reports/dataload_exceptions.json: its content is
 * presentation configuration (graphics, audio, language, last server) owned by the Godot layer,
 * so no simulation loader may consume it. This pins that the generic parser still accepts the
 * file format and that its keys are reachable without registering any simulation state. */
TEST_CASE("settings.txt is parsed by the generic parser but not consumed by the simulation", "[settings.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "settings" / "settings.txt";

	// Keep the parser alive: the file node points into its AST.
	auto parser = Dataloader::parse_defines(fixture_path);
	ast::NodeCPtr root = parser.get_file_node();
	REQUIRE(root != nullptr);
	CHECK(expect_dictionary_keys(
		"gui", ONE_EXACTLY, expect_dictionary_keys(
			"language", ONE_EXACTLY, success_callback,
			"autosave", ONE_EXACTLY, success_callback
		),
		"gamma", ONE_EXACTLY, success_callback,
		"anisotropic_filtering", ONE_EXACTLY, success_callback
	)(root));
}
