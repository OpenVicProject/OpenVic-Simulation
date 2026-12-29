#include "Event.hpp"

#include <charconv>
#include <system_error>
#include <utility>

#include <fmt/std.h>

#include "openvic-simulation/core/object/Timespan.hpp"
#include "openvic-simulation/country/CountryInstance.hpp"
#include "openvic-simulation/dataloader/NodeTools.hpp"
#include "openvic-simulation/politics/IssueManager.hpp"

using namespace OpenVic;
using namespace OpenVic::NodeTools;

Event::EventOption::EventOption(
	std::string_view new_name, EffectScript&& new_effect, ConditionalWeightFactorMul&& new_ai_chance
) : name { new_name }, effect { std::move(new_effect) }, ai_chance { std::move(new_ai_chance) } {}

bool Event::EventOption::parse_scripts(DefinitionManager const& definition_manager) {
	bool ret = true;
	ret &= effect.parse_script(false, definition_manager);
	ret &= ai_chance.parse_scripts(definition_manager);
	return ret;
}

Event::Event(
	std::string_view new_identifier, std::string_view new_title, std::string_view new_description,
	std::string_view new_image, event_type_t new_type, bool new_triggered_only, bool new_major, bool new_fire_only_once,
	bool new_allows_multiple_instances, bool new_news, std::string_view new_news_title, std::string_view new_news_desc_long,
	std::string_view new_news_desc_medium, std::string_view new_news_desc_short, bool new_election,
	const issue_group_t new_election_issue_group, ConditionScript&& new_trigger, ConditionalWeightTime&& new_mean_time_to_happen,
	EffectScript&& new_immediate, memory::vector<EventOption>&& new_options, std::string_view new_source_file
) : HasIdentifier { new_identifier }, source_file { new_source_file }, title { new_title }, description { new_description },
	image { new_image }, type { new_type }, news_title { new_news_title }, news_desc_long { new_news_desc_long },
	news_desc_medium { new_news_desc_medium }, news_desc_short { new_news_desc_short }, election { new_election },
	election_issue_group { new_election_issue_group }, trigger { std::move(new_trigger) },
	mean_time_to_happen { std::move(new_mean_time_to_happen) }, immediate { std::move(new_immediate) },
	options { std::move(new_options) }, is_triggered_only { new_triggered_only }, is_major { new_major },
	fire_only_once { new_fire_only_once }, allows_multiple_instances { new_allows_multiple_instances },
	is_news { new_news } {}

bool Event::parse_scripts(DefinitionManager const& definition_manager) {
	bool ret = true;
	ret &= trigger.parse_script(true, definition_manager);
	ret &= mean_time_to_happen.parse_scripts(definition_manager);
	ret &= immediate.parse_script(true, definition_manager);
	for (EventOption& option : options) {
		ret &= option.parse_scripts(definition_manager);
	}
	return ret;
}

OnAction::OnAction(std::string_view new_identifier, weight_map_t&& new_weighted_events)
	: HasIdentifier { new_identifier }, weighted_events { std::move(new_weighted_events) } {}

EventManager::EventManager() {
	// Default total vanilla events is 1064
	events.reserve(1064);
}

bool EventManager::register_event(
	std::string_view identifier, std::string_view title, std::string_view description, std::string_view image,
	Event::event_type_t type, bool triggered_only, bool major, bool fire_only_once, bool allows_multiple_instances, bool news,
	std::string_view news_title, std::string_view news_desc_long, std::string_view news_desc_medium,
	std::string_view news_desc_short, bool election, const issue_group_t election_issue_group, ConditionScript&& trigger,
	ConditionalWeightTime&& mean_time_to_happen, EffectScript&& immediate, memory::vector<Event::EventOption>&& options,
	std::string_view source_file
) {
	if (identifier.empty()) {
		spdlog::error_s("Invalid event ID - empty!");
		return false;
	}
	if (title.empty()) {
		spdlog::warn_s("Event with ID {} has no title!", identifier);
	}
	if (description.empty()) {
		spdlog::warn_s("Event with ID {} has no description!", identifier);
	}
	if (options.empty()) {
		spdlog::error_s("No options specified for event with ID {}", identifier);
		return false;
	}
	if (election && std::holds_alternative<std::monostate>(election_issue_group)) {
		spdlog::warn_s("Event with ID {} is an election event but has no issue group!", identifier);
	} else if (!election) {
		std::visit([identifier](auto&& arg) {
			using T = std::decay_t<decltype(arg)>; // Get the clean type
			
			if constexpr (std::is_same_v<T, std::reference_wrapper<const PartyPolicyGroup>>) {
				spdlog::warn_s(
					"Event with ID {} is not an election event but has party policy group {}!",
					identifier, arg
				);
			} else if constexpr (std::is_same_v<T, std::reference_wrapper<const ReformGroup>>) {
				spdlog::warn_s(
					"Event with ID {} is not an election event but has reform group {}!",
					identifier, arg
				);
			} else if constexpr (!std::is_same_v<T, std::monostate>){
				spdlog::error_s(
					"Event with ID {} is not an election event but has unknown issue group {}!",
					identifier, arg
				);
			}
		}, election_issue_group);
	}
	if (news) {
		if (news_desc_long.empty() || news_desc_medium.empty() || news_desc_short.empty()) {
			spdlog::warn_s(
				"Event with ID {} is a news event but doesn't have long, medium and short descriptions!", identifier
			);
		}
	} else {
		if (!news_title.empty() || !news_desc_long.empty() || !news_desc_medium.empty() || !news_desc_short.empty()) {
			spdlog::warn_s("Event with ID {} is not a news event but has news strings specified!", identifier);
		}
	}

	for (Event::EventOption const& option : options) {
		if (option.name.empty()) {
			spdlog::warn_s("Event with ID {} has an option with no name!", identifier);
		}
	}

	// TODO - error if is_triggered_only with triggers or MTTH defined

	return events.emplace_item(
		identifier,
		duplicate_warning_callback,
		identifier, title, description, image, type, triggered_only, major, fire_only_once, allows_multiple_instances, news,
		news_title, news_desc_long, news_desc_medium, news_desc_short, election, election_issue_group, std::move(trigger),
		std::move(mean_time_to_happen), std::move(immediate), std::move(options), source_file
	);
}

bool EventManager::add_on_action(std::string_view identifier, OnAction::weight_map_t&& weighted_events) {
	if (identifier.empty()) {
		spdlog::error_s("Invalid on_action identifier - empty!");
		return false;
	}

	return on_actions.emplace_item(
		identifier,
		identifier, std::move(weighted_events)
	);
}

bool EventManager::load_event_file(IssueManager const& issue_manager, ast::NodeCPtr root, std::string_view source_file) {
	return expect_dictionary_reserve_length(
		events,
		[this, &issue_manager, source_file](std::string_view key, ast::NodeCPtr value) -> bool {
			using enum scope_type_t;

			Event::event_type_t type;
			scope_type_t initial_scope;

			if (key == "country_event") {
				type = Event::event_type_t::COUNTRY;
				initial_scope = COUNTRY;
			} else if (key == "province_event") {
				type = Event::event_type_t::PROVINCE;
				initial_scope = PROVINCE;
			} else {
				spdlog::error_s("Invalid event type: {}", key);
				return false;
			}

			std::string_view identifier, title, description, image, news_title, news_desc_long, news_desc_medium,
				news_desc_short;
			bool triggered_only = false, major = false, fire_only_once = false, allows_multiple_instances = false,
				news = false, election = false;
			issue_group_t election_issue_group;
			ConditionScript trigger { initial_scope, COUNTRY, NO_SCOPE };
			ConditionalWeightTime mean_time_to_happen { initial_scope, COUNTRY, NO_SCOPE };
			EffectScript immediate;

			// Ensures that if ever multithreaded, only one vector is used per thread
			// Else acts like static
			thread_local memory::vector<Event::EventOption> options;
			// Default max vanilla options is 5
			options.clear();
			options.reserve(2);

			bool ret = expect_dictionary_keys(
				"id", ONE_EXACTLY, expect_identifier(assign_variable_callback(identifier)),
				"title", ONE_EXACTLY, expect_identifier_or_string(assign_variable_callback(title)),
				"desc", ONE_EXACTLY, expect_identifier_or_string(assign_variable_callback(description)),
				"picture", ZERO_OR_ONE, expect_identifier_or_string(assign_variable_callback(image), true),
				"is_triggered_only", ZERO_OR_ONE, expect_bool(assign_variable_callback(triggered_only)),
				"major", ZERO_OR_ONE, expect_bool(assign_variable_callback(major)),
				"fire_only_once", ZERO_OR_ONE, expect_bool(assign_variable_callback(fire_only_once)),
				"allow_multiple_instances", ZERO_OR_ONE, expect_bool(assign_variable_callback(allows_multiple_instances)),
				"news", ZERO_OR_ONE, expect_bool(assign_variable_callback(news)),
				"news_title", ZERO_OR_ONE, expect_identifier_or_string(assign_variable_callback(news_title)),
				"news_desc_long", ZERO_OR_ONE, expect_identifier_or_string(assign_variable_callback(news_desc_long)),
				"news_desc_medium", ZERO_OR_ONE, expect_identifier_or_string(assign_variable_callback(news_desc_medium)),
				"news_desc_short", ZERO_OR_ONE, expect_identifier_or_string(assign_variable_callback(news_desc_short)),
				"election", ZERO_OR_ONE, expect_bool(assign_variable_callback(election)),
				"issue_group", ZERO_OR_ONE, issue_manager.expect_base_issue_group_identifier(assign_variable_callback(election_issue_group)),
				"option", ONE_OR_MORE, [initial_scope](ast::NodeCPtr node) -> bool {
					std::string_view name;
					EffectScript effect;
					ConditionalWeightFactorMul ai_chance {
						initial_scope,
						COUNTRY,
						COUNTRY
					};

					bool ret = expect_dictionary_keys_and_default(
						key_value_success_callback, /* Option effects, passed to the EffectScript below */
						"name", ONE_EXACTLY, expect_identifier_or_string(assign_variable_callback(name)),
						"ai_chance", ZERO_OR_ONE, ai_chance.expect_conditional_weight()
					)(node);

					ret &= effect.expect_script()(node);

					options.emplace_back(name, std::move(effect), std::move(ai_chance));
					return ret;
				},
				"trigger", ZERO_OR_ONE, trigger.expect_script(),
				"mean_time_to_happen", ZERO_OR_ONE, mean_time_to_happen.expect_conditional_weight(),
				"immediate", ZERO_OR_MORE, immediate.expect_script()
			)(value);

			ret &= register_event(
				identifier, title, description, image, type, triggered_only, major, fire_only_once, allows_multiple_instances,
				news, news_title, news_desc_long, news_desc_medium, news_desc_short, election, election_issue_group,
				std::move(trigger), std::move(mean_time_to_happen), std::move(immediate), std::move(options), source_file
			);
			return ret;
		}
	)(root);
}

bool EventManager::load_on_action_file(ast::NodeCPtr root) {
	bool ret = expect_dictionary([this](std::string_view identifier, ast::NodeCPtr node) -> bool {
		OnAction::weight_map_t weighted_events;
		bool ret = expect_dictionary_reserve_length(
			weighted_events,
			[this, &identifier, &weighted_events](std::string_view weight_str, ast::NodeCPtr event_node) -> bool {
				bool ret = false;
				uint64_t weight;
				std::from_chars_result result = string_to_uint64(weight_str, weight);
				ret = result.ec == std::errc{};
				if (!ret) {
					spdlog::error_s("Invalid weight {} on action {}", weight_str, identifier);
					return ret;
				}

				Event const* event = nullptr;
				ret &= expect_event_identifier(assign_variable_callback_pointer(event))(event_node);

				if (event != nullptr) {
					ret &= map_callback(weighted_events, event)(weight);
				} else if (ast::FlatValue const* event_name = dryad::node_try_cast<ast::FlatValue>(event_node); event_name && event_name->value()) {
					spdlog::warn_s(
						"Non-existing event {} loaded on action {} with weight {}!",
						event_name->value().view(), identifier, weight
					);
				}

				return ret;
			}
		)(node);
		ret &= add_on_action(identifier, std::move(weighted_events));
		return ret;
	})(root);
	on_actions.lock();
	return ret;
}

bool EventManager::parse_scripts(DefinitionManager const& definition_manager) {
	bool ret = true;
	for (Event& event : events.get_items()) {
		ret &= event.parse_scripts(definition_manager);
	}
	return ret;
}

void EventScheduler::queue_event(QueuedEvent const& queued_event) {
	scheduled_events.push_back(queued_event);
}

size_t EventScheduler::get_scheduled_event_count() const {
	return scheduled_events.size();
}

bool EventScheduler::is_fire_once_event_fired(Event const& event, country_index_t country_index) const {
	return has_fired_once(event, country_index);
}

bool EventScheduler::has_fired_once(Event const& event, country_index_t country_index) const {
	for (std::pair<Event const*, country_index_t> const& entry : fired_once_events) {
		if (entry.first == &event && entry.second == country_index) {
			return true;
		}
	}
	return false;
}

Event const* EventScheduler::pick_on_action_event(
	OnAction const& on_action, script_random_engine_t& random_engine
) const {
	uint64_t total_weight = 0;
	for (std::pair<Event const* const, uint64_t> const& weighted_event : on_action.get_weighted_events()) {
		total_weight += weighted_event.second;
	}
	if (total_weight == 0) {
		return nullptr;
	}

	uint64_t roll = random_engine() % total_weight;
	for (std::pair<Event const* const, uint64_t> const& weighted_event : on_action.get_weighted_events()) {
		if (roll < weighted_event.second) {
			return weighted_event.first;
		}
		roll -= weighted_event.second;
	}
	return nullptr;
}

size_t EventScheduler::tick_event_queue(ScriptExecutionContext& base_context) {
	memory::vector<QueuedEvent> pending = std::move(scheduled_events);
	scheduled_events.clear();
	size_t fired = 0;

	for (QueuedEvent const& queued : pending) {
		if (queued.event == nullptr) {
			continue;
		}
		if (queued.date > base_context.date) {
			scheduled_events.push_back(queued);
			continue;
		}

		country_index_t country_index { 0 };
		if (CountryInstance* const* country = std::get_if<CountryInstance*>(&queued.scope);
			country != nullptr && *country != nullptr) {
			country_index = (*country)->index;
		}
		if (queued.event->fire_only_once && has_fired_once(*queued.event, country_index)) {
			continue;
		}

		ScriptExecutionContext context = base_context;
		context.this_scope = queued.scope;
		context.queued_events.clear();
		queued.event->get_immediate().execute(context);
		for (QueuedEvent const& nested : context.queued_events) {
			scheduled_events.push_back(nested);
		}

		if (queued.event->fire_only_once) {
			fired_once_events.emplace_back(queued.event, country_index);
		}
		++fired;
	}
	return fired;
}

bool EventScheduler::roll_mtth_event(Event const& event, ScriptExecutionContext& context) {
	if (event.is_triggered_only) {
		return false;
	}
	CountryInstance* const country = context.get_this_country();
	if (country == nullptr) {
		return false;
	}
	if (event.fire_only_once && has_fired_once(event, country->index)) {
		return false;
	}

	ScriptEvaluationContext const evaluation = context.as_evaluation_context();
	if (!event.get_trigger().is_empty() && !event.get_trigger().evaluate(evaluation)) {
		return false;
	}

	fixed_point_t months = event.get_mean_time_to_happen().evaluate(evaluation);
	if (months <= fixed_point_t { 0 }) {
		months = fixed_point_t { 1 };
	}
	const uint64_t mtth_days = static_cast<uint64_t>(months * 30);

	uint64_t days = mtth_days / 2;
	if (context.random_engine != nullptr && mtth_days > 0) {
		days += (*context.random_engine)() % (mtth_days + 1);
	}

	queue_event(
		QueuedEvent { &event, context.this_scope, context.date + Timespan::from_days(static_cast<Timespan::value_t>(days)) }
	);
	return true;
}
