#pragma once

#include "openvic-simulation/scripts/Effect.hpp"
#include "openvic-simulation/scripts/Script.hpp"

namespace OpenVic {
	struct DefinitionManager;

	struct EffectScript final : Script<DefinitionManager const&> {
	private:
		scope_type_t PROPERTY(scope);
		memory::vector<EffectNode> PROPERTY_REF(effect_root);

	protected:
		bool _parse_script(std::span<const ast::NodeCPtr> nodes, DefinitionManager const& definition_manager) override;

	public:
		EffectScript(scope_type_t new_scope = scope_type_t::COUNTRY);
		bool execute(ScriptExecutionContext& context) const;
	};
}
