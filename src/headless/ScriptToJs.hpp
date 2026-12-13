#pragma once

namespace OpenVic::headless {
	/* `script-to-js` headless mode: converts Victoria II event/decision scripts into the JavaScript the
	 * QuickJS host evaluates (ScriptCodeGenerator output), optionally writes a registry-generated API
	 * reference, and reports what the loader read. Returns a process exit code. */
	int run_script_to_js(int argc, char const* const* argv);
}
