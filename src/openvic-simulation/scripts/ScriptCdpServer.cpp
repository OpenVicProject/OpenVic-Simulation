#include "ScriptCdpServer.hpp"

#if defined(OPENVIC_SCRIPTING_QUICKJS) && defined(OPENVIC_SCRIPTING_QUICKJS_CDP)

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>

#include <quickjs.h>

#include "cdp_handler.h"
#include "debug_session.h"
#include "websocket_server.h"

#include "openvic-simulation/utility/Logger.hpp"

using namespace OpenVic;

namespace {
	/* Target metadata served by /json and /json/version, which is what chrome://inspect and
	 * brave://inspect probe before opening the DevTools frontend. */
	constexpr char const* cdp_target_name = "OpenVic";
	constexpr char const* cdp_target_url = "openvic://scripts";
}

struct ScriptCdpServer::impl_t {
	WebSocketServer websocket;
	std::unique_ptr<DebugSession> session;
	std::unique_ptr<CDPHandler> handler;
	std::thread thread;
	std::atomic<bool> running { false };
	std::atomic<bool> listening { false };
	std::uint16_t port = 0;

	/* Serves discovery requests until DevTools attaches, then pumps CDP messages until the socket
	 * closes, and goes back to accepting a new DevTools session. Runs on its own thread so the
	 * simulation thread is only ever blocked by an actual breakpoint/step pause (see
	 * DebugSession::do_pause). */
	void serve() {
		while (running.load()) {
			/* Blocks until DevTools upgrades to a WebSocket; the /json and /json/version probes are
			 * answered in the meantime. False means the listen socket was closed by stop(). */
			if (!websocket.wait_for_connection(cdp_target_name, cdp_target_url)) {
				break;
			}
			while (running.load()) {
				const std::string message = websocket.receive();
				if (message.empty()) {
					break;
				}
				handler->handle_message(message);
			}
			/* DevTools closed the tab or crashed: release any pause/step state so the script thread is
			 * never left blocked, then wait for the next DevTools session. */
			session->on_disconnect();
			websocket.disconnect();
		}
	}
};

ScriptCdpServer::ScriptCdpServer() : impl { new impl_t {} } {
	impl->session = std::make_unique<DebugSession>();
	impl->handler = std::make_unique<CDPHandler>(impl->websocket, *impl->session);
	impl->session->set_send_event(
		[this](std::string const& method, json::Value const& params) { impl->handler->send_event(method, params); }
	);
}

ScriptCdpServer::~ScriptCdpServer() {
	stop();
	delete impl;
}

void ScriptCdpServer::attach_context(void* context) {
	if (context == nullptr) {
		return;
	}
	JS_SetDebugTraceHandler(static_cast<JSContext*>(context), DebugSession::debug_trace_handler, impl->session.get());
	SPDLOG_INFO("Script debugger: trace handler installed for breakpoints/stepping");
}

void ScriptCdpServer::add_script(std::string_view url, std::string_view source) {
	impl->session->add_script(std::string { url }, std::string { source });
}

bool ScriptCdpServer::start(std::uint16_t port) {
	if (impl->thread.joinable()) {
		return true;
	}
	if (!impl->websocket.start(static_cast<int>(port))) {
		spdlog::warn_s("Script debugger: could not listen on 127.0.0.1:{}", port);
		return false;
	}
	impl->port = port;
	impl->running.store(true);
	impl->listening.store(true);
	impl->thread = std::thread([this]() { impl->serve(); });
	spdlog::info(
		"Script debugger: CDP endpoint http://127.0.0.1:{}/json - open chrome://inspect or brave://inspect", port
	);
	return true;
}

void ScriptCdpServer::stop() {
	if (!impl->thread.joinable()) {
		return;
	}
	impl->running.store(false);
	impl->websocket.disconnect();
	impl->websocket.stop();
	impl->thread.join();
	impl->listening.store(false);
}

bool ScriptCdpServer::is_listening() const {
	return impl->listening.load();
}

std::uint16_t ScriptCdpServer::get_port() const {
	return impl->port;
}

#endif
