#include "Deployment.hpp"

#include "openvic-simulation/dataloader/Dataloader.hpp"
#include "openvic-simulation/map/MapDefinition.hpp"
#include "openvic-simulation/military/MilitaryManager.hpp"
#include "openvic-simulation/military/Leader.hpp"
#include "openvic-simulation/military/LeaderTrait.hpp"
#include "openvic-simulation/military/UnitType.hpp"

using namespace OpenVic;
using namespace OpenVic::NodeTools;

UnitDeployment<unit_branch_t::LAND>::UnitDeployment(
	std::string_view new_name, RegimentType const& new_type, ProvinceDefinition const* new_home
) : name { new_name }, type { new_type }, home { new_home } {}

UnitDeployment<unit_branch_t::NAVAL>::UnitDeployment(std::string_view new_name, ShipType const& new_type)
	: name { new_name }, type { new_type } {}

template<unit_branch_t Branch>
UnitDeploymentGroup<Branch>::UnitDeploymentGroup(
	std::string_view new_name, ProvinceDefinition const& new_location, memory::vector<_Unit>&& new_units,
	std::optional<size_t> new_leader_index
) : name { new_name }, location { new_location }, units { std::move(new_units) }, leader_index { new_leader_index } {}

SphereOfInfluence::SphereOfInfluence(std::string_view new_country, fixed_point_t new_influence)
	: HasIdentifier { new_country }, influence { new_influence } {}

Deployment::Deployment(
	std::string_view new_path, memory::vector<ArmyDeployment>&& new_armies, memory::vector<NavyDeployment>&& new_navies,
	memory::vector<LeaderBase>&& new_leaders, memory::vector<SphereOfInfluence>&& new_sphere_of_influence
) : HasIdentifier { new_path }, armies { std::move(new_armies) }, navies { std::move(new_navies) },
	leaders { std::move(new_leaders) }, sphere_of_influence { std::move(new_sphere_of_influence) } {}

bool DeploymentManager::add_deployment(
	std::string_view path, memory::vector<ArmyDeployment>&& armies, memory::vector<NavyDeployment>&& navies,
	memory::vector<LeaderBase>&& leaders, memory::vector<SphereOfInfluence>&& sphere_of_influence
) {
	if (path.empty()) {
		spdlog::error_s("Attempted to load order of battle with no path! Something is very wrong!");
		return false;
	}

	return deployments.emplace_item(
		path,
		path, std::move(armies), std::move(navies), std::move(leaders), std::move(sphere_of_influence)
	);
}

bool DeploymentManager::load_oob_file(
	Dataloader const& dataloader,
	MapDefinition const& map_definition,
	MilitaryManager const& military_manager,
	std::string_view history_path,
	Deployment const*& deployment,
	bool fail_on_missing
) {
	deployment = get_deployment_by_identifier(history_path);
	if (deployment != nullptr) {
		spdlog::warn_s("Loading an already-loaded OOB file with path {}", history_path);
		return true;
	}

	if (missing_oob_files.contains(history_path)) {
		return !fail_on_missing;
	}

	static constexpr std::string_view oob_directory = "history/units/";

	const fs::path lookedup_path =
		dataloader.lookup_file(append_string_views(oob_directory, history_path), false);

	if (lookedup_path.empty()) {
		missing_oob_files.emplace(history_path);
		if (fail_on_missing) {
			spdlog::warn_s("Could not find OOB file {}!", history_path);
			return false;
		} else {
			return true;
		}
	}

	// Ensures that if ever multithreaded, only one vector is used per thread
	// Else acts like static
	thread_local memory::vector<ArmyDeployment> armies;
	// Default max vanilla armies is 15, 23 is the max I've seen in mods
	armies.reserve(8);

	thread_local memory::vector<NavyDeployment> navies;
	// Default max vanilla navies is 14, 13 is the max I've seen in mods
	navies.reserve(8);

	thread_local memory::vector<LeaderBase> leaders;
	// Default max vanilla leaders is 17, 23 is the max I've seen in mods
	leaders.reserve(8);

	memory::vector<SphereOfInfluence> sphere_of_influence;

	/* Every unknown top-level key is either a `TAG = { value level influence_value }` sphere-of-influence
	 * block or mod-specific data. Both are consumed leniently: the block is recorded when it parses, and
	 * nothing is ever allowed to fail the OOB load here (the old code silently accepted all of them). */
	const auto sphere_of_influence_callback = [&sphere_of_influence](
		std::string_view country, ast::NodeCPtr node
	) -> bool {
		fixed_point_t influence_value = 0;
		fixed_point_t unused_value = 0;
		fixed_point_t unused_level = 0;
		expect_dictionary_keys_and_default(
			key_value_success_callback,
			"influence_value", ZERO_OR_ONE, expect_fixed_point(assign_variable_callback(influence_value)),
			"value", ZERO_OR_ONE, expect_fixed_point(assign_variable_callback(unused_value)),
			"level", ZERO_OR_ONE, expect_fixed_point(assign_variable_callback(unused_level))
		)(node);
		sphere_of_influence.emplace_back(country, influence_value);
		return true;
	};

	size_t general_count = 0, admiral_count = 0;

	using enum unit_branch_t;

	const auto leader_callback = [&map_definition, &military_manager, &general_count, &admiral_count](ast::NodeCPtr node) -> bool {
		std::string_view leader_name {};
		unit_branch_t leader_branch = INVALID_BRANCH;
		Date leader_date {};
		LeaderTrait const* leader_personality = nullptr;
		LeaderTrait const* leader_background = nullptr;
		fixed_point_t leader_prestige = 0;
		std::string_view picture {};

		constexpr bool allow_empty = false;
		constexpr bool do_warn = true;
		bool ret = expect_dictionary_keys(
			"name", ONE_EXACTLY, expect_identifier_or_string(assign_variable_callback(leader_name)),
			"date", ONE_EXACTLY, expect_date_identifier_or_string(assign_variable_callback(leader_date)),
			"type", ONE_EXACTLY, UnitTypeManager::expect_branch_identifier(assign_variable_callback(leader_branch)),
			"personality", ONE_EXACTLY, military_manager.get_leader_trait_manager()
				.expect_leader_trait_identifier_or_string(assign_variable_callback_pointer(leader_personality), allow_empty, do_warn),
			"background", ONE_EXACTLY, military_manager.get_leader_trait_manager()
				.expect_leader_trait_identifier_or_string(assign_variable_callback_pointer(leader_background), allow_empty, do_warn),
			"prestige", ZERO_OR_ONE, expect_fixed_point(assign_variable_callback(leader_prestige)),
			"picture", ZERO_OR_ONE, expect_identifier_or_string(assign_variable_callback(picture))
		)(node);

		if (leader_name.empty()) {
			spdlog::error_s("Leader has a missing or empty name!");
			ret = false;
		}

		// Default cases for leader personality and background match vic2 behaviour of ignoring invalid traits.
		if (leader_personality != nullptr && !leader_personality->is_personality_trait()) {
			spdlog::warn_s(
				"Leader {} has personality \"{}\" which is not a personality trait!",
				leader_name, *leader_personality
			);
			leader_personality = nullptr;
		}
		if (leader_background != nullptr && !leader_background->is_background_trait()) {
			spdlog::warn_s(
				"Leader {} has background \"{}\" which is not a background trait!",
				leader_name, *leader_background
			);
			leader_background = nullptr;
		}

		switch (leader_branch) {
		case LAND:
			++general_count;
			break;
		case NAVAL:
			++admiral_count;
			break;
		default:
			spdlog::error_s("Invalid branch {} for leader {}", static_cast<uint64_t>(leader_branch), leader_name);
			return false;
		}

		leaders.emplace_back(
			leader_name, leader_branch, leader_date, leader_personality, leader_background, leader_prestige, picture
		);

		return ret;
	};

	bool ret = expect_dictionary_keys_and_default(
		sphere_of_influence_callback,
		"leader", ZERO_OR_MORE, leader_callback,
		"army", ZERO_OR_MORE, [&general_count, &map_definition, &military_manager, &leader_callback](ast::NodeCPtr node) -> bool {
			std::string_view army_name {};
			ProvinceDefinition const* army_location = nullptr;
			memory::vector<RegimentDeployment> army_regiments {};

			const size_t starting_general_count = general_count;

			if(!expect_dictionary_keys(
				"name", ONE_EXACTLY, expect_string(assign_variable_callback(army_name)),
				"location", ONE_EXACTLY, map_definition.expect_province_definition_identifier(
					assign_variable_callback_pointer(army_location)
				),
				"regiment", ONE_OR_MORE, [&map_definition, &military_manager, &army_regiments](ast::NodeCPtr node) -> bool {
					std::string_view regiment_name {};
					RegimentType const* regiment_type = nullptr;
					ProvinceDefinition const* regiment_home = nullptr;

					const bool ret = expect_dictionary_keys(
						"name", ONE_EXACTLY, expect_string(assign_variable_callback(regiment_name)),
						"type", ONE_EXACTLY, military_manager.get_unit_type_manager()
							.expect_regiment_type_identifier(assign_variable_callback_pointer(regiment_type)),
						"home", ZERO_OR_ONE, map_definition
							.expect_province_definition_identifier(assign_variable_callback_pointer(regiment_home))
					)(node);

					if (regiment_home == nullptr) {
						spdlog::warn_s("RegimentDeployment {} has no home province!", regiment_name);
					}

					if (regiment_type == nullptr) {
						spdlog::error_s("RegimentDeployment {} has no type!", regiment_name);
						return false;
					}

					army_regiments.emplace_back(regiment_name, *regiment_type, regiment_home);

					return ret;
				},
				"leader", ZERO_OR_ONE, leader_callback
			)(node)) {
				return false;
			}

			for (RegimentDeployment& regiment_deployment : army_regiments) {
				if (regiment_deployment.get_home() == nullptr) {
					regiment_deployment.set_home(army_location);
				}
			}

			armies.emplace_back(
				army_name,
				*army_location,
				std::move(army_regiments),
				starting_general_count < general_count
					? std::optional { general_count - 1 }
					: std::nullopt
			);

			return true;
		},
		"navy", ZERO_OR_MORE, [&admiral_count, &map_definition, &military_manager, &leader_callback](ast::NodeCPtr node) -> bool {
			std::string_view navy_name {};
			ProvinceDefinition const* navy_location = nullptr;
			memory::vector<ShipDeployment> navy_ships {};

			const size_t starting_admiral_count = admiral_count;

			if(!expect_dictionary_keys(
				"name", ONE_EXACTLY, expect_string(assign_variable_callback(navy_name)),
				"location", ONE_EXACTLY, map_definition.expect_province_definition_identifier(
					assign_variable_callback_pointer(navy_location)
				),
				"ship", ONE_OR_MORE, [&military_manager, &navy_ships](ast::NodeCPtr node) -> bool {
					std::string_view ship_name {};
					ShipType const* ship_type = nullptr;

					const bool ret = expect_dictionary_keys(
						"name", ONE_EXACTLY, expect_string(assign_variable_callback(ship_name)),
						"type", ONE_EXACTLY, military_manager.get_unit_type_manager()
							.expect_ship_type_identifier(assign_variable_callback_pointer(ship_type))
					)(node);

					if (ship_type == nullptr) {
						spdlog::error_s("ShipDeployment {} has no type!", ship_name);
						return false;
					}

					navy_ships.emplace_back(ship_name, *ship_type);

					return ret;
				},
				"leader", ZERO_OR_ONE, leader_callback
			)(node)) {
				return false;
			}

			navies.emplace_back(
				navy_name,
				*navy_location,
				std::move(navy_ships),
				starting_admiral_count < admiral_count
					? std::optional { admiral_count - 1 }
					: std::nullopt
			);

			return true;
		}
	)(Dataloader::parse_defines(lookedup_path).get_file_node());

	if (general_count + admiral_count != leaders.size()) {
		spdlog::error_s(
			"Mismatch in sum (#{}) of general (#{}) and admiral (#{}) counts when compared to loaded leader count (#{}) for OOB file {}",
			general_count + admiral_count,
			general_count,
			admiral_count,
			leaders.size(),
			history_path
		);
		return false;
	}

	if (add_deployment(
			history_path, std::move(armies), std::move(navies), std::move(leaders), std::move(sphere_of_influence)
		)) {
		deployment = &get_back_deployment();
	} else {
		ret = false;
	}

	return ret;
}

size_t DeploymentManager::get_missing_oob_file_count() const {
	return missing_oob_files.size();
}
