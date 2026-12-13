#include "ScriptToJs.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

#include <fmt/base.h>
#include <fmt/format.h>

#include <dryad/node.hpp>

#include <openvic-dataloader/v2script/AbstractSyntaxTree.hpp>
#include <openvic-dataloader/v2script/Parser.hpp>

#include <openvic-simulation/DefinitionManager.hpp>
#include <openvic-simulation/GameManager.hpp>
#include <openvic-simulation/misc/Decision.hpp>
#include <openvic-simulation/misc/Event.hpp>
#include <openvic-simulation/scripts/Condition.hpp>
#include <openvic-simulation/scripts/Effect.hpp>
#include <openvic-simulation/scripts/ScriptCodeGenerator.hpp>

namespace fs = std::filesystem;
using namespace OpenVic;

namespace {
	/* Iterates the `key = value` statements of a whole file (`ast::FileTree`). */
	template<typename _Entry>
	bool for_each_file_entry(ast::FileTree const* file_tree, _Entry&& entry) {
		if (file_tree == nullptr) {
			return false;
		}
		bool ret = true;
		for (ast::Statement const* statement : file_tree->statements()) {
			dryad::visit_node(
				statement,
				[&ret, &entry](ast::AssignStatement const* assign) {
					const ast::FlatValue* const key = dryad::node_try_cast<ast::FlatValue>(assign->left());
					if (key == nullptr || !key->value()) {
						ret = false;
						return;
					}
					ret &= entry(key->value().view(), assign->right());
				},
				[](ast::ValueStatement const*) {}
			);
		}
		return ret;
	}

	/* Walks the `key = value` statements of a dictionary node in script order. */
	template<typename _Entry>
	bool for_each_dictionary_entry(ast::NodeCPtr node, _Entry&& entry) {
		const ast::ListValue* const list = dryad::node_try_cast<ast::ListValue>(node);
		if (list == nullptr) {
			return false;
		}
		bool ret = true;
		for (ast::Statement const* statement : list->statements()) {
			dryad::visit_node(
				statement,
				[&ret, &entry](ast::AssignStatement const* assign) {
					const ast::FlatValue* const key = dryad::node_try_cast<ast::FlatValue>(assign->left());
					if (key == nullptr || !key->value()) {
						ret = false;
						return;
					}
					ret &= entry(key->value().view(), assign->right());
				},
				[](ast::ValueStatement const*) {}
			);
		}
		return ret;
	}

	ast::NodeCPtr find_entry(ast::NodeCPtr node, std::string_view wanted) {
		ast::NodeCPtr result = nullptr;
		for_each_dictionary_entry(node, [&result, wanted](std::string_view key, ast::NodeCPtr value) -> bool {
			if (key == wanted && result == nullptr) {
				result = value;
			}
			return true;
		});
		return result;
	}

	/* Collects every value of a key that may appear multiple times (`immediate`, `option`). */
	memory::vector<ast::NodeCPtr> find_all_entries(ast::NodeCPtr node, std::string_view wanted) {
		memory::vector<ast::NodeCPtr> result;
		for_each_dictionary_entry(node, [&result, wanted](std::string_view key, ast::NodeCPtr value) -> bool {
			if (key == wanted) {
				result.emplace_back(value);
			}
			return true;
		});
		return result;
	}

	std::string sanitise_identifier(std::string_view text) {
		std::string result;
		result.reserve(text.size());
		for (const char character : text) {
			const bool is_word = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
				|| (character >= '0' && character <= '9') || character == '_';
			result.push_back(is_word ? character : '_');
		}
		if (result.empty() || (result.front() >= '0' && result.front() <= '9')) {
			result.insert(result.begin(), '_');
		}
		return result;
	}

	std::string_view as_text(ast::NodeCPtr node) {
		const ast::FlatValue* const flat = dryad::node_try_cast<ast::FlatValue>(node);
		if (flat == nullptr || !flat->value()) {
			return {};
		}
		return flat->value().view();
	}
}

namespace {
	using enum scope_type_t;

	struct converter_t {
		DefinitionManager const& definition_manager;
		std::string output;
		size_t warnings = 0;

		explicit converter_t(DefinitionManager const& new_definition_manager)
			: definition_manager { new_definition_manager } {}

		void append_line(std::string_view line) {
			output.append(line);
			output.push_back('\n');
		}

		/* Emits `function <name>(scope) { return <condition>; }`. */
		bool emit_condition_script(
			std::string_view name, std::string_view comment, ast::NodeCPtr node, scope_type_t scope
		) {
			ConditionScript script { scope, scope, NO_SCOPE };
			bool ok = script.expect_script()(node);
			ok = ok && script.parse_script(false, definition_manager);
			append_line("");
			append_line(fmt::format("// {}", comment));
			if (!ok || script.is_empty()) {
				++warnings;
				append_line(fmt::format("// (not convertible: {})", comment));
				return false;
			}
			append_line(fmt::format(
				"function {}(scope) {{ return {}; }}", name,
				ScriptCodeGenerator::generate_condition(script.get_condition_root())
			));
			return true;
		}

		/* Emits `function <name>(scope) { <effects> }`. */
		bool emit_effect_script(
			std::string_view name, std::string_view comment, ast::NodeCPtr node, scope_type_t scope
		) {
			EffectScript script { scope };
			bool ok = script.expect_script()(node);
			ok = ok && script.parse_script(false, definition_manager);
			append_line("");
			append_line(fmt::format("// {}", comment));
			if (!ok || script.get_effect_root().empty()) {
				++warnings;
				append_line(fmt::format("// (not convertible: {})", comment));
				return false;
			}
			append_line(fmt::format("function {}(scope) {{", name));
			const memory::string statements = ScriptCodeGenerator::generate_effect_script(script.get_effect_root());
			const std::string_view statements_view { statements };
			size_t start = 0;
			while (start <= statements_view.size()) {
				const size_t newline = statements_view.find('\n', start);
				const std::string_view line = newline == std::string_view::npos
					? statements_view.substr(start)
					: statements_view.substr(start, newline - start);
				if (!line.empty()) {
					append_line(fmt::format("  {}", line));
				}
				if (newline == std::string_view::npos) {
					break;
				}
				start = newline + 1;
			}
			append_line("}");
			return true;
		}

		void convert_decision(std::string_view identifier, ast::NodeCPtr body) {
			const std::string base = "decision_" + sanitise_identifier(identifier);
			append_line("");
			append_line(fmt::format("// ---- decision {} ----", identifier));
			if (ast::NodeCPtr const potential = find_entry(body, "potential"); potential != nullptr) {
				emit_condition_script(base + "_potential", "potential", potential, COUNTRY);
			}
			if (ast::NodeCPtr const allow = find_entry(body, "allow"); allow != nullptr) {
				emit_condition_script(base + "_allow", "allow", allow, COUNTRY);
			}
			if (ast::NodeCPtr const ai_will_do = find_entry(body, "ai_will_do"); ai_will_do != nullptr) {
				emit_condition_script(base + "_ai_will_do", "ai_will_do (`factor` ignored)", ai_will_do, COUNTRY);
			}
			if (ast::NodeCPtr const effect = find_entry(body, "effect"); effect != nullptr) {
				emit_effect_script(base + "_effect", "effect", effect, COUNTRY);
			}
		}

		void convert_event(
			std::string_view identifier, ast::NodeCPtr body, scope_type_t scope, std::string_view kind
		) {
			const std::string base =
				fmt::format("event_{}_{}", sanitise_identifier(kind), sanitise_identifier(identifier));
			append_line("");
			append_line(fmt::format("// ---- {} {} ----", kind, identifier));

			if (ast::NodeCPtr const trigger = find_entry(body, "trigger"); trigger != nullptr) {
				emit_condition_script(base + "_trigger", "trigger", trigger, scope);
			}
			if (ast::NodeCPtr const mtth = find_entry(body, "mean_time_to_happen"); mtth != nullptr) {
				const memory::vector<ast::NodeCPtr> modifiers = find_all_entries(mtth, "modifier");
				for (size_t index = 0; index < modifiers.size(); ++index) {
					/* `factor` is tolerated by the condition parser at the top of a modifier block. */
					emit_condition_script(
						fmt::format("{}_mtth_modifier_{}", base, index),
						fmt::format("mean_time_to_happen modifier {} (`factor` ignored)", index), modifiers[index],
						scope
					);
				}
			}
			const memory::vector<ast::NodeCPtr> immediates = find_all_entries(body, "immediate");
			for (size_t index = 0; index < immediates.size(); ++index) {
				emit_effect_script(
					fmt::format("{}_immediate_{}", base, index), fmt::format("immediate {}", index), immediates[index],
					scope
				);
			}
			const memory::vector<ast::NodeCPtr> options = find_all_entries(body, "option");
			for (size_t index = 0; index < options.size(); ++index) {
				/* Option bodies mix `name`/`ai_chance` with effect statements; the effect parser treats
				 * those as ignorable metadata keys, exactly like the event loader does. */
				std::string_view name_hint = "option";
				if (const std::string_view option_name = as_text(find_entry(options[index], "name"));
					!option_name.empty()) {
					name_hint = option_name;
				}
				emit_effect_script(
					fmt::format("{}_{}", base, sanitise_identifier(name_hint)),
					fmt::format("option {} ({})", index, name_hint), options[index], scope
				);
			}
		}

		bool convert_file(fs::path const& path) {
			ovdl::v2script::Parser parser = ovdl::v2script::Parser::from_file(path);
			if (!parser.simple_parse() || parser.get_file_node() == nullptr) {
				fmt::println(stderr, "error: could not parse {}", path.string());
				return false;
			}
			ast::FileTree const* const file_tree = parser.get_file_node();
			append_line(fmt::format("// Generated from {} by `openvic-simulation.headless script-to-js`.", path.string()));
			append_line("// Requires the `OV` host bindings (ScriptEngine); see reports/scripting_api_design.md.");
			bool converted = false;
			const bool ret =
				for_each_file_entry(file_tree, [this, &converted](std::string_view key, ast::NodeCPtr value) -> bool {
					if (key == "political_decisions" || key == "decisions") {
						converted = true;
						return for_each_dictionary_entry(value, [this](std::string_view id, ast::NodeCPtr body) -> bool {
							convert_decision(id, body);
							return true;
						});
					}
					if (key == "country_event" || key == "province_event" || key == "event") {
						converted = true;
						const scope_type_t scope = key == "province_event" ? PROVINCE : COUNTRY;
						/* Vanilla event files hold one `country_event = { id = ... }` block per event, so
						 * the value is the event body; a nested id-keyed form is accepted as well. */
						if (const std::string_view id = as_text(find_entry(value, "id")); !id.empty()) {
							convert_event(id, value, scope, key);
							return true;
						}
						return for_each_dictionary_entry(
							value,
							[this, scope, key](std::string_view id, ast::NodeCPtr body) -> bool {
								convert_event(id, body, scope, key);
								return true;
							}
						);
					}
					return true;
				});
			if (!converted) {
				fmt::println(stderr, "error: {} has no events or decisions at the top level", path.string());
				return false;
			}
			return ret;
		}
	};


	std::string_view scope_name(scope_type_t scope) {
		using enum scope_type_t;
		switch (scope) {
		case NO_SCOPE: return "-";
		case POP: return "pop";
		case PROVINCE: return "province";
		case STATE: return "state";
		case COUNTRY: return "country";
		case THIS: return "THIS";
		case FROM: return "FROM";
		default: return "?";
		}
	}

	std::string type_name(value_type_t type) {
		std::ostringstream stream;
		stream << type;
		return stream.str();
	}

	std::string identifier_name(identifier_type_t type) {
		if (type == identifier_type_t::NO_IDENTIFIER) {
			return "-";
		}
		std::ostringstream stream;
		stream << type;
		return stream.str();
	}

	std::string_view parameter_type_name(effect_parameter_type_t type) {
		using enum effect_parameter_type_t;
		switch (type) {
		case ANY: return "any";
		case IDENTIFIER: return "identifier";
		case INTEGER: return "integer";
		case REAL: return "real";
		case BOOLEAN: return "boolean";
		}
		return "?";
	}
}


namespace {
	/* Registry-driven API reference: wiki-style tables generated from the loaded managers, so they
	 * cannot drift from the implementation. */
	bool write_api_reference(DefinitionManager const& definition_manager, fs::path const& out_path) {
		std::ofstream out { out_path, std::ios::trunc };
		if (!out) {
			fmt::println(stderr, "error: cannot write {}", out_path.string());
			return false;
		}
		ConditionManager const& condition_manager =
			definition_manager.get_script_manager().get_condition_manager();
		EffectManager const& effect_manager = definition_manager.get_script_manager().get_effect_manager();

		out << "# OpenVic script API: conditions\n\n";
		out << "Generated from the loaded registries. `evaluator` reports whether a native evaluator exists;\n";
		out << "group conditions are dispatched by the interpreter (`NOT`/`OR`/`AND`/`THIS`/`FROM` plus the\n";
		out << "scope links); a scope link with no collector logs a warning and evaluates to false.\n\n";
		/* The table bodies are registry data: game identifiers (country tags, trigger names) are not
		 * prose and must not be spell-checked. Markdown has no comment syntax of its own, so the
		 * generated file uses HTML comments, which typo tooling can be configured to honour. */
		out << "<!-- spellchecker:off -->\n\n";
		out << "| identifier | value type | scope | scope change | key identifier | value identifier | evaluator |\n";
		out << "|---|---|---|---|---|---|---|\n";
		for (Condition const& condition : condition_manager.get_conditions()) {
			out << fmt::format(
				"| `{}` | {} | {} | {} | {} | {} | {} |\n", condition.get_identifier(),
				type_name(condition.value_type), scope_name(condition.scope), scope_name(condition.scope_change),
				identifier_name(condition.key_identifier_type), identifier_name(condition.value_identifier_type),
				condition.value_type == value_type_t::GROUP
					? "group dispatch"
					: (condition.evaluator != nullptr ? "yes" : "no")
			);
		}
		out << "<!-- spellchecker:on -->\n";
		out << "\nKeys imported from other registries (each becomes its own keyword): country tags,\n";
		out << "technologies, inventions, ideologies, reform groups, reforms, party policies, pop types,\n";
		out << "goods, province ids, regions, cultures, religions, continents, terrain, crimes, buildings,\n";
		out << "national values.\n";

		out << "\n# OpenVic script API: effects\n\n";
		out << "`scope change` marks scope-link effects: the body runs in the linked scope. `parameters` is\n";
		out << "the schema that parse-time validation enforces.\n\n";
		out << "<!-- spellchecker:off -->\n\n";
		out << "| identifier | scope | scope change | parameters |\n";
		out << "|---|---|---|---|\n";
		for (Effect const& effect : effect_manager.get_effects()) {
			std::string parameters;
			for (EffectParameter const& parameter : effect.get_parameters()) {
				if (!parameters.empty()) {
					parameters += ", ";
				}
				parameters += fmt::format(
					"`{}`{}{}", parameter.name,
					parameter.type == effect_parameter_type_t::ANY
						? ""
						: fmt::format(":{}", parameter_type_name(parameter.type)),
					parameter.required ? " (required)" : ""
				);
			}
			out << fmt::format(
				"| `{}` | {} | {} | {} |\n", effect.get_identifier(), scope_name(effect.scope),
				scope_name(effect.scope_change), parameters.empty() ? "-" : parameters
			);
		}
		out << "<!-- spellchecker:on -->\n";
		out << "\nScope links are exposed to JavaScript as `OV.scope`/`OV.scopeAll` (conditions) and\n";
		out << "`OV.eScope` (effects); scalar conditions go through `OV.c`, scalar effects through `OV.e`.\n";
		return true;
	}


	size_t count_txt_files(fs::path const& directory) {
		if (!fs::exists(directory)) {
			return 0;
		}
		size_t count = 0;
		for (fs::directory_entry const& entry : fs::directory_iterator { directory }) {
			if (entry.is_regular_file() && entry.path().extension() == ".txt") {
				++count;
			}
		}
		return count;
	}

	void print_stats(DefinitionManager const& definition_manager, fs::path const& base_dir) {
		const DecisionManager& decision_manager = definition_manager.get_decision_manager();
		const EventManager& event_manager = definition_manager.get_event_manager();
		size_t country_events = 0;
		size_t province_events = 0;
		for (Event const& event : event_manager.get_events()) {
			if (event.get_type() == Event::event_type_t::PROVINCE) {
				++province_events;
			} else {
				++country_events;
			}
		}
		fmt::println("base directory: {}", base_dir.string());
		fmt::println(
			"decisions: {} files on disk, {} decisions loaded", count_txt_files(base_dir / "decisions"),
			decision_manager.get_decisions().size()
		);
		fmt::println(
			"events: {} files on disk, {} events loaded ({} country, {} province)",
			count_txt_files(base_dir / "events"), event_manager.get_events().size(), country_events, province_events
		);
		fmt::println(
			"registries: {} conditions, {} effects",
			definition_manager.get_script_manager().get_condition_manager().get_conditions().size(),
			definition_manager.get_script_manager().get_effect_manager().get_effects().size()
		);
	}

	void print_help(std::string_view program_name) {
		fmt::println("Usage: {} script-to-js [options]", program_name);
		fmt::println("  -b, --base-dir <path>  Victoria II install directory (defaults to $VIC2_DIR).");
		fmt::println("  -f, --file <path>      Event/decision script to convert (repeatable).");
		fmt::println("  -o, --out <path>       Write generated JavaScript here (default: stdout).");
		fmt::println("      --docs <path>      Write the generated condition/effect API reference (Markdown).");
		fmt::println("      --stats            Print what the loader read from the install, then exit.");
		fmt::println("  -v, --verbose          Keep loader log output on stdout.");
		fmt::println("  -h, --help             Print this message.");
	}
}


int OpenVic::headless::run_script_to_js(int argc, char const* const* argv) {
	const std::string_view program_name = argc > 0 ? argv[0] : "<program>";
	fs::path base_dir;
	memory::vector<fs::path> files;
	std::optional<fs::path> out_path;
	std::optional<fs::path> docs_path;
	bool want_stats = false;
	bool verbose = false;

	for (int index = 2; index < argc; ++index) {
		const std::string_view argument = argv[index];
		const auto next_value = [&index, argc, argv]() -> std::optional<std::string_view> {
			if (index + 1 < argc) {
				++index;
				return std::string_view { argv[index] };
			}
			return std::nullopt;
		};
		if (argument == "-h" || argument == "--help") {
			print_help(program_name);
			return 0;
		} else if (argument == "-b" || argument == "--base-dir") {
			const std::optional<std::string_view> value = next_value();
			if (!value) {
				fmt::println(stderr, "error: {} needs a path", argument);
				return 2;
			}
			base_dir = *value;
		} else if (argument == "-f" || argument == "--file") {
			const std::optional<std::string_view> value = next_value();
			if (!value) {
				fmt::println(stderr, "error: {} needs a path", argument);
				return 2;
			}
			files.emplace_back(fs::path { *value });
		} else if (argument == "-o" || argument == "--out") {
			const std::optional<std::string_view> value = next_value();
			if (!value) {
				fmt::println(stderr, "error: {} needs a path", argument);
				return 2;
			}
			out_path = fs::path { *value };
		} else if (argument == "--docs") {
			const std::optional<std::string_view> value = next_value();
			if (!value) {
				fmt::println(stderr, "error: {} needs a path", argument);
				return 2;
			}
			docs_path = fs::path { *value };
		} else if (argument == "--stats") {
			want_stats = true;
		} else if (argument == "-v" || argument == "--verbose") {
			verbose = true;
		} else {
			fmt::println(stderr, "error: unknown argument {}", argument);
			print_help(program_name);
			return 2;
		}
	}

	if (base_dir.empty()) {
		if (char const* const env = std::getenv("VIC2_DIR"); env != nullptr && *env != '\0') {
			base_dir = env;
		}
	}
	if (base_dir.empty()) {
		fmt::println(stderr, "error: no Victoria II directory given (use -b/--base-dir or VIC2_DIR)");
		return 2;
	}
	if (!want_stats && files.empty() && !docs_path) {
		fmt::println(stderr, "error: nothing to do (pass --file, --docs or --stats)");
		print_help(program_name);
		return 2;
	}

	GameManager game_manager { []() {}, nullptr, nullptr };
	/* Keep stdout for the generated JavaScript: loader chatter only with --verbose. */
	spdlog::set_level(verbose ? spdlog::level::info : spdlog::level::err);
	if (!game_manager.set_base_path(Dataloader::path_vector_t { base_dir })) {
		fmt::println(stderr, "error: cannot use {} as a Victoria II directory", base_dir.string());
		return 1;
	}
	if (!game_manager.load_definitions(
			[](std::string_view, Dataloader::locale_t, std::string_view) -> bool {
				return true;
			}
		)) {
		fmt::println(stderr, "error: failed to load definitions from {}", base_dir.string());
		return 1;
	}
	DefinitionManager const& definition_manager = game_manager.get_definition_manager();

	if (want_stats) {
		print_stats(definition_manager, base_dir);
	}

	bool ret = true;
	if (docs_path) {
		ret &= write_api_reference(definition_manager, *docs_path);
		if (ret) {
			fmt::println(stderr, "wrote API reference to {}", docs_path->string());
		}
	}
	if (!files.empty()) {
		converter_t converter { definition_manager };
		for (fs::path const& file : files) {
			ret &= converter.convert_file(file);
		}
		if (converter.warnings > 0) {
			fmt::println(
				stderr, "{} script parts could not be converted (marked in the output)", converter.warnings
			);
		}
		if (out_path) {
			std::ofstream out { *out_path, std::ios::trunc };
			if (!out) {
				fmt::println(stderr, "error: cannot write {}", out_path->string());
				return 1;
			}
			out << converter.output;
		} else {
			fmt::print("{}", converter.output);
		}
	}
	return ret ? 0 : 1;
}

