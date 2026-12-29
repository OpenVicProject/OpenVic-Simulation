#pragma once

#include "openvic-simulation/core/memory/String.hpp"
#include "openvic-simulation/core/memory/Vector.hpp"
#include "openvic-simulation/politics/IssueGroup.hpp"
#include "openvic-simulation/scripts/ConditionalWeight.hpp"
#include "openvic-simulation/scripts/EffectScript.hpp"
#include "openvic-simulation/scripts/ScriptExecutionContext.hpp"
#include "openvic-simulation/types/IdentifierRegistry.hpp"
#include "openvic-simulation/types/OrderedContainers.hpp"
#include "openvic-simulation/types/TypedIndices.hpp"

namespace OpenVic {
	struct CountryInstance;
	struct EventManager;
	struct IssueManager;

	struct Event : HasIdentifier {
		friend struct EventManager;

		enum struct event_type_t : uint8_t { COUNTRY, PROVINCE };

		struct EventOption {
			friend struct EventManager;
			friend struct Event;

		private:
			memory::string PROPERTY(name);
			EffectScript PROPERTY(effect);
			ConditionalWeightFactorMul PROPERTY(ai_chance);

			bool parse_scripts(DefinitionManager const& definition_manager);

		public:
			EventOption(std::string_view new_name, EffectScript&& new_effect, ConditionalWeightFactorMul&& new_ai_chance);
			EventOption(EventOption const&) = delete;
			EventOption(EventOption&&) = default;
			EventOption& operator=(EventOption const&) = delete;
			EventOption& operator=(EventOption&&) = delete;
		};

	private:
		/* Path of the events .txt this event was loaded from, relative to the dataloader root
		 * (e.g. "events/ACW.txt"). Used to group generated debug scripts by source file. */
		memory::string PROPERTY(source_file);
		memory::string PROPERTY(title);
		memory::string PROPERTY(description);
		memory::string PROPERTY(image);
		event_type_t PROPERTY(type);
		memory::string PROPERTY(news_title);
		memory::string PROPERTY(news_desc_long);
		memory::string PROPERTY(news_desc_medium);
		memory::string PROPERTY(news_desc_short);

		bool PROPERTY_CUSTOM_PREFIX(election, is);
		issue_group_t PROPERTY(election_issue_group);

		ConditionScript PROPERTY(trigger);
		ConditionalWeightTime PROPERTY(mean_time_to_happen);
		EffectScript PROPERTY(immediate);

		memory::vector<EventOption> SPAN_PROPERTY(options);

		bool parse_scripts(DefinitionManager const& definition_manager);

	public:
		const bool is_triggered_only;
		const bool is_major;
		const bool fire_only_once;
		const bool allows_multiple_instances;
		const bool is_news;

		Event(
			std::string_view new_identifier, std::string_view new_title, std::string_view new_description,
			std::string_view new_image, event_type_t new_type, bool new_triggered_only, bool new_major,
			bool new_fire_only_once, bool new_allows_multiple_instances, bool new_news, std::string_view new_news_title,
			std::string_view new_news_desc_long, std::string_view new_news_desc_medium, std::string_view new_news_desc_short,
			bool new_election, const issue_group_t new_election_issue_group, ConditionScript&& new_trigger,
			ConditionalWeightTime&& new_mean_time_to_happen, EffectScript&& new_immediate,
			memory::vector<EventOption>&& new_options, std::string_view new_source_file = {}
		);
		Event(Event&&) = default;
	};

	struct OnAction : HasIdentifier {
		using weight_map_t = ordered_map<Event const*, uint64_t>;

	private:
		weight_map_t PROPERTY(weighted_events);

	public:
		OnAction(std::string_view new_identifier, weight_map_t&& new_weighted_events);
		OnAction(OnAction&&) = default;
	};

	struct EventManager {
	private:
		IdentifierRegistry<Event> IDENTIFIER_REGISTRY(event);
		IdentifierRegistry<OnAction> IDENTIFIER_REGISTRY(on_action);

	public:
		EventManager();

		bool register_event(
			std::string_view identifier, std::string_view title, std::string_view description, std::string_view image,
			Event::event_type_t type, bool triggered_only, bool major, bool fire_only_once, bool allows_multiple_instances,
			bool news, std::string_view news_title, std::string_view news_desc_long, std::string_view news_desc_medium,
			std::string_view news_desc_short, bool election, const issue_group_t election_issue_group, ConditionScript&& trigger,
			ConditionalWeightTime&& mean_time_to_happen, EffectScript&& immediate, memory::vector<Event::EventOption>&& options,
			std::string_view source_file = {}
		);

		bool add_on_action(std::string_view identifier, OnAction::weight_map_t&& new_weighted_events);

		bool load_event_file(IssueManager const& issue_manager, ast::NodeCPtr root, std::string_view source_file = {});
		bool load_on_action_file(ast::NodeCPtr root);

		bool parse_scripts(DefinitionManager const& definition_manager);
	};

	/* Mutable per-session event scheduling state (queued, date-gated events and fire_only_once
	 * bookkeeping). This used to live on EventManager inside DefinitionManager, which made the
	 * immutable definition registry hold raw CountryInstance/ProvinceInstance pointers across game
	 * sessions; ScriptRuntime now owns one instance per session instead. */
	struct EventScheduler {
	private:
		memory::vector<QueuedEvent> scheduled_events;
		/* Small linear set of (event, country) pairs that have been fired; fire_only_once events are
		 * suppressed per country once present here. */
		memory::vector<std::pair<Event const*, country_index_t>> fired_once_events;

		[[nodiscard]] bool has_fired_once(Event const& event, country_index_t country_index) const;

	public:
		/* Queues an event to fire once its date is reached (effects use this via ScriptExecutionContext). */
		void queue_event(QueuedEvent const& queued_event);

		/* Fires every queued event due by the given date in FIFO order, running each event's immediate
		 * effects; events queued by those effects are appended with their own delay. `fire_only_once`
		 * events are suppressed per country. Returns the number of events fired. */
		size_t tick_event_queue(ScriptExecutionContext& base_context);

		/* Deterministic weighted pick of an on_action's event; nullptr when the action is empty. */
		Event const* pick_on_action_event(OnAction const& on_action, script_random_engine_t& random_engine) const;

		/* Rolls a random (non triggered-only) event for a country: evaluates its trigger, evaluates the
		 * mean-time-to-happen and queues the event if it fires. The roll is a deterministic triangular
		 * approximation: MTTH/2 + uniform(0, MTTH) days. */
		bool roll_mtth_event(Event const& event, ScriptExecutionContext& context);

		[[nodiscard]] size_t get_scheduled_event_count() const;
		[[nodiscard]] bool is_fire_once_event_fired(Event const& event, country_index_t country_index) const;
	};
}
