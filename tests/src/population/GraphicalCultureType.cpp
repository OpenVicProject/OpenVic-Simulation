#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/population/Culture.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/graphicalculturetype.txt is a bare list of graphical culture identifiers; the last
 * identifier becomes the default graphical culture type. */
TEST_CASE("graphicalculturetype.txt loads the identifier list", "[graphicalculturetype.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "graphical_cultures" / "graphicalculturetype.txt";

	CultureManager culture_manager {};
	REQUIRE(culture_manager.load_graphical_culture_type_file(Dataloader::parse_defines(fixture_path).get_file_node()));

	CHECK(culture_manager.get_graphical_culture_type_count() == 2);
	CHECK(culture_manager.get_graphical_culture_type_by_identifier("anglosaxon") != nullptr);
	REQUIRE(culture_manager.get_default_graphical_culture_type() != nullptr);
	CHECK(culture_manager.get_default_graphical_culture_type()->get_identifier() == "french");
}
