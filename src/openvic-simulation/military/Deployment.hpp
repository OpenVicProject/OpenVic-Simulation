#pragma once

#include <functional>
#include <optional>
#include <string_view>

#include "openvic-simulation/core/memory/Vector.hpp"
#include "openvic-simulation/core/object/FixedPoint.hpp"
#include "openvic-simulation/military/Leader.hpp"
#include "openvic-simulation/military/UnitBranchedGetterMacro.hpp"
#include "openvic-simulation/types/HasIdentifier.hpp"
#include "openvic-simulation/types/IdentifierRegistry.hpp"
#include "openvic-simulation/types/UnitBranchType.hpp"
#include "openvic-simulation/utility/Getters.hpp"

namespace OpenVic {
	class Dataloader;
	struct MapDefinition;
	struct MilitaryManager;
	struct ProvinceDefinition;

	template<unit_branch_t>
	struct UnitDeployment;

	template<>
	struct UnitDeployment<unit_branch_t::LAND> {
		friend struct DeploymentManager;

	private:
		memory::string PROPERTY(name);
		ProvinceDefinition const* PROPERTY_RW(home);

	public:
		RegimentType const& type;

		UnitDeployment(std::string_view new_name, RegimentType const& new_type, ProvinceDefinition const* new_home);
		UnitDeployment(UnitDeployment&&) = default;
	};

	using RegimentDeployment = UnitDeployment<unit_branch_t::LAND>;

	template<>
	struct UnitDeployment<unit_branch_t::NAVAL> {
		friend struct DeploymentManager;

	private:
		memory::string PROPERTY(name);

	public:
		ShipType const& type;

		UnitDeployment(std::string_view new_name, ShipType const& new_type);
		UnitDeployment(UnitDeployment&&) = default;
	};

	using ShipDeployment = UnitDeployment<unit_branch_t::NAVAL>;

	template<unit_branch_t Branch>
	struct UnitDeploymentGroup {
		friend struct DeploymentManager;

		using _Unit = UnitDeployment<Branch>;

	private:
		memory::string PROPERTY(name);
		std::reference_wrapper<const ProvinceDefinition> PROPERTY(location);
		memory::vector<_Unit> SPAN_PROPERTY(units);
		std::optional<size_t> PROPERTY(leader_index);

	public:
		UnitDeploymentGroup(
			std::string_view new_name, ProvinceDefinition const& new_location, memory::vector<_Unit>&& new_units,
			std::optional<size_t> new_leader_index
		);
		UnitDeploymentGroup(UnitDeploymentGroup&&) = default;
	};

	using ArmyDeployment = UnitDeploymentGroup<unit_branch_t::LAND>;
	using NavyDeployment = UnitDeploymentGroup<unit_branch_t::NAVAL>;

	/* A `TAG = { value level influence_value }` block in history/units/*.txt: how much sphere-of-influence
	 * influence the OOB's owner starts with over `country`. `value`/`level` are legacy UI data the
	 * simulation has no use for, so only the influence is kept. Applying it needs the sphere model (no
	 * sphere membership rules yet), so it is loaded and exposed but not consumed. */
	struct SphereOfInfluence : HasIdentifier {
	private:
		fixed_point_t PROPERTY(influence);

	public:
		SphereOfInfluence(std::string_view new_country, fixed_point_t new_influence);
		SphereOfInfluence(SphereOfInfluence&&) = default;
	};

	struct Deployment : HasIdentifier {
	private:
		memory::vector<ArmyDeployment> SPAN_PROPERTY(armies);
		memory::vector<NavyDeployment> SPAN_PROPERTY(navies);
		memory::vector<LeaderBase> SPAN_PROPERTY(leaders);
		memory::vector<SphereOfInfluence> SPAN_PROPERTY(sphere_of_influence);

	public:
		Deployment(
			std::string_view new_path,
			memory::vector<ArmyDeployment>&& new_armies,
			memory::vector<NavyDeployment>&& new_navies,
			memory::vector<LeaderBase>&& new_leaders,
			memory::vector<SphereOfInfluence>&& new_sphere_of_influence
		);
		Deployment(Deployment&&) = default;

		OV_UNIT_BRANCHED_GETTER_CONST(get_unit_deployment_groups, armies, navies);
	};

	struct DeploymentManager {
	private:
		IdentifierRegistry<Deployment> IDENTIFIER_REGISTRY(deployment);
		string_set_t missing_oob_files;

	public:
		bool add_deployment(
			std::string_view path,
			memory::vector<ArmyDeployment>&& armies,
			memory::vector<NavyDeployment>&& navies,
			memory::vector<LeaderBase>&& leaders,
			memory::vector<SphereOfInfluence>&& sphere_of_influence
		);

		bool load_oob_file(
			Dataloader const& dataloader,
			MapDefinition const& map_definition,
			MilitaryManager const& military_manager,
			std::string_view history_path,
			Deployment const*& deployment,
			bool fail_on_missing
		);

		size_t get_missing_oob_file_count() const;
	};
}
