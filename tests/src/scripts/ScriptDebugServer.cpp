#include "openvic-simulation/DefinitionManager.hpp"
#include "openvic-simulation/misc/Decision.hpp"
#include "openvic-simulation/misc/Event.hpp"
#include "openvic-simulation/scripts/ScriptEngine.hpp"

#include <string_view>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <openvic-dataloader/v2script/Parser.hpp>

#include <snitch/snitch_macros_check.hpp>
#include <snitch/snitch_macros_test_case.hpp>

using namespace OpenVic;

#ifdef OPENVIC_SCRIPTING_QUICKJS

namespace {
	constexpr std::uint16_t debug_test_port = 59229;

	/* Decision/event scripts keep AST node pointers until `parse_scripts` runs, so the parsers have to
	 * outlive the load calls (the Dataloader does the same by caching every defines parser). */
	struct decision_source_t {
		memory::vector<ovdl::v2script::Parser> parsers;

		bool load(DefinitionManager& definition_manager, std::string_view text, std::string_view source_file) {
			parsers.emplace_back(ovdl::v2script::Parser::from_string(text));
			ovdl::v2script::Parser& parser = parsers.back();
			if (!parser.simple_parse()) {
				return false;
			}
			return definition_manager.get_decision_manager().load_decision_file(parser.get_file_node(), source_file);
		}
	};

	/* A DefinitionManager with the registries the script parsers need, ready for a decision fixture. */
	bool setup_definition_manager(DefinitionManager& definition_manager) {
		return definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager)
			&& definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager);
	}
}

TEST_CASE("ScriptEngine publishes one script per decisions/events .txt", "[ScriptEngine][JS]") {
	DefinitionManager definition_manager {};
	REQUIRE(setup_definition_manager(definition_manager));

	decision_source_t source;
	REQUIRE(source.load(
		definition_manager,
		"political_decisions = { cdp_first = { potential = { always = yes } allow = { always = yes } "
		"effect = { set_country_flag = cdp_first_flag } } }",
		"decisions/cdp_test.txt"
	));
	REQUIRE(source.load(
		definition_manager,
		"political_decisions = { cdp_second = { potential = { always = yes } allow = { always = no } "
		"effect = { set_country_flag = cdp_second_flag } } }",
		"decisions/cdp_test.txt"
	));
	REQUIRE(definition_manager.get_decision_manager().parse_scripts(definition_manager));

	ScriptEngine engine { definition_manager };
	REQUIRE(engine.register_definition_scripts());

	/* Two decisions from one file collapse into a single script named after the original .txt, so
	 * DevTools shows `decisions/cdp_test.txt` rather than one entry per decision id. */
	const memory::vector<memory::string> urls = engine.get_script_urls();
	REQUIRE(urls.size() == 1);
	CHECK(urls.front() == "file://decisions/cdp_test.txt");
	CHECK(engine.get_js_dispatcher() != nullptr);
}

TEST_CASE("JS dispatch evaluates triggers through the published scripts", "[ScriptEngine][JS]") {
	DefinitionManager definition_manager {};
	REQUIRE(setup_definition_manager(definition_manager));

	decision_source_t source;
	REQUIRE(source.load(
		definition_manager,
		"political_decisions = { dispatch_probe = { potential = { always = yes } allow = { always = no } "
		"ai_will_do = { factor = 2 modifier = { factor = 3 always = yes } } "
		"effect = { set_country_flag = dispatch_probe_flag } } }",
		"decisions/dispatch_probe.txt"
	));
	REQUIRE(definition_manager.get_decision_manager().parse_scripts(definition_manager));

	ScriptEngine engine { definition_manager };
	REQUIRE(engine.register_definition_scripts());
	ScriptJsDispatcher* const dispatcher = engine.get_js_dispatcher();
	REQUIRE(dispatcher != nullptr);

	Decision const* const decision =
		definition_manager.get_decision_manager().get_decision_by_identifier("dispatch_probe");
	REQUIRE(decision != nullptr);

	ScriptEvaluationContext native_context {};
	native_context.definition_manager = &definition_manager;
	ScriptEvaluationContext js_context = native_context;
	js_context.js_dispatcher = dispatcher;

	/* Same result either way: the JS frontend and the native IR walk share the leaf evaluators. */
	CHECK(decision->is_potential_satisfied(native_context));
	CHECK(decision->is_potential_satisfied(js_context));
	CHECK_FALSE(decision->is_allowed(native_context));
	CHECK_FALSE(decision->is_allowed(js_context));

	/* `ai_will_do` weights have no JS codegen yet, so dispatch declines (no generated entry point) and
	 * the native interpreter answers instead of inventing a result: 2 * 3 with the modifier satisfied. */
	CHECK(decision->evaluate_ai_will_do(native_context) == fixed_point_t { 6 });
	CHECK(decision->evaluate_ai_will_do(js_context) == fixed_point_t { 6 });
}

TEST_CASE("OV.c guards evaluate inside effect bodies (limit guards)", "[ScriptEngine][JS]") {
	DefinitionManager definition_manager {};
	REQUIRE(setup_definition_manager(definition_manager));

	ScriptEngine engine { definition_manager };
	ScriptExecutionContext execution_context {};
	execution_context.definition_manager = &definition_manager;

	/* Generated effect bodies guard nested effects with `if (OV.c(...))`. Only an execution context is
	 * set while they run, so the condition has to derive its evaluation view from it: before that
	 * fallback existed every limit evaluated false and the guarded body was skipped. */
	REQUIRE(engine.execute_effect_script(
		"globalThis.__ov_guard = 0;\n"
		"if (OV.c(\"always\", true)) {\n"
		"\tglobalThis.__ov_guard = 1;\n"
		"}\n",
		execution_context
	));

	ScriptEvaluationContext evaluation_context {};
	evaluation_context.definition_manager = &definition_manager;
	CHECK(engine.evaluate_condition("globalThis.__ov_guard === 1", evaluation_context));
}

#ifdef OPENVIC_SCRIPTING_QUICKJS_CDP
TEST_CASE("ScriptEngine debug server serves CDP discovery on loopback", "[ScriptEngine][CDP]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));
	REQUIRE(definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager));

	decision_source_t source;
	REQUIRE(source.load(
		definition_manager,
		"political_decisions = { cdp_server = { potential = { always = yes } allow = { always = yes } "
		"effect = { set_country_flag = cdp_server_flag } } }",
		"decisions/cdp_server.txt"
	));
	REQUIRE(definition_manager.get_decision_manager().parse_scripts(definition_manager));

	ScriptEngine engine { definition_manager };
	REQUIRE(engine.start_debug_server(debug_test_port));
	CHECK(engine.is_debug_server_running());
	CHECK(engine.get_debug_server_port() == debug_test_port);

	/* The published URL keeps the dataloader-relative PDX path and its .txt extension. */
	const memory::vector<memory::string> urls = engine.get_script_urls();
	REQUIRE(urls.size() == 1);
	CHECK(urls.front() == "file://decisions/cdp_server.txt");

	engine.stop_debug_server();
	CHECK_FALSE(engine.is_debug_server_running());
}

#ifndef _WIN32
namespace {
	/* Minimal one-shot HTTP GET so the discovery check exercises the real socket path Chrome uses
	 * (the /json and /json/version probes it sends before opening the DevTools frontend). */
	std::string http_get(std::uint16_t port, std::string_view path) {
		const int sock = socket(AF_INET, SOCK_STREAM, 0);
		if (sock < 0) {
			return {};
		}

		sockaddr_in address {};
		address.sin_family = AF_INET;
		address.sin_port = htons(port);
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if (connect(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
			close(sock);
			return {};
		}

		const memory::string request =
			memory::fmt::format("GET {} HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n", path);
		if (send(sock, request.c_str(), request.size(), 0) < 0) {
			close(sock);
			return {};
		}

		std::string response;
		char buffer[1024];
		ssize_t received = 0;
		while ((received = recv(sock, buffer, sizeof(buffer), 0)) > 0) {
			response.append(buffer, static_cast<std::size_t>(received));
		}
		close(sock);
		return response;
	}
}

TEST_CASE("CDP /json discovery advertises the OpenVic target", "[ScriptEngine][CDP]") {
	DefinitionManager definition_manager {};
	REQUIRE(definition_manager.get_script_manager().get_condition_manager().setup_conditions(definition_manager));
	REQUIRE(definition_manager.get_script_manager().get_effect_manager().setup_effects(definition_manager));

	decision_source_t source;
	REQUIRE(source.load(
		definition_manager,
		"political_decisions = { cdp_discovery = { potential = { always = yes } allow = { always = yes } "
		"effect = { set_country_flag = cdp_discovery_flag } } }",
		"decisions/cdp_discovery.txt"
	));
	REQUIRE(definition_manager.get_decision_manager().parse_scripts(definition_manager));

	ScriptEngine engine { definition_manager };
	REQUIRE(engine.start_debug_server(debug_test_port));

	/* chrome://inspect and brave://inspect list a target when these two endpoints answer. */
	const std::string listing = http_get(debug_test_port, "/json");
	CHECK(listing.find("HTTP/1.1 200") != std::string::npos);
	CHECK(listing.find("\"title\":\"OpenVic\"") != std::string::npos);
	const memory::string ws_url = memory::fmt::format("ws://127.0.0.1:{}/debug", debug_test_port);
	CHECK(listing.find(ws_url.c_str()) != std::string::npos);

	const std::string version = http_get(debug_test_port, "/json/version");
	CHECK(version.find("HTTP/1.1 200") != std::string::npos);
	CHECK(version.find("Protocol-Version") != std::string::npos);

	engine.stop_debug_server();
}
#endif

#endif

#endif
