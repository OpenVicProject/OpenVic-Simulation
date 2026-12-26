#pragma once

/* Chrome DevTools Protocol (CDP) transport for the QuickJS script host. The WebSocket + CDP domain
 * handling lives in the third-party G-Yong/QuickJS-Debugger sources (built as openvic::quickjs_cdp
 * with exceptions enabled); this header is the exception-free facade openvic-simulation talks to, so
 * the simulation layer keeps -fno-exceptions/-fno-rtti and no third-party headers leak into it.
 *
 * The server binds 127.0.0.1 only, answers the /json and /json/version discovery requests that
 * chrome://inspect and brave://inspect probe, and serves DevTools on a background thread. */

#if defined(OPENVIC_SCRIPTING_QUICKJS) && defined(OPENVIC_SCRIPTING_QUICKJS_CDP)

#include <cstdint>
#include <string_view>

namespace OpenVic {
	struct ScriptCdpServer {
		/* Opaque host state (defined in ScriptCdpServer.cpp). */
		struct impl_t;

	private:
		impl_t* impl;

	public:
		ScriptCdpServer();
		~ScriptCdpServer();
		ScriptCdpServer(ScriptCdpServer const&) = delete;
		ScriptCdpServer& operator=(ScriptCdpServer const&) = delete;

		/* Installs the QuickJS parse-time debug trace handler on `context`. Must be called before
		 * any script is compiled, otherwise that script gets no breakpoint/step instrumentation. */
		void attach_context(void* context);

		/* Publishes a script to DevTools: it is listed in the Sources tree under `url` and
		 * Debugger.getScriptSource serves `source` for it. */
		void add_script(std::string_view url, std::string_view source);

		/* Starts serving on 127.0.0.1:`port`. Must be a concrete port: the /json discovery document has
		 * to advertise it, so an OS-assigned ephemeral port would not be discoverable.
		 * Returns false when the listen socket could not be created. */
		bool start(std::uint16_t port);
		void stop();

		[[nodiscard]] bool is_listening() const;
		[[nodiscard]] std::uint16_t get_port() const;
	};
}

#endif
