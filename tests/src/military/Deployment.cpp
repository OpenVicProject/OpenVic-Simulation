#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/military/Deployment.hpp"

#include <filesystem>
#include <string_view>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* history/units/*.txt starts with `TAG = { value level influence_value }` sphere-of-influence blocks.
 * They used to fall through the OOB parser's default callback and be dropped; the influence value is
 * now parsed and exposed on the deployment (applying it waits on the sphere model). */
TEST_CASE("OOB sphere-of-influence blocks are loaded", "[Deployment]") {
	Dataloader dataloader {};
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "oob";
	REQUIRE(dataloader.set_roots(Dataloader::path_vector_t { fixture_root }, {}));

	DefinitionManager definition_manager {};
	DeploymentManager deployment_manager {};

	Deployment const* deployment = nullptr;
	REQUIRE(deployment_manager.load_oob_file(
		dataloader, definition_manager.get_map_definition(), definition_manager.get_military_manager(), "soi_oob.txt",
		deployment, true
	));
	REQUIRE(deployment != nullptr);

	const auto sphere_of_influence = deployment->get_sphere_of_influence();
	REQUIRE(sphere_of_influence.size() == 1);
	CHECK(sphere_of_influence[0].get_identifier() == "BAD");
	CHECK(sphere_of_influence[0].get_influence() == fixed_point_t { 25 });
}
