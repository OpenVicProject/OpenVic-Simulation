#include "openvic-simulation/dataloader/Dataloader.hpp"

#include <filesystem>
#include <map>
#include <string>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* localisation/*.csv files are keyed by a localisation key with one column per locale; the
 * Dataloader hands every non-empty cell to the callback with its locale index. */
TEST_CASE("localisation CSV files reach the callback per locale", "[localisation.csv]") {
	const std::filesystem::path fixture_root =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "localisation";

	Dataloader dataloader {};
	REQUIRE(dataloader.set_roots(Dataloader::path_vector_t { fixture_root }, {}));

	std::map<std::string, std::string> entries;
	REQUIRE(dataloader.load_localisation_files(
		[&entries](std::string_view key, Dataloader::locale_t, std::string_view value) -> bool {
			entries.emplace(key, value);
			return true;
		}
	));

	REQUIRE(entries.contains("TEST_KEY"));
	CHECK(entries.at("TEST_KEY") == "Test Value");
}
