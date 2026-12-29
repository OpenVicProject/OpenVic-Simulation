#pragma once

#include "openvic-simulation/scripts/ConditionalWeight.hpp"
#include "openvic-simulation/scripts/EffectScript.hpp"
#include "openvic-simulation/types/IdentifierRegistry.hpp"

namespace OpenVic {
	struct DecisionManager;
	struct ScriptEvaluationContext;
	struct ScriptExecutionContext;

	/* Runtime availability, AI weighting and execution for a decision. `potential` gates visibility,
	 * `allow` gates whether it can be taken, `ai_will_do` weighs the AI's interest and the effect is
	 * applied on execution. */
	struct Decision : HasIdentifier {
		friend struct DecisionManager;

	private:
		/* Path of the decisions .txt this decision was loaded from, relative to the dataloader root
		 * (e.g. "decisions/France.txt"). Used to group generated debug scripts by source file. */
		memory::string PROPERTY(source_file);
		memory::string PROPERTY(news_title);
		memory::string PROPERTY(news_desc_long);
		memory::string PROPERTY(news_desc_medium);
		memory::string PROPERTY(news_desc_short);
		memory::string PROPERTY(picture);
		ConditionScript PROPERTY(potential);
		ConditionScript PROPERTY(allow);
		ConditionalWeightFactorMul PROPERTY(ai_will_do);
		EffectScript PROPERTY(effect);

		bool parse_scripts(DefinitionManager const& definition_manager);

	public:
		const bool has_alert;
		const bool is_news;

		Decision(
			std::string_view new_identifier, bool new_alert, bool new_news, std::string_view new_news_title,
			std::string_view new_news_desc_long, std::string_view new_news_desc_medium, std::string_view new_news_desc_short,
			std::string_view new_picture, ConditionScript&& new_potential, ConditionScript&& new_allow,
			ConditionalWeightFactorMul&& new_ai_will_do, EffectScript&& new_effect,
			std::string_view new_source_file = {}
		);
		Decision(Decision&&) = default;

		/* False when the decision is not visible / not takeable for the given scope. */
		[[nodiscard]] bool is_potential_satisfied(ScriptEvaluationContext const& context) const;
		[[nodiscard]] bool is_allowed(ScriptEvaluationContext const& context) const;
		/* AI interest weight for the given scope (base factor with conditional modifiers). */
		[[nodiscard]] fixed_point_t evaluate_ai_will_do(ScriptEvaluationContext const& context) const;
		/* Applies the decision's effect. */
		bool execute(ScriptExecutionContext& context) const;
	};

	struct DecisionManager {
	private:
		IdentifierRegistry<Decision> IDENTIFIER_REGISTRY(decision);

	public:
		bool add_decision(
			std::string_view identifier, bool alert, bool news, std::string_view news_title, std::string_view news_desc_long,
			std::string_view news_desc_medium, std::string_view news_desc_short, std::string_view picture,
			ConditionScript&& potential, ConditionScript&& allow, ConditionalWeightFactorMul&& ai_will_do,
			EffectScript&& effect, std::string_view source_file = {}
		);

		bool load_decision_file(ast::NodeCPtr root, std::string_view source_file = {});

		bool parse_scripts(DefinitionManager const& definition_manager);
	};
}
