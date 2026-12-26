#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/misc/SongChance.hpp"

#include <filesystem>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

/* music/songs.txt (when a mod ships one) declares every song once with a conditional-weight
 * chance; the loader rejects an empty list, so the fixture carries one song. */
TEST_CASE("songs.txt loads song chances", "[songs.txt]") {
	const std::filesystem::path fixture_path =
		std::filesystem::path { OPENVIC_TEST_FIXTURE_DIR } / "songs" / "songs.txt";

	SongChanceManager song_chance_manager {};
	REQUIRE(song_chance_manager.load_songs_file(Dataloader::parse_defines(fixture_path).get_file_node()));

	const SongChance* song_chance = song_chance_manager.get_song_chance_by_identifier("0");
	REQUIRE(song_chance != nullptr);
	CHECK(song_chance->get_file_name() == "fixture_song");
	CHECK(song_chance->get_chance().get_base() == fixed_point_t { 1 });
}
