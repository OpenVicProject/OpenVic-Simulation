#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/history/Bookmark.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* common/bookmarks.txt declares start bookmarks: name/desc/date and a camera position. The
 * camera Y coordinate is flipped against the map height, so a map height of 300 turns a
 * file value of 200 into 100. */
TEST_CASE("bookmarks.txt loads bookmark entries", "[bookmarks.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "bookmarks" / "bookmarks.txt";

	BookmarkManager bookmark_manager {};
	REQUIRE(bookmark_manager.load_bookmark_file(
		fixed_point_t { 300 }, Dataloader::parse_defines(fixture_path).get_file_node()
	));

	const Bookmark* bookmark = bookmark_manager.get_bookmark_by_identifier("0");
	REQUIRE(bookmark != nullptr);
	CHECK(bookmark->get_name() == "Test Bookmark");
	CHECK(bookmark->get_description() == "A fixture bookmark");
	CHECK(bookmark->date == Date { 1836, 1, 1 });
	CHECK(bookmark->initial_camera_position.x == fixed_point_t { 100 });
	CHECK(bookmark->initial_camera_position.y == fixed_point_t { 100 });
	CHECK(bookmark_manager.get_last_bookmark_date() == Date { 1836, 1, 1 });
}
