#include "openvic-simulation/scripts/ConditionScript.hpp"
#include "openvic-simulation/scripts/EffectScript.hpp"
#include "openvic-simulation/scripts/ScriptCodeGenerator.hpp"
#include "openvic-simulation/scripts/ScriptEvaluationContext.hpp"

#ifdef OPENVIC_SCRIPTING_QUICKJS
#include "openvic-simulation/scripts/ScriptEngine.hpp"
#include "openvic-simulation/scripts/ScriptExecutionContext.hpp"
#endif

#include <cstdlib>
#include <filesystem>
#include <algorithm>
#include <map>
#include <string>
#include <string_view>

#include <spdlog/sinks/callback_sink.h>
#include <spdlog/spdlog.h>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <dryad/node.hpp>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

#include "openvic-simulation/GameManager.hpp"
#include "openvic-simulation/InstanceManager.hpp"
#include "openvic-simulation/map/LifeRating.hpp"
#include "openvic-simulation/map/ProvinceInstance.hpp"
#include "openvic-simulation/map/Crime.hpp"
#include "openvic-simulation/misc/Decision.hpp"
#include "openvic-simulation/military/Wargoal.hpp"
#include "openvic-simulation/modifier/Modifier.hpp"
#include "openvic-simulation/politics/Ideology.hpp"
#include "openvic-simulation/politics/Reform.hpp"
#include "openvic-simulation/population/Pop.hpp"
#include "openvic-simulation/population/PopType.hpp"

using namespace OpenVic;

namespace {
	ast::NodeCPtr corpus_body(ovdl::v2script::Parser& parser) {
		const ast::FileTree* file_tree = parser.get_file_node();
		if (file_tree == nullptr) {
			return nullptr;
		}
		ast::NodeCPtr result = nullptr;
		for (ast::Statement const* statement : file_tree->statements()) {
			dryad::visit_node(
				statement,
				[&result](ast::AssignStatement const* assign) {
					result = assign->right();
				},
				[](ast::ValueStatement const*) {}
			);
		}
		return result;
	}
}

/* Integration fixture gated on a real Victoria II install. Validates the script stack against loaded
 * game state: decision potential triggers are evaluated natively, and (when the QuickJS engine is
 * built) the generated JS must agree with the native result for every country/decision sample. */
TEST_CASE("Loaded Vic2 corpus: native and JS trigger parity", "[StageX]") {
	const char* const vic2_directory = std::getenv("VIC2_DIR");
	if (vic2_directory == nullptr || *vic2_directory == '\0') {
		spdlog::info("VIC2_DIR not set; skipping the corpus integration fixture");
		return;
	}

	GameManager game_manager { []() {}, nullptr, nullptr };

	/* Corpus sweep: collect effect keywords the parser did not recognise while loading the install. */
	std::map<std::string, size_t, std::less<>> unknown_effects;
	/* ... and effect bodies that violate a declared parameter schema. */
	std::map<std::string, size_t, std::less<>> schema_violations;
	auto sweep_sink = std::make_shared<spdlog::sinks::callback_sink_st>(
		[&unknown_effects, &schema_violations](spdlog::details::log_msg const& msg) {
			const std::string_view text { msg.payload.data(), msg.payload.size() };
			if (
				text.starts_with("Effect ") && (text.find(" does not take parameter ") != std::string_view::npos
					|| text.find(" has the wrong value type") != std::string_view::npos
					|| text.find(" is missing required parameter ") != std::string_view::npos)
			) {
				schema_violations[std::string { text }] += 1;
				return;
			}
			static constexpr std::string_view markers[] = { "Unknown effect ", "Unknown effect" };
			for (std::string_view const marker : markers) {
				if (text.size() > marker.size() && text.substr(0, marker.size()) == marker) {
					const size_t start = marker.size();
					const size_t end = text.find(' ', start);
					const std::string_view key = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
					/* Dynamic scope keys are not effect keywords: province ids (digits) and country
					 * tags (short all-caps). */
					const bool all_digits = !key.empty() && std::all_of(key.begin(), key.end(), [](char c) {
						return c >= '0' && c <= '9';
					});
					const bool uppercase_tag = key.size() <= 4 && std::all_of(key.begin(), key.end(), [](char c) {
						return c >= 'A' && c <= 'Z';
					});
					if (!all_digits && !uppercase_tag) {
						unknown_effects[std::string { key }] += 1;
					}
					return;
				}
			}
		}
	);
	spdlog::default_logger()->sinks().push_back(sweep_sink);

	REQUIRE(game_manager.set_base_path(Dataloader::path_vector_t { std::filesystem::path { vic2_directory } }));
	REQUIRE(game_manager.load_definitions(
		[](std::string_view, Dataloader::locale_t, std::string_view) -> bool {
			return true;
		}
	));

	DefinitionManager const& definition_manager = game_manager.get_definition_manager();
	spdlog::info("Corpus sweep: {} distinct unknown effect keys", unknown_effects.size());
	for (std::pair<std::string const, size_t> const& entry : unknown_effects) {
		spdlog::info("  unknown effect {} x{}", entry.first, entry.second);
	}
#ifdef OPENVIC_SCRIPTING_QUICKJS
	/* Real-corpus check for the JS frontend: every loaded decision/event must generate valid JS, grouped
	 * into one script per source .txt and named by its dataloader-relative path. */
	{
		ScriptEngine corpus_engine { definition_manager };
		REQUIRE(corpus_engine.register_definition_scripts());
		const memory::vector<memory::string> script_urls = corpus_engine.get_script_urls();
		CHECK(!script_urls.empty());
		spdlog::info("JS frontend corpus sweep: {} scripts published", script_urls.size());
		for (memory::string const& url : script_urls) {
			CHECK(url.starts_with("file://"));
			CHECK(url.ends_with(".txt"));
		}
		CHECK(corpus_engine.get_js_dispatcher() != nullptr);
	}
#endif

	/* Acceptance: every effect keyword used by the loaded corpus resolves to a registered effect (or an
	 * explicitly classified non-effect key such as a dynamic scope). */
	CHECK(unknown_effects.empty());

	spdlog::info("Corpus sweep: {} parameter schema violations", schema_violations.size());
	for (std::pair<std::string const, size_t> const& entry : schema_violations) {
		spdlog::info("  schema violation {} x{}", entry.first, entry.second);
	}
	/* Acceptance: declared effect parameter schemas hold for the whole corpus. */
	CHECK(schema_violations.empty());

	/* The sweep counters are locals: stop listening before the rest of the test runs. */
	spdlog::default_logger()->sinks().pop_back();
	Bookmark const& bookmark =
		definition_manager.get_history_manager().get_bookmark_manager().get_front_bookmark();
	REQUIRE(game_manager.setup_instance(bookmark));
	REQUIRE(game_manager.start_game_session());
	REQUIRE(game_manager.update_clock());

	InstanceManager* const instance_manager = game_manager.get_instance_manager();
	REQUIRE(instance_manager != nullptr);

#ifdef OPENVIC_SCRIPTING_QUICKJS
	ScriptEngine engine { definition_manager };
	REQUIRE(engine.register_definition_scripts());
	ScriptJsDispatcher* const dispatcher = engine.get_js_dispatcher();
	REQUIRE(dispatcher != nullptr);
#endif

	size_t evaluated = 0;
	size_t mismatches = 0;
	for (CountryInstance const& country : instance_manager->get_country_instance_manager().get_country_instances()) {
		if (!country.exists() || country.is_rebel_country()) {
			continue;
		}

		ScriptEvaluationContext context {};
		context.this_scope = static_cast<CountryInstance const*>(&country);
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		context.date = instance_manager->get_today();

		for (Decision const& decision : definition_manager.get_decision_manager().get_decisions()) {
			ConditionScript const& potential = decision.get_potential();
			if (potential.is_empty()) {
				continue;
			}

			const bool native_result = decision.is_potential_satisfied(context);
			++evaluated;

#ifdef OPENVIC_SCRIPTING_QUICKJS
			const memory::string js = ScriptCodeGenerator::generate_condition(potential.get_condition_root());
			const bool js_result = engine.evaluate_condition(js, context);
			if (native_result != js_result) {
				++mismatches;
				spdlog::warn_s(
					"Parity mismatch for decision {} on {}: native={} js={}", decision, country, native_result, js_result
				);
			}
#endif

			if (evaluated >= 500) {
				break;
			}
		}
		if (evaluated >= 500) {
			break;
		}
	}

	CHECK(evaluated > 0);
	CHECK(mismatches == 0);

#ifdef OPENVIC_SCRIPTING_QUICKJS
	/* The dispatcher is what gameplay uses: every event trigger evaluation (the monthly MTTH sweep) goes
	 * through the converted script when it is set. Native and JS must agree here too. */
	{
		size_t trigger_checks = 0;
		size_t trigger_mismatches = 0;
		for (CountryInstance const& country : instance_manager->get_country_instance_manager().get_country_instances()) {
			if (!country.exists() || country.is_rebel_country()) {
				continue;
			}

			ScriptEvaluationContext native_context {};
			native_context.this_scope = static_cast<CountryInstance const*>(&country);
			native_context.definition_manager = &definition_manager;
			native_context.instance_manager = instance_manager;
			native_context.date = instance_manager->get_today();
			ScriptEvaluationContext js_context = native_context;
			js_context.js_dispatcher = dispatcher;

			for (Event const& event : definition_manager.get_event_manager().get_events()) {
				ConditionScript const& trigger = event.get_trigger();
				if (trigger.is_empty()) {
					continue;
				}

				const bool native_result = trigger.evaluate(native_context);
				const bool js_result = trigger.evaluate(js_context);
				++trigger_checks;
				if (native_result != js_result) {
					++trigger_mismatches;
					spdlog::warn_s(
						"Dispatch parity mismatch for event {} on {}: native={} js={}", event, country, native_result,
						js_result
					);
				}
				if (trigger_checks >= 500) {
					break;
				}
			}
			if (trigger_checks >= 500) {
				break;
			}
		}

		spdlog::info("Dispatch parity: {} event triggers compared", trigger_checks);
		CHECK(trigger_checks > 0);
		CHECK(trigger_mismatches == 0);
	}
#endif

	/* Two loaded countries used by the scope-switching checks below. */
	CountryInstance* first_country = nullptr;
	CountryInstance* second_country = nullptr;
	for (CountryInstance& country : instance_manager->get_country_instance_manager().get_country_instances()) {
		if (!country.exists() || country.is_rebel_country()) {
			continue;
		}
		if (first_country == nullptr) {
			first_country = &country;
		} else if (second_country == nullptr) {
			second_country = &country;
			break;
		}
	}
	REQUIRE(first_country != nullptr);
	REQUIRE(second_country != nullptr);

#ifdef OPENVIC_SCRIPTING_QUICKJS
	/* Effect parity: the same parsed effect executed natively and through generated JS must produce
	 * the same observable state change on two different loaded countries. */
	ovdl::v2script::Parser effect_parser =
		ovdl::v2script::Parser::from_string("effect = { set_country_flag = js_parity_flag }");
	REQUIRE(effect_parser.simple_parse());
	ast::NodeCPtr const effect_body = corpus_body(effect_parser);
	REQUIRE(effect_body != nullptr);

	EffectScript effect_script {};
	auto expect_script = effect_script.expect_script();
	REQUIRE(expect_script(effect_body));
	REQUIRE(effect_script.parse_script(false, definition_manager));

	ScriptExecutionContext native_context {};
	native_context.this_scope = first_country;
	native_context.definition_manager = &definition_manager;
	native_context.instance_manager = instance_manager;
	REQUIRE(effect_script.execute(native_context));

	ScriptExecutionContext js_context {};
	js_context.this_scope = second_country;
	js_context.definition_manager = &definition_manager;
	js_context.instance_manager = instance_manager;
	REQUIRE(engine.execute_effect_script(
		ScriptCodeGenerator::generate_effect_script(effect_script.get_effect_root()), js_context
	));

	CHECK(first_country->has_flag("js_parity_flag"));
	CHECK(second_country->has_flag("js_parity_flag"));
	CHECK(first_country->has_flag("js_parity_flag") == second_country->has_flag("js_parity_flag"));
#endif

	/* Dynamic country-tag scope keys (`USA = { ... }`): the body runs in that country's scope,
	 * regardless of the ambient scope. */
	CountryDefinition const* const usa_definition =
		definition_manager.get_country_definition_manager().get_country_definition_by_identifier("USA");
	REQUIRE(usa_definition != nullptr);
	CountryInstance& usa =
		instance_manager->get_country_instance_manager().get_country_instance_by_definition(*usa_definition);

	ovdl::v2script::Parser tag_effect_parser =
		ovdl::v2script::Parser::from_string("effect = { USA = { set_country_flag = tag_scope_flag_native } }");
	REQUIRE(tag_effect_parser.simple_parse());
	ast::NodeCPtr const tag_effect_body = corpus_body(tag_effect_parser);
	REQUIRE(tag_effect_body != nullptr);
	EffectScript tag_effect_script {};
	auto expect_tag_script = tag_effect_script.expect_script();
	REQUIRE(expect_tag_script(tag_effect_body));
	REQUIRE(tag_effect_script.parse_script(false, definition_manager));

	ScriptExecutionContext tag_native_context {};
	tag_native_context.this_scope = first_country;
	tag_native_context.definition_manager = &definition_manager;
	tag_native_context.instance_manager = instance_manager;
	REQUIRE(tag_effect_script.execute(tag_native_context));
	CHECK(usa.has_flag("tag_scope_flag_native"));

	bool tag_native_result = false;
	{
		using enum scope_type_t;

		ovdl::v2script::Parser tag_trigger_parser =
			ovdl::v2script::Parser::from_string("trigger = { USA = { war = no } }");
		REQUIRE(tag_trigger_parser.simple_parse());
		ast::NodeCPtr const tag_trigger_body = corpus_body(tag_trigger_parser);
		REQUIRE(tag_trigger_body != nullptr);

		ConditionScript tag_condition { COUNTRY, COUNTRY, NO_SCOPE };
		auto expect_tag_condition = tag_condition.expect_script();
		REQUIRE(expect_tag_condition(tag_trigger_body));
		REQUIRE(tag_condition.parse_script(false, definition_manager));

		ScriptEvaluationContext tag_evaluation {};
		tag_evaluation.this_scope = static_cast<CountryInstance const*>(first_country);
		tag_evaluation.definition_manager = &definition_manager;
		tag_evaluation.instance_manager = instance_manager;
		tag_native_result = tag_condition.evaluate(tag_evaluation);

		/* The tag key wins over the ambient scope: evaluating in another country's scope gives the
		 * same answer. */
		ScriptEvaluationContext other_evaluation = tag_evaluation;
		other_evaluation.this_scope = static_cast<CountryInstance const*>(second_country);
		CHECK(tag_condition.evaluate(other_evaluation) == tag_native_result);

#ifdef OPENVIC_SCRIPTING_QUICKJS
		const memory::string tag_js_expression =
			ScriptCodeGenerator::generate_condition(tag_condition.get_condition_root());
		CHECK(engine.evaluate_condition(tag_js_expression, tag_evaluation) == tag_native_result);
#endif
	}

#ifdef OPENVIC_SCRIPTING_QUICKJS
	/* The generated JS for a tag-scope effect must set the flag on USA, not on the ambient scope. */
	ovdl::v2script::Parser tag_js_effect_parser =
		ovdl::v2script::Parser::from_string("effect = { USA = { set_country_flag = tag_scope_flag_js } }");
	REQUIRE(tag_js_effect_parser.simple_parse());
	ast::NodeCPtr const tag_js_effect_body = corpus_body(tag_js_effect_parser);
	REQUIRE(tag_js_effect_body != nullptr);
	EffectScript tag_js_effect_script {};
	auto expect_tag_js_script = tag_js_effect_script.expect_script();
	REQUIRE(expect_tag_js_script(tag_js_effect_body));
	REQUIRE(tag_js_effect_script.parse_script(false, definition_manager));

	ScriptExecutionContext tag_js_context {};
	tag_js_context.this_scope = second_country;
	tag_js_context.definition_manager = &definition_manager;
	tag_js_context.instance_manager = instance_manager;
	REQUIRE(engine.execute_effect_script(
		ScriptCodeGenerator::generate_effect_script(tag_js_effect_script.get_effect_root()), tag_js_context
	));
	CHECK(usa.has_flag("tag_scope_flag_js"));
#endif

	/* Country scalar effect executors: money/treasury, war_exhaustion and relation. */
	{
		ovdl::v2script::Parser scalar_parser = ovdl::v2script::Parser::from_string(
			"effect = { money = -1000 war_exhaustion = 5 relation = { who = USA value = -50 } }"
		);
		REQUIRE(scalar_parser.simple_parse());
		ast::NodeCPtr const scalar_body = corpus_body(scalar_parser);
		REQUIRE(scalar_body != nullptr);
		EffectScript scalar_script {};
		auto expect_scalar_script = scalar_script.expect_script();
		REQUIRE(expect_scalar_script(scalar_body));
		REQUIRE(scalar_script.parse_script(false, definition_manager));

		const fixed_point_t cash_before = first_country->get_cash_stockpile();
		const fixed_point_t exhaustion_before = first_country->get_war_exhaustion();

		ScriptExecutionContext scalar_context {};
		scalar_context.this_scope = first_country;
		scalar_context.definition_manager = &definition_manager;
		scalar_context.instance_manager = instance_manager;
		REQUIRE(scalar_script.execute(scalar_context));

		CHECK(first_country->get_cash_stockpile() - cash_before == fixed_point_t { -1000 });
		CHECK(
			first_country->get_war_exhaustion()
			== std::min(exhaustion_before + fixed_point_t { 5 }, first_country->get_war_exhaustion_max())
		);
		CHECK(instance_manager->get_country_relation_manager().get_country_relation(first_country, &usa) == -50);
	}

	/* `diplomatic_influence` accepts the negative deltas vanilla writes and clamps to [0, max]. */
	{
		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(
			"effect = { diplomatic_influence = { who = USA value = 200 } "
			"diplomatic_influence = { who = USA value = -200 } "
			"diplomatic_influence = { who = USA value = 50 } }"
		);
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = corpus_body(parser);
		REQUIRE(body != nullptr);
		EffectScript script {};
		auto expect = script.expect_script();
		REQUIRE(expect(body));
		REQUIRE(script.parse_script(false, definition_manager));

		ScriptExecutionContext context {};
		context.this_scope = first_country;
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		REQUIRE(script.execute(context));
		CHECK(instance_manager->get_country_relation_manager().get_influence_with(first_country, &usa) == 50);
	}

	/* `change_province_name` / `change_region_name` set display-name overrides on the scope in effect. */
	{
		ProvinceInstance* const named_province = first_country->get_capital();
		REQUIRE(named_province != nullptr);
		State* const named_state = named_province->get_state();
		REQUIRE(named_state != nullptr);
		const std::string_view province_identifier = named_province->province_definition.get_identifier();

		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(memory::fmt::format(
			"effect = {{ {} = {{ change_province_name = \"Capital City\" "
			"state_scope = {{ change_region_name = \"New Region\" }} }} }}",
			province_identifier
		));
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = corpus_body(parser);
		REQUIRE(body != nullptr);
		EffectScript script {};
		auto expect = script.expect_script();
		REQUIRE(expect(body));
		REQUIRE(script.parse_script(false, definition_manager));

		ScriptExecutionContext context {};
		context.this_scope = first_country;
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		REQUIRE(script.execute(context));

		CHECK(named_province->has_custom_name());
		CHECK(named_province->get_custom_name() == "Capital City");
		CHECK(named_state->has_custom_name());
		CHECK(named_state->get_custom_name() == "New Region");
	}

	/* `infrastructure`/`fort` adjust province building levels (deltas) and `enable_ideology` unlocks. */
	{
		ProvinceInstance* const province = first_country->get_capital();
		REQUIRE(province != nullptr);
		const std::string_view province_identifier = province->province_definition.get_identifier();

		const auto building_level = [](ProvinceInstance const& instance, std::string_view building_id) -> int32_t {
			for (BuildingInstance const& building : instance.get_buildings()) {
				if (building.get_identifier() == building_id) {
					return static_cast<int32_t>(type_safe::get(building.get_level()));
				}
			}
			return -1;
		};
		REQUIRE(building_level(*province, "railroad") >= 0);
		REQUIRE(building_level(*province, "fort") >= 0);

		Ideology const* const socialist =
			definition_manager.get_politics_manager().get_ideology_manager().get_ideology_by_identifier("socialist");
		REQUIRE(socialist != nullptr);

		/* Reset both buildings to 0 first (negative deltas clamp), then apply the deltas we assert. */
		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(memory::fmt::format(
			"effect = {{ {} = {{ infrastructure = -20 infrastructure = 2 fort = -20 fort = 1 }} "
			"enable_ideology = socialist }}",
			province_identifier
		));
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = corpus_body(parser);
		REQUIRE(body != nullptr);
		EffectScript script {};
		auto expect = script.expect_script();
		REQUIRE(expect(body));
		REQUIRE(script.parse_script(false, definition_manager));

		ScriptExecutionContext context {};
		context.this_scope = first_country;
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		REQUIRE(script.execute(context));

		CHECK(building_level(*province, "railroad") == 2);
		CHECK(building_level(*province, "fort") == 1);
		CHECK(instance_manager->get_politics_instance_manager().is_ideology_unlocked(*socialist));
	}

	/* Pop effects (`militancy`/`consciousness` deltas, `ideology` and `scaled_*` share changes) and the
	 * flat ideology condition (`liberal = 5`). */
	{
		Ideology const* const liberal = definition_manager.get_politics_manager().get_ideology_manager()
			.get_ideology_by_identifier("liberal");
		REQUIRE(liberal != nullptr);

		memory::vector<Pop*> pops;
		for (ProvinceInstance* const province : first_country->get_owned_provinces()) {
			for (Pop& pop : province->get_mutable_pops()) {
				pops.emplace_back(&pop);
			}
		}
		REQUIRE(!pops.empty());

		memory::vector<fixed_point_t> militancy_before;
		memory::vector<fixed_point_t> consciousness_before;
		memory::vector<fixed_point_t> share_before;
		memory::vector<bool> pop_has_size;
		for (Pop* const pop : pops) {
			militancy_before.emplace_back(pop->get_militancy());
			consciousness_before.emplace_back(pop->get_consciousness());
			share_before.emplace_back(pop->get_supporter_share_by_ideology(*liberal));
			pop_has_size.emplace_back(pop->get_size() > 0);
		}

		ovdl::v2script::Parser pop_parser = ovdl::v2script::Parser::from_string(
			"effect = { any_pop = { militancy = 1 consciousness = 1 "
			"ideology = { value = liberal factor = 0.1 } scaled_militancy = { ideology = liberal factor = 1 } } }"
		);
		REQUIRE(pop_parser.simple_parse());
		ast::NodeCPtr const pop_body = corpus_body(pop_parser);
		REQUIRE(pop_body != nullptr);
		EffectScript pop_script {};
		auto expect_pop_script = pop_script.expect_script();
		REQUIRE(expect_pop_script(pop_body));
		REQUIRE(pop_script.parse_script(false, definition_manager));

		ScriptExecutionContext pop_context {};
		pop_context.this_scope = first_country;
		pop_context.definition_manager = &definition_manager;
		pop_context.instance_manager = instance_manager;
		REQUIRE(pop_script.execute(pop_context));

		const fixed_point_t max_militancy { 10 };
		const fixed_point_t max_consciousness { 10 };
		for (size_t index = 0; index < pops.size(); ++index) {
			Pop const& pop = *pops[index];
			/* Size-zero pops hold no supporter equivalents, so their share stays at zero. */
			const fixed_point_t share_after = pop_has_size[index]
				? share_before[index] + fixed_point_t::_0_10
				: fixed_point_t { 0 };
			CHECK(pop.get_supporter_share_by_ideology(*liberal) == share_after);
			/* Militancy takes +1 from `militancy` and +share from `scaled_militancy`, then clamps at 10. */
			CHECK(
				pop.get_militancy()
				== std::min(militancy_before[index] + fixed_point_t { 1 } + share_after, max_militancy)
			);
			CHECK(
				pop.get_consciousness() == std::min(consciousness_before[index] + fixed_point_t { 1 }, max_consciousness)
			);
		}

		using enum scope_type_t;

		ovdl::v2script::Parser ideology_parser = ovdl::v2script::Parser::from_string("trigger = { liberal = 5 }");
		REQUIRE(ideology_parser.simple_parse());
		ast::NodeCPtr const ideology_body = corpus_body(ideology_parser);
		REQUIRE(ideology_body != nullptr);
		ConditionScript ideology_condition { COUNTRY, COUNTRY, NO_SCOPE };
		auto expect_ideology_condition = ideology_condition.expect_script();
		REQUIRE(expect_ideology_condition(ideology_body));
		REQUIRE(ideology_condition.parse_script(false, definition_manager));

		ScriptEvaluationContext ideology_evaluation {};
		ideology_evaluation.this_scope = static_cast<CountryInstance const*>(first_country);
		ideology_evaluation.definition_manager = &definition_manager;
		ideology_evaluation.instance_manager = instance_manager;

		const fixed_point_t share_percent =
			first_country->get_upper_house_proportion_by_ideology().at(*liberal) * fixed_point_t { 100 };
		const bool expected_ideology_result = share_percent >= fixed_point_t { 5 };
		CHECK(ideology_condition.evaluate(ideology_evaluation) == expected_ideology_result);

#ifdef OPENVIC_SCRIPTING_QUICKJS
		CHECK(
			engine.evaluate_condition(
				ScriptCodeGenerator::generate_condition(ideology_condition.get_condition_root()), ideology_evaluation
			) == expected_ideology_result
		);
#endif
	}

	/* Country politics, strata scope links, province modifiers, reforms and the capital scope link. */
	{
		auto execute_effect_text = [&](std::string_view text) -> bool {
			ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(text);
			if (!parser.simple_parse()) {
				return false;
			}
			ast::NodeCPtr const body = corpus_body(parser);
			if (body == nullptr) {
				return false;
			}
			EffectScript script {};
			auto expect = script.expect_script();
			if (!expect(body) || !script.parse_script(false, definition_manager)) {
				return false;
			}
			ScriptExecutionContext execution {};
			execution.this_scope = first_country;
			execution.definition_manager = &definition_manager;
			execution.instance_manager = instance_manager;
			execution.date = instance_manager->get_today();
			return script.execute(execution);
		};

		/* Strata scope links filter pops by their pop type's strata. */
		memory::vector<Pop*> poor_pops;
		memory::vector<Pop*> other_pops;
		for (ProvinceInstance* const province : first_country->get_owned_provinces()) {
			for (Pop& pop : province->get_mutable_pops()) {
				if (pop.get_type().strata.get_identifier() == "poor") {
					poor_pops.emplace_back(&pop);
				} else {
					other_pops.emplace_back(&pop);
				}
			}
		}
		REQUIRE(!poor_pops.empty());
		memory::vector<fixed_point_t> other_militancy_before;
		for (Pop* const pop : other_pops) {
			other_militancy_before.emplace_back(pop->get_militancy());
		}
		REQUIRE(execute_effect_text("effect = { poor_strata = { militancy = 1 } }"));
		for (Pop* const pop : poor_pops) {
			CHECK(pop->get_militancy() >= fixed_point_t { 1 });
		}
		for (size_t index = 0; index < other_pops.size(); ++index) {
			CHECK(other_pops[index]->get_militancy() == other_militancy_before[index]);
		}

		/* `plurality` and `upper_house` write the country's political state. */
		REQUIRE(execute_effect_text("effect = { plurality = 45 }"));
		CHECK(first_country->get_plurality_untracked() == fixed_point_t { 45 });

		Ideology const* const conservative = definition_manager.get_politics_manager().get_ideology_manager()
			.get_ideology_by_identifier("conservative");
		REQUIRE(conservative != nullptr);
		REQUIRE(execute_effect_text("effect = { upper_house = { ideology = conservative value = 0.25 } }"));
		CHECK(
			first_country->get_upper_house_proportion_by_ideology().at(*conservative) == fixed_point_t::_0_25
		);

		/* Province modifiers apply to the province in scope and can be removed again. */
		memory::vector<std::string_view> const event_modifier_identifiers =
			definition_manager.get_modifier_manager().get_event_modifier_identifiers();
		REQUIRE(!event_modifier_identifiers.empty());
		Modifier const* const province_modifier = definition_manager.get_modifier_manager()
			.get_event_modifier_by_identifier(event_modifier_identifiers.front());
		REQUIRE(province_modifier != nullptr);
		ProvinceInstance* const capital = first_country->get_capital();
		REQUIRE(capital != nullptr);
		const size_t modifiers_before = capital->get_event_modifiers().size();
		REQUIRE(execute_effect_text(memory::fmt::format(
			"effect = {{ capital = {{ add_province_modifier = {{ name = {} duration = 30 }} }} }}",
			province_modifier->get_identifier()
		)));
		CHECK(capital->has_event_modifier(*province_modifier));
		REQUIRE(execute_effect_text(memory::fmt::format(
			"effect = {{ capital = {{ remove_province_modifier = {{ name = {} }} }} }}",
			province_modifier->get_identifier()
		)));
		CHECK(!capital->has_event_modifier(*province_modifier));
		CHECK(capital->get_event_modifiers().size() == modifiers_before);

		/* `political_reform` selects a reform of the political reform type (and not a social one). */
		Reform const* political_reform = nullptr;
		Reform const* social_reform = nullptr;
		for (Reform const& reform : definition_manager.get_politics_manager().get_issue_manager().get_reforms()) {
			const std::string_view type = reform.group.reform_type.get_identifier();
			if (political_reform == nullptr && type.starts_with("political")) {
				political_reform = &reform;
			} else if (social_reform == nullptr && type.starts_with("social")) {
				social_reform = &reform;
			}
		}
		REQUIRE(political_reform != nullptr);
		REQUIRE(execute_effect_text(
			memory::fmt::format("effect = {{ political_reform = {} }}", political_reform->get_identifier())
		));
		CHECK(first_country->get_reforms().at(political_reform->group) == political_reform);
		if (social_reform != nullptr) {
			/* A social reform must be rejected by `political_reform`. */
			CHECK(!execute_effect_text(
				memory::fmt::format("effect = {{ political_reform = {} }}", social_reform->get_identifier())
			));
		}

		/* `economic_reform` selects a reform of the economic reform type (and rejects other types). */
		Reform const* economic_reform = nullptr;
		for (Reform const& reform : definition_manager.get_politics_manager().get_issue_manager().get_reforms()) {
			if (reform.group.reform_type.get_identifier().starts_with("economic")) {
				economic_reform = &reform;
				break;
			}
		}
		if (economic_reform != nullptr) {
			REQUIRE(execute_effect_text(
				memory::fmt::format("effect = {{ economic_reform = {} }}", economic_reform->get_identifier())
			));
			CHECK(first_country->get_reforms().at(economic_reform->group) == economic_reform);
			CHECK(!execute_effect_text(
				memory::fmt::format("effect = {{ economic_reform = {} }}", political_reform->get_identifier())
			));
		}

		/* `enable_canal` marks the canal built. */
		REQUIRE(execute_effect_text("effect = { enable_canal = 1 }"));
		CHECK(instance_manager->get_map_instance().is_canal_enabled(1));

		/* `secede_province` transfers the province in scope, and `THIS` (the event's country) takes it back. */
		REQUIRE(execute_effect_text("effect = { capital = { secede_province = USA } }"));
		CHECK(capital->get_owner() == &usa);
		REQUIRE(execute_effect_text("effect = { capital = { secede_province = THIS } }"));
		CHECK(capital->get_owner() == first_country);

		/* Definition-keyed scopes: pop types and province ids scope their bodies to those pops/provinces. */
		{
			memory::vector<Pop*> farmers_pops;
			memory::vector<Pop*> non_farmers_pops;
			for (ProvinceInstance* const province : first_country->get_owned_provinces()) {
				for (Pop& pop : province->get_mutable_pops()) {
					if (pop.get_type().get_identifier() == "farmers") {
						farmers_pops.emplace_back(&pop);
					} else {
						non_farmers_pops.emplace_back(&pop);
					}
				}
			}
			REQUIRE(!farmers_pops.empty());
			memory::vector<fixed_point_t> non_farmers_before;
			for (Pop* const pop : non_farmers_pops) {
				non_farmers_before.emplace_back(pop->get_militancy());
			}
			REQUIRE(execute_effect_text("effect = { farmers = { militancy = 1 } }"));
			for (Pop* const pop : farmers_pops) {
				CHECK(pop->get_militancy() >= fixed_point_t { 1 });
			}
			for (size_t index = 0; index < non_farmers_pops.size(); ++index) {
				CHECK(non_farmers_pops[index]->get_militancy() == non_farmers_before[index]);
			}

			/* A province id key scopes the body to that province. */
			const std::string_view capital_identifier =
				capital->province_definition.get_identifier();
			REQUIRE(execute_effect_text(memory::fmt::format(
				"effect = {{ {} = {{ set_province_flag = province_id_scope_flag }} }}", capital_identifier
			)));
			CHECK(capital->has_flag("province_id_scope_flag"));
		}

		/* `reduce_pop` scales the province's population and keeps supporter shares proportional. */
		{
			memory::vector<Pop*> province_pops;
			for (Pop& pop : capital->get_mutable_pops()) {
				province_pops.emplace_back(&pop);
			}
			if (!province_pops.empty()) {
				Ideology const* const liberal_ideology = definition_manager.get_politics_manager()
					.get_ideology_manager().get_ideology_by_identifier("liberal");
				REQUIRE(liberal_ideology != nullptr);

				memory::vector<int32_t> sizes_before;
				memory::vector<fixed_point_t> shares_before;
				for (Pop* const pop : province_pops) {
					sizes_before.emplace_back(type_safe::get(pop->get_size()));
					shares_before.emplace_back(pop->get_supporter_share_by_ideology(*liberal_ideology));
				}
				const int32_t total_before = type_safe::get(capital->get_total_population());

				REQUIRE(execute_effect_text("effect = { capital = { reduce_pop = 0.5 } }"));

				const int32_t total_after = type_safe::get(capital->get_total_population());
				CHECK(total_after == total_before / 2);
				CHECK(capital->get_pops().size() <= province_pops.size());

				size_t index = 0;
				for (Pop const& pop : capital->get_pops()) {
					/* The survivor at this position is the next pop that did not shrink to zero; match by
					 * size instead of identity so removed pops do not desynchronise the expectation. */
					CHECK(type_safe::get(pop.get_size()) > 0);
					while (index < sizes_before.size() && sizes_before[index] / 2 != type_safe::get(pop.get_size())) {
						++index;
					}
					REQUIRE(index < sizes_before.size());
					/* Shares must not change: only the population shrank. */
					const fixed_point_t share_after = pop.get_supporter_share_by_ideology(*liberal_ideology);
					CHECK((share_after - shares_before[index]).abs() <= fixed_point_t::_0_01);
					++index;
				}
			}
		}

		/* `move_pop` relocates a pop's population to another province without changing totals. */
		{
			ProvinceInstance* const source_province = first_country->get_capital();
			ProvinceInstance* target_province = nullptr;
			for (ProvinceInstance* const owned : first_country->get_owned_provinces()) {
				if (owned != source_province && !owned->province_definition.is_water()) {
					target_province = owned;
					break;
				}
			}
			REQUIRE(source_province != nullptr);
			REQUIRE(target_province != nullptr);
			REQUIRE(!source_province->get_pops().empty());

			const int32_t source_total_before = type_safe::get(source_province->get_total_population());
			const int32_t target_total_before = type_safe::get(target_province->get_total_population());
			const size_t source_pop_count_before = source_province->get_pop_count();
			const size_t target_pop_count_before = target_province->get_pop_count();
			const std::string_view target_identifier = target_province->province_definition.get_identifier();
			/* `any_pop = { move_pop = X }` moves every pop of the province, so the whole source empties. */
			int32_t moved_population = 0;
			for (Pop const& pop : source_province->get_pops()) {
				moved_population += type_safe::get(pop.get_size());
			}
			const size_t moved_pop_count = source_province->get_pop_count();
			REQUIRE(moved_pop_count > 0);

			REQUIRE(execute_effect_text(memory::fmt::format(
				"effect = {{ capital = {{ any_pop = {{ move_pop = {} }} }} }}", target_identifier
			)));

			/* Every pop leaves the source and the same population arrives in the target. */
			CHECK(source_province->get_pop_count() == source_pop_count_before - moved_pop_count);
			CHECK(target_province->get_pop_count() == target_pop_count_before + moved_pop_count);
			CHECK(type_safe::get(source_province->get_total_population()) == source_total_before - moved_population);
			CHECK(type_safe::get(target_province->get_total_population()) == target_total_before + moved_population);
		}

		/* The `capital` scope link targets the country's capital province. */
		REQUIRE(execute_effect_text("effect = { capital = { set_province_flag = capital_scope_flag } }"));
		CHECK(capital->has_flag("capital_scope_flag"));

		/* The `location` scope link goes from a pop to its province. */
		REQUIRE(execute_effect_text("effect = { any_pop = { location = { set_province_flag = pop_location_flag } } }"));
		{
			/* Collect fresh pointers: earlier pop-size tests pruned pops out of the colony. */
			size_t located_pops = 0;
			for (ProvinceInstance* const province : first_country->get_owned_provinces()) {
				for (Pop const& pop : province->get_pops()) {
					CHECK(pop.get_location().has_flag("pop_location_flag"));
					++located_pops;
				}
			}
			CHECK(located_pops > 0);
		}

		/* Province-state effects: `trade_goods` (RGO), `life_rating` (delta) and `add_crime`. */
		GoodDefinition const* const grain = definition_manager.get_economy_manager().get_good_definition_manager()
			.get_good_definition_by_identifier("grain");
		REQUIRE(grain != nullptr);
		if (execute_effect_text(memory::fmt::format(
			"effect = {{ capital = {{ trade_goods = {} }} }}", grain->get_identifier()
		))) {
			CHECK(capital->get_rgo_good() == grain);
		}

		const int32_t life_rating_before = static_cast<int32_t>(type_safe::get(capital->get_life_rating()));
		REQUIRE(execute_effect_text("effect = { capital = { life_rating = -5 } }"));
		CHECK(
			static_cast<int32_t>(type_safe::get(capital->get_life_rating()))
			== std::max(life_rating_before - 5, 0)
		);

		memory::vector<std::string_view> const crime_identifiers =
			definition_manager.get_crime_manager().get_crime_modifier_identifiers();
		if (!crime_identifiers.empty()) {
			Crime const* const crime =
				definition_manager.get_crime_manager().get_crime_modifier_by_identifier(crime_identifiers.front());
			REQUIRE(crime != nullptr);
			REQUIRE(execute_effect_text(memory::fmt::format(
				"effect = {{ capital = {{ add_crime = {} }} }}", crime->get_identifier()
			)));
			CHECK(capital->get_crime() == crime);
		}

		/* `random_list` executes exactly one weighted branch, using the context's RNG. */
		{
			ovdl::v2script::Parser random_list_parser = ovdl::v2script::Parser::from_string(
				"effect = { random_list = { 1000 = { set_country_flag = random_list_taken } "
				"0 = { set_country_flag = random_list_skipped } } }"
			);
			REQUIRE(random_list_parser.simple_parse());
			ast::NodeCPtr const random_list_body = corpus_body(random_list_parser);
			REQUIRE(random_list_body != nullptr);
			EffectScript random_list_script {};
			auto expect_random_list = random_list_script.expect_script();
			REQUIRE(expect_random_list(random_list_body));
			REQUIRE(random_list_script.parse_script(false, definition_manager));

			script_random_engine_t random_engine { 12345 };
			ScriptExecutionContext random_context {};
			random_context.this_scope = first_country;
			random_context.definition_manager = &definition_manager;
			random_context.instance_manager = instance_manager;
			random_context.random_engine = &random_engine;
			REQUIRE(random_list_script.execute(random_context));
			CHECK(first_country->has_flag("random_list_taken"));
			CHECK(!first_country->has_flag("random_list_skipped"));
		}

		/* Definition-keyed condition scopes: `<province id> = { ... }` and `<pop type> = { ... }`. */
		{
			using enum scope_type_t;

			const std::string_view capital_identifier =
				first_country->get_capital()->province_definition.get_identifier();
			const std::string_view owner_tag = first_country->get_identifier();
			ovdl::v2script::Parser province_parser = ovdl::v2script::Parser::from_string(memory::fmt::format(
				"trigger = {{ {} = {{ owner = {{ tag = {} }} }} }}", capital_identifier, owner_tag
			));
			REQUIRE(province_parser.simple_parse());
			ast::NodeCPtr const province_body = corpus_body(province_parser);
			REQUIRE(province_body != nullptr);
			ConditionScript province_condition { COUNTRY, COUNTRY, NO_SCOPE };
			auto expect_province_condition = province_condition.expect_script();
			REQUIRE(expect_province_condition(province_body));
			REQUIRE(province_condition.parse_script(false, definition_manager));

			ScriptEvaluationContext province_evaluation {};
			province_evaluation.this_scope = static_cast<CountryInstance const*>(first_country);
			province_evaluation.definition_manager = &definition_manager;
			province_evaluation.instance_manager = instance_manager;
			CHECK(province_condition.evaluate(province_evaluation));
		}

		/* Schema violations are reported, so the corpus sweep assertion above is not vacuous. */
	{
		size_t missing_parameter_warnings = 0;
		auto violation_sink = std::make_shared<spdlog::sinks::callback_sink_st>(
			[&missing_parameter_warnings](spdlog::details::log_msg const& msg) {
				const std::string_view text { msg.payload.data(), msg.payload.size() };
				if (text.find("is missing required parameter") != std::string_view::npos) {
					++missing_parameter_warnings;
				}
			}
		);
		spdlog::default_logger()->sinks().push_back(violation_sink);

		ovdl::v2script::Parser violation_parser =
			ovdl::v2script::Parser::from_string("effect = { relation = { who = USA } }");
		REQUIRE(violation_parser.simple_parse());
		ast::NodeCPtr const violation_body = corpus_body(violation_parser);
		REQUIRE(violation_body != nullptr);
		EffectScript violation_script {};
		auto expect_violation_script = violation_script.expect_script();
		REQUIRE(expect_violation_script(violation_body));
		violation_script.parse_script(false, definition_manager);

		spdlog::default_logger()->sinks().pop_back();
		CHECK(missing_parameter_warnings == 1);
	}

	/* `who = THIS` inside a country loop resolves against the event's country (root scope), which is
		 * how vanilla raises every country's relation towards the country a decision fires for. */
		REQUIRE(execute_effect_text("effect = { any_country = { relation = { who = THIS value = 7 } } }"));
		size_t countries_checked = 0;
		for (CountryInstance& other : instance_manager->get_country_instance_manager().get_country_instances()) {
			if (!other.exists() || other.is_rebel_country()) {
				continue;
			}
			CHECK(instance_manager->get_country_relation_manager().get_country_relation(&other, first_country) == 7);
			++countries_checked;
		}
		CHECK(countries_checked > 1);
	}

	/* Negative and decimal script variables (fixed-point) survive native and JS execution. */
	{
		const auto parse_effect = [&](std::string_view text, EffectScript& script) -> bool {
			ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(text);
			if (!parser.simple_parse()) {
				return false;
			}
			ast::NodeCPtr const body = corpus_body(parser);
			if (body == nullptr) {
				return false;
			}
			auto expect = script.expect_script();
			return expect(body) && script.parse_script(false, definition_manager);
		};
		const auto script_variable = [](CountryInstance const& country, std::string_view name) -> fixed_point_t {
			auto const& variables = country.get_script_variables();
			const auto iterator = variables.find(memory::string { name });
			return iterator != variables.end() ? iterator->second : fixed_point_t { 0 };
		};

		constexpr std::string_view decimal_effect =
			"effect = { set_variable = { which = script_dec value = -2.5 } "
			"add_variable = { which = script_dec value = 0.5 } }";

		EffectScript native_script {};
		REQUIRE(parse_effect(decimal_effect, native_script));
		ScriptExecutionContext native_context {};
		native_context.this_scope = first_country;
		native_context.definition_manager = &definition_manager;
		native_context.instance_manager = instance_manager;
		REQUIRE(native_script.execute(native_context));
		CHECK(script_variable(*first_country, "script_dec") == fixed_point_t { -2 });

#ifdef OPENVIC_SCRIPTING_QUICKJS
		EffectScript js_script {};
		REQUIRE(parse_effect(decimal_effect, js_script));
		ScriptExecutionContext js_context {};
		js_context.this_scope = second_country;
		js_context.definition_manager = &definition_manager;
		js_context.instance_manager = instance_manager;
		REQUIRE(engine.execute_effect_script(
			ScriptCodeGenerator::generate_effect_script(js_script.get_effect_root()), js_context
		));
		CHECK(script_variable(*second_country, "script_dec") == fixed_point_t { -2 });
#endif
	}

	/* Events queued inside a scope-link body are folded back into the parent context (previously dropped). */
	{
		std::string_view event_identifier;
		for (Event const& event : definition_manager.get_event_manager().get_events()) {
			const std::string_view identifier = event.get_identifier();
			if (!identifier.empty() && std::all_of(identifier.begin(), identifier.end(), [](char character) {
				return character >= '0' && character <= '9';
			})) {
				event_identifier = identifier;
				break;
			}
		}
		REQUIRE(!event_identifier.empty());

		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(memory::fmt::format(
			"effect = {{ any_owned_province = {{ country_event = {{ id = {} }} }} }}", event_identifier
		));
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = corpus_body(parser);
		REQUIRE(body != nullptr);
		EffectScript script {};
		auto expect = script.expect_script();
		REQUIRE(expect(body));
		REQUIRE(script.parse_script(false, definition_manager));

		ScriptExecutionContext context {};
		context.this_scope = first_country;
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		context.date = instance_manager->get_today();
		REQUIRE(script.execute(context));
		CHECK(!context.queued_events.empty());
	}

	/* A `random_*` scope link runs its body on the chosen element (previously narrowed to a country and
	 * silently skipped for province/state/pop links). */
	{
		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(
			"effect = { random_owned_province = { set_province_flag = random_scope_flag } }"
		);
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = corpus_body(parser);
		REQUIRE(body != nullptr);
		EffectScript script {};
		auto expect = script.expect_script();
		REQUIRE(expect(body));
		REQUIRE(script.parse_script(false, definition_manager));

		script_random_engine_t random_engine { 999 };
		ScriptExecutionContext context {};
		context.this_scope = first_country;
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		context.random_engine = &random_engine;
		REQUIRE(script.execute(context));

		bool any_flagged = false;
		for (ProvinceInstance* const province : first_country->get_owned_provinces()) {
			any_flagged |= province->has_flag("random_scope_flag");
		}
		CHECK(any_flagged);
	}

#ifdef OPENVIC_SCRIPTING_QUICKJS
	/* `random_list` executes exactly one weighted branch through the JS host (OV.eRandomList). */
	{
		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(
			"effect = { random_list = { 1000 = { set_country_flag = js_random_list_taken } "
			"0 = { set_country_flag = js_random_list_skipped } } }"
		);
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = corpus_body(parser);
		REQUIRE(body != nullptr);
		EffectScript script {};
		auto expect = script.expect_script();
		REQUIRE(expect(body));
		REQUIRE(script.parse_script(false, definition_manager));

		script_random_engine_t random_engine { 12345 };
		ScriptExecutionContext context {};
		context.this_scope = second_country;
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		context.random_engine = &random_engine;
		REQUIRE(engine.execute_effect_script(
			ScriptCodeGenerator::generate_effect_script(script.get_effect_root()), context
		));
		CHECK(second_country->has_flag("js_random_list_taken"));
		CHECK(!second_country->has_flag("js_random_list_skipped"));
	}
#endif

	/* AHD/HoD event targets: `save_event_target_as = <name>` then `<name> = { ... }` in the same script. */
	{
		auto run_effect = [&](std::string_view text, ScriptExecutionContext& execution) -> bool {
			ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(text);
			if (!parser.simple_parse()) {
				return false;
			}
			ast::NodeCPtr const body = corpus_body(parser);
			if (body == nullptr) {
				return false;
			}
			EffectScript script {};
			auto expect = script.expect_script();
			if (!expect(body) || !script.parse_script(false, definition_manager)) {
				return false;
			}
			execution.definition_manager = &definition_manager;
			execution.instance_manager = instance_manager;
			return script.execute(execution);
		};

		ScriptExecutionContext target_context {};
		target_context.this_scope = first_country;
		REQUIRE(run_effect(
			"effect = { save_event_target_as = saved_country "
			"saved_country = { set_country_flag = saved_target_flag } }",
			target_context
		));
		CHECK(first_country->has_flag("saved_target_flag"));

		/* The saved scope is the scope current at the save, not the root scope. */
		ProvinceInstance* const capital_province = first_country->get_capital();
		REQUIRE(capital_province != nullptr);
		ScriptExecutionContext province_target_context {};
		province_target_context.this_scope = first_country;
		REQUIRE(run_effect(
			"effect = { capital = { save_event_target_as = saved_province } "
			"saved_province = { set_province_flag = saved_province_flag } }",
			province_target_context
		));
		CHECK(capital_province->has_flag("saved_province_flag"));

#ifdef OPENVIC_SCRIPTING_QUICKJS
		/* The generated JS keeps working when the effect runs through the engine. */
		ovdl::v2script::Parser js_target_parser = ovdl::v2script::Parser::from_string(
			"effect = { save_event_target_as = js_saved_country "
			"js_saved_country = { set_country_flag = js_saved_target_flag } }"
		);
		REQUIRE(js_target_parser.simple_parse());
		ast::NodeCPtr const js_target_body = corpus_body(js_target_parser);
		REQUIRE(js_target_body != nullptr);
		EffectScript js_target_script {};
		auto expect_js_target = js_target_script.expect_script();
		REQUIRE(expect_js_target(js_target_body));
		REQUIRE(js_target_script.parse_script(false, definition_manager));

		ScriptExecutionContext js_target_context {};
		js_target_context.this_scope = first_country;
		js_target_context.definition_manager = &definition_manager;
		js_target_context.instance_manager = instance_manager;
		REQUIRE(engine.execute_effect_script(
			ScriptCodeGenerator::generate_effect_script(js_target_script.get_effect_root()), js_target_context
		));
		CHECK(first_country->has_flag("js_saved_target_flag"));
#endif
	}

	/* `flashpoint_tension` (state delta), `add_crisis_temperature` and `add_crisis_interest`. */
	{
		ProvinceInstance* const province = first_country->get_capital();
		REQUIRE(province != nullptr);
		State* const state = province->get_state();
		REQUIRE(state != nullptr);
		const std::string_view province_identifier = province->province_definition.get_identifier();
		state->change_flashpoint_tension(fixed_point_t { -100 });

		const auto execute_effect = [&](std::string_view text) -> bool {
			ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(text);
			if (!parser.simple_parse()) {
				return false;
			}
			ast::NodeCPtr const body = corpus_body(parser);
			if (body == nullptr) {
				return false;
			}
			EffectScript script {};
			auto expect = script.expect_script();
			if (!expect(body) || !script.parse_script(false, definition_manager)) {
				return false;
			}
			ScriptExecutionContext context {};
			context.this_scope = first_country;
			context.definition_manager = &definition_manager;
			context.instance_manager = instance_manager;
			context.date = instance_manager->get_today();
			return script.execute(context);
		};

		REQUIRE(execute_effect(memory::fmt::format(
			"effect = {{ {} = {{ state_scope = {{ flashpoint_tension = 10 flashpoint_tension = 200 }} }} }}",
			province_identifier
		)));
		CHECK(state->get_flashpoint_tension() == fixed_point_t { 100 });

		REQUIRE(execute_effect("effect = { add_crisis_temperature = 10 }"));
		CHECK(instance_manager->get_crisis_manager().get_temperature() == fixed_point_t { 10 });

		REQUIRE(execute_effect("effect = { add_crisis_interest = yes }"));
		CHECK(instance_manager->get_crisis_manager().has_crisis_interest(*first_country));
	}

	/* `add_casus_belli` records a justified CB; `war` declares and sets the at-war state. */
	{
		REQUIRE(second_country->exists());
		const std::string_view target_tag = second_country->get_identifier();
		WargoalType const* const wargoal = definition_manager.get_military_manager().get_wargoal_type_manager()
			.get_wargoal_type_by_identifier("conquest");
		REQUIRE(wargoal != nullptr);

		const auto execute_effect = [&](std::string_view text) -> bool {
			ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(text);
			if (!parser.simple_parse()) {
				return false;
			}
			ast::NodeCPtr const body = corpus_body(parser);
			if (body == nullptr) {
				return false;
			}
			EffectScript script {};
			auto expect = script.expect_script();
			if (!expect(body) || !script.parse_script(false, definition_manager)) {
				return false;
			}
			ScriptExecutionContext context {};
			context.this_scope = first_country;
			context.definition_manager = &definition_manager;
			context.instance_manager = instance_manager;
			context.date = instance_manager->get_today();
			return script.execute(context);
		};

		REQUIRE(execute_effect(memory::fmt::format(
			"effect = {{ add_casus_belli = {{ target = {} type = conquest months = 12 }} }}", target_tag
		)));
		CHECK(instance_manager->get_war_instance_manager().has_casus_belli(*first_country, *second_country));

		REQUIRE(execute_effect(memory::fmt::format(
			"effect = {{ war = {{ target = {} attacker_goal = {{ casus_belli = conquest }} }} }}", target_tag
		)));
		CHECK(first_country->is_at_war_with(*second_country));
		CHECK(first_country->is_at_war());
		CHECK(instance_manager->get_war_instance_manager().get_war_between(*first_country, *second_country) != nullptr);
	}

	/* `inherit = <tag>` annexes that country's provinces (and cores) into the country in scope. */
	{
		REQUIRE(second_country->exists());
		const std::string_view target_tag = second_country->get_identifier();
		const size_t first_before = first_country->get_owned_provinces().size();
		const size_t target_owned = second_country->get_owned_provinces().size();
		REQUIRE(target_owned > 0);

		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(
			memory::fmt::format("effect = {{ inherit = {} }}", target_tag)
		);
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = corpus_body(parser);
		REQUIRE(body != nullptr);
		EffectScript script {};
		auto expect = script.expect_script();
		REQUIRE(expect(body));
		REQUIRE(script.parse_script(false, definition_manager));

		ScriptExecutionContext context {};
		context.this_scope = first_country;
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		REQUIRE(script.execute(context));

		CHECK(!second_country->exists());
		CHECK(first_country->get_owned_provinces().size() == first_before + target_owned);
	}

	/* `release_vassal` frees an existing vassal. */
	{
		CountryInstance* vassal = nullptr;
		for (CountryInstance& candidate : instance_manager->get_country_instance_manager().get_country_instances()) {
			if (candidate.exists() && &candidate != first_country && &candidate != second_country) {
				vassal = &candidate;
				break;
			}
		}
		REQUIRE(vassal != nullptr);
		vassal->set_overlord(first_country);
		first_country->add_vassal(*vassal);
		REQUIRE(vassal->get_overlord() == first_country);

		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string(
			memory::fmt::format("effect = {{ release_vassal = {} }}", vassal->get_identifier())
		);
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = corpus_body(parser);
		REQUIRE(body != nullptr);
		EffectScript script {};
		auto expect = script.expect_script();
		REQUIRE(expect(body));
		REQUIRE(script.parse_script(false, definition_manager));
		ScriptExecutionContext context {};
		context.this_scope = first_country;
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		REQUIRE(script.execute(context));
		CHECK(vassal->get_overlord() == nullptr);
	}

	/* `change_tag` moves the country's provinces (and identity) into the new tag. */
	{
		CountryInstance* const formable = instance_manager->get_country_instance_manager()
			.get_country_instance_by_identifier("GER");
		REQUIRE(formable != nullptr);
		REQUIRE(formable != first_country);
		const size_t owned_before = first_country->get_owned_provinces().size();
		REQUIRE(owned_before > 0);

		ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_string("effect = { change_tag = GER }");
		REQUIRE(parser.simple_parse());
		ast::NodeCPtr const body = corpus_body(parser);
		REQUIRE(body != nullptr);
		EffectScript script {};
		auto expect = script.expect_script();
		REQUIRE(expect(body));
		REQUIRE(script.parse_script(false, definition_manager));
		ScriptExecutionContext context {};
		context.this_scope = first_country;
		context.definition_manager = &definition_manager;
		context.instance_manager = instance_manager;
		REQUIRE(script.execute(context));

		CHECK(!first_country->exists());
		CHECK(formable->exists());
		CHECK(formable->get_owned_provinces().size() >= owned_before);
	}

	/* Regression: driving clock updates must run ScriptRuntime::tick without crashing (it previously
	 * read InstanceManager::definition_manager before that member was initialised). */
	for (int index = 0; index < 3; ++index) {
		game_manager.update_clock();
	}
}
