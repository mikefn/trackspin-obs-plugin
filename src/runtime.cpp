/*
Trackspin
Copyright (C) 2026 Trackspin

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>
*/

// Плагин не содержит логики: он запускает агент (отдельную программу рядом с DLL), следит за ним
// и пересылает ему настройки источника. Агент завершается сам, когда закрывается OBS.

#include "runtime.hpp"
#include "review-prompt.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <plugin-support.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <mutex>
#include <random>
#include <string>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <sddl.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <httplib.h>
#include <obs-frontend-api.h>
#endif

namespace trackspin {

#ifdef _WIN32
namespace {

std::mutex g_mu;
PROCESS_INFORMATION g_proc = {};
std::string g_token;
std::string g_base_url;
std::string g_port_file;
std::string g_status_file;   // agent-<pid>.status.json (port results), next to the port file
std::string g_settings_file; // settings.json: global plugin settings ("port")
std::string g_status_json;   // last status read from g_status_file
int g_manual_port = 0;       // "Local port": 0 = automatic
bool g_check_updates = true; // "Check for updates" (settings.json "checkUpdates"); sent to the agent with the options
ReviewState g_review;        // settings.json "review": days with music and the user's answer (Store build only)
// Steady-clock ms at which the agent restarts on a new port; 0 = nothing scheduled.
std::atomic<long long> g_restart_at{0};
std::string g_log_file;
RuntimeOptions g_opts;
std::thread g_watchdog;
std::atomic<bool> g_stopping{false};

// Microsoft Store build. The agent lives in the MSIX package; the package's agent copies this plugin into
// %ProgramData%\obs-studio\plugins\trackspin (or <portable OBS 33+>\plugins\trackspin) and leaves store-package.txt
// in that folder, the plugin root (see agent/store_setup.cpp, plugin_root below).
struct StoreInfo {
	bool store = false;
	std::string family; // package family name
	std::string sid;    // Windows user who installed the package
};
StoreInfo g_store;
// OBS has no Browser source: a Trackspin source asked to explain it (agent dialog, once per OBS session).
std::atomic<bool> g_no_browser_pending{false};
std::atomic<bool> g_no_browser_shown{false};
bool g_inactive = false;         // Store package is gone: no agent, no source
bool g_remove_on_unload = false; // delete the plugin folder once OBS exits
bool g_agent_gone = false;       // agent executable / package removed while OBS runs: stop restarting it (g_mu)
std::string g_update_to;          // version the agent put into the OBS folder (Store update)
std::atomic<bool> g_update_shown{false};
// When an output stops, check for the notice about 3 s later (the user just finished) instead of waiting for the
// regular 10 s poll. Steady-clock milliseconds; 0 = nothing scheduled.
std::atomic<long long> g_update_check_at{0};
// Detached /api/config requests still running: OBS must not unload the DLL under them (runtime_stop waits).
std::atomic<int> g_inflight{0};

long long steady_ms()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
		.count();
}

std::string random_token()
{
	std::random_device rd; // на Windows — криптостойкий источник (rand_s)
	char buf[33];
	for (int i = 0; i < 4; ++i)
		std::snprintf(buf + i * 8, 9, "%08x", rd());
	return buf;
}

std::wstring widen(const std::string &s)
{
	int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
	std::wstring w(n > 0 ? n - 1 : 0, L'\0');
	if (n > 0)
		MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
	return w;
}

std::string narrow(const std::wstring &w)
{
	if (w.empty())
		return std::string();
	int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
	std::string s(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
	return s;
}

// Absolute form of a libobs path (UTF-8), keeping a trailing slash. Portable OBS reports module and config paths
// relative to its working folder (..\..\plugins, ..\..\config).
std::string absolute_path(const std::string &p)
{
	if (p.empty())
		return p;
	std::string out = p;
	if (char *abs = os_get_abs_path_ptr(p.c_str())) {
		out = abs;
		bfree(abs);
	}
	const bool slash = p.back() == '/' || p.back() == '\\';
	if (slash && !out.empty() && out.back() != '/' && out.back() != '\\')
		out += '\\';
	return out;
}

// Folder of trackspin.dll with a trailing slash (UTF-8).
std::string module_dir()
{
	std::string dll = absolute_path(obs_get_module_binary_path(obs_current_module()));
	size_t slash = dll.find_last_of("/\\");
	return dll.substr(0, slash + 1);
}

// Plugin root folder with a trailing slash (UTF-8): where trackspin-agent.exe, data\ and store-package.txt live.
// OBS 33+ loads plugins\trackspin\trackspin.dll (the root itself); OBS 31.1-32 load only the legacy copy in
// plugins\trackspin\bin\64bit\trackspin.dll, whose root is two folders up. Both copies ship side by side.
std::string plugin_root()
{
	const std::string dir = module_dir();
	std::string norm = dir;
	for (char &c : norm)
		c = c == '\\' ? '/' : (char)std::tolower((unsigned char)c);
	const std::string tail = "/bin/64bit/";
	if (norm.size() > tail.size() && norm.compare(norm.size() - tail.size(), tail.size(), tail) == 0)
		return dir.substr(0, dir.size() - tail.size() + 1);
	return dir;
}

StoreInfo read_store_marker()
{
	StoreInfo info;
	// The website installer's uninstaller in the same folder: this is the website install, whatever a marker left
	// over from an earlier Store copy says. Never treat it as a Store copy: that would remove the website install.
	if (GetFileAttributesW(widen(plugin_root() + "unins000.exe").c_str()) != INVALID_FILE_ATTRIBUTES) {
		if (GetFileAttributesW(widen(plugin_root() + "store-package.txt").c_str()) != INVALID_FILE_ATTRIBUTES)
			obs_log(LOG_WARNING, "ignoring store-package.txt: this is the website install (unins000.exe present)");
		return info;
	}
	std::ifstream f(widen(plugin_root() + "store-package.txt"));
	std::string version;
	// A stray '\r' or space (file edited by hand, CRLF read in binary somewhere) must not turn the family name into
	// one that is "not installed": that makes the plugin remove itself.
	auto trim = [](std::string &v) {
		while (!v.empty() && (v.back() == '\r' || v.back() == ' ' || v.back() == '\t'))
			v.pop_back();
		const size_t a = v.find_first_not_of(" \t\xEF\xBB\xBF"); // and a UTF-8 BOM
		v.erase(0, a == std::string::npos ? v.size() : a);
	};
	if (f && std::getline(f, info.family)) {
		trim(info.family);
		if (!info.family.empty()) {
			std::getline(f, version);
			std::getline(f, info.sid);
			trim(info.sid);
			info.store = true;
		}
	}
	return info;
}

// Whether the package is installed for the current Windows user.
bool package_installed(const std::string &family)
{
	using Fn = LONG(WINAPI *)(PCWSTR, UINT32 *, PWSTR *, UINT32 *, WCHAR *);
	auto fn = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetPackagesByPackageFamily"));
	if (!fn)
		return true; // cannot tell; never remove the plugin on a guess
	UINT32 count = 0, len = 0;
	LONG rc = fn(widen(family).c_str(), &count, nullptr, &len, nullptr);
	if (rc != ERROR_SUCCESS && rc != ERROR_INSUFFICIENT_BUFFER)
		return true;
	return count > 0;
}

std::string current_user_sid()
{
	HANDLE tok = nullptr;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok))
		return std::string();
	DWORD len = 0;
	GetTokenInformation(tok, TokenUser, nullptr, 0, &len);
	std::string out;
	std::string buf(len, '\0');
	if (len && GetTokenInformation(tok, TokenUser, buf.data(), len, &len)) {
		LPWSTR s = nullptr;
		if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(buf.data())->User.Sid, &s)) {
			out = narrow(s);
			LocalFree(s);
		}
	}
	CloseHandle(tok);
	return out;
}

// The package's execution alias: %LOCALAPPDATA%\Microsoft\WindowsApps\trackspin-agent.exe.
std::string store_alias_path()
{
	PWSTR la = nullptr;
	std::string p;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &la)))
		p = narrow(la) + "\\Microsoft\\WindowsApps\\trackspin-agent.exe";
	CoTaskMemFree(la);
	return p;
}

// Fallback when the user turned the alias off in Settings: activate the package app directly.
// Returns a process handle or nullptr.
HANDLE activate_store_agent(const std::string &args)
{
	HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	HANDLE proc = nullptr;
	IApplicationActivationManager *mgr = nullptr;
	if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER,
				       IID_PPV_ARGS(&mgr)))) {
		DWORD pid = 0;
		std::wstring aumid = widen(g_store.family + "!Trackspin");
		if (SUCCEEDED(mgr->ActivateApplication(aumid.c_str(), widen(args).c_str(), AO_NOERRORUI, &pid)) && pid)
			proc = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
		mgr->Release();
	}
	if (init == S_OK || init == S_FALSE)
		CoUninitialize();
	return proc;
}

// PowerShell single-quoted literal (UTF-8 in, UTF-8 out).
std::string ps_quote(const std::string &s)
{
	std::string q = "'";
	for (char c : s)
		q += c == '\'' ? std::string("''") : std::string(1, c);
	return q + "'";
}

// Deletes the plugin folder (the root: both DLL copies, data\, the marker) and this plugin's own settings folder
// (plugin_config\trackspin: agent log, port files, default text-file output) after OBS exits. The files were created
// by this user, so no admin rights needed.
void schedule_self_removal()
{
	std::string dir = plugin_root();
	if (!dir.empty())
		dir.pop_back();
	std::string targets = ps_quote(dir);
	if (std::string c = runtime_config_path(""); !c.empty()) {
		while (!c.empty() && (c.back() == '/' || c.back() == '\\'))
			c.pop_back();
		// Only our own subfolder of plugin_config, never OBS's folders.
		auto ends_with = [&](const char *tail) {
			const std::string t(tail);
			return c.size() > t.size() && c.compare(c.size() - t.size(), t.size(), t) == 0;
		};
		if (ends_with("/plugin_config/trackspin") || ends_with("\\plugin_config\\trackspin"))
			targets += "," + ps_quote(c);
	}
	wchar_t sys[MAX_PATH] = {};
	GetSystemDirectoryW(sys, MAX_PATH);
	std::wstring cmd = L"\"" + std::wstring(sys) + L"\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoProfile -NonInteractive "
			   L"-WindowStyle Hidden -Command \"Wait-Process -Id " + std::to_wstring(GetCurrentProcessId()) +
			   L" -ErrorAction SilentlyContinue; Start-Sleep -Seconds 1; Remove-Item -LiteralPath " + widen(targets) +
			   L" -Recurse -Force -ErrorAction SilentlyContinue\"";
	STARTUPINFOW si = {};
	si.cb = sizeof si;
	PROCESS_INFORMATION pi = {};
	DWORD flags = CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB;
	BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi);
	if (!ok) // the job may not allow breakaway
		ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
	if (ok) {
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
		obs_log(LOG_INFO, "plugin folder will be removed after OBS exits: %s", dir.c_str());
	} else {
		obs_log(LOG_WARNING, "cannot schedule plugin removal (error %lu)", GetLastError());
	}
}

std::string agent_path()
{
	if (g_store.store)
		return store_alias_path();
	// One agent in the plugin root serves both DLL copies (installer, see installer/trackspin.iss). A build folder
	// copied as is (CI artifact: agent next to bin\64bit\trackspin.dll) still finds its agent.
	std::string root = plugin_root() + "trackspin-agent.exe";
	std::string local = module_dir() + "trackspin-agent.exe";
	if (root != local && GetFileAttributesW(widen(root).c_str()) == INVALID_FILE_ATTRIBUTES &&
	    GetFileAttributesW(widen(local).c_str()) != INVALID_FILE_ATTRIBUTES)
		return local;
	return root;
}

// Строка JSON: кавычки и обратная косая экранируются, управляющие символы отбрасываются.
std::string json_string(const std::string &v)
{
	std::string out = "\"";
	for (unsigned char c : v) {
		if (c == '"' || c == '\\') {
			out += '\\';
			out += (char)c;
		} else if (c >= 0x20) {
			out += (char)c;
		}
	}
	return out + "\"";
}

std::string options_json(const RuntimeOptions &o)
{
	auto b = [](bool v) { return v ? "true" : "false"; };
	std::string j = "{";
	j += "\"yandex\":"; j += b(o.yandex); j += ",";
	j += "\"vk\":"; j += b(o.vk); j += ",";
	j += "\"spotify\":"; j += b(o.spotify); j += ",";
	j += "\"appleMusic\":"; j += b(o.appleMusic); j += ",";
	j += "\"youtubeMusic\":"; j += b(o.youtubeMusic); j += ",";
	j += "\"soundcloud\":"; j += b(o.soundcloud); j += ",";
	j += "\"deezer\":"; j += b(o.deezer); j += ",";
	j += "\"tidal\":"; j += b(o.tidal); j += ",";
	j += "\"amazonMusic\":"; j += b(o.amazonMusic); j += ",";
	j += "\"youtube\":"; j += b(o.youtube); j += ",";
	j += "\"otherPlayers\":"; j += b(o.otherPlayers); j += ",";
	j += "\"videoPlayers\":"; j += b(o.videoPlayers); j += ",";
	j += "\"browserWithoutExtension\":"; j += b(o.browser_without_extension); j += ",";
	j += "\"demo\":"; j += b(o.demo); j += ",";
	j += "\"blocklist\":[";
	for (size_t i = 0; i < o.blocklist.size(); ++i)
		j += (i ? "," : "") + json_string(o.blocklist[i]);
	j += "],\"outputDir\":" + json_string(o.output_dir);
	j += ",\"checkUpdates\":"; j += b(g_check_updates); // global, not per source; callers hold g_mu
	return j + "}";
}

int port_from_url(const std::string &url)
{
	size_t colon = url.rfind(':');
	return colon == std::string::npos ? 0 : std::atoi(url.c_str() + colon + 1);
}

// Runs on OBS threads and on our own threads: an exception escaping from here would terminate OBS.
bool post(const std::string &base, const std::string &token, const char *path, const std::string &body)
{
	if (base.empty())
		return false;
	try {
		httplib::Client cli("127.0.0.1", port_from_url(base));
		cli.set_connection_timeout(1, 0);
		cli.set_read_timeout(2, 0);
		httplib::Headers h = {{"X-Trackspin-Token", token}};
		auto res = cli.Post(path, h, body, "application/json");
		return res && res->status == 200;
	} catch (...) {
		return false;
	}
}

std::string read_text_file(const std::string &path)
{
	std::ifstream f(widen(path), std::ios::binary);
	if (!f)
		return std::string();
	std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
	return s.size() <= 256 * 1024 ? s : std::string();
}

// Under g_mu.
void read_port_status_locked()
{
	g_status_json = read_text_file(g_status_file);
}

// Запускает агент и ждёт, пока он сообщит порт. Вызывается под g_mu.
bool launch_locked()
{
	g_token = random_token();
	g_base_url.clear();
	g_status_json.clear();
	// Paths are UTF-8 (OBS); the narrow CRT functions would read them in the ANSI code page and miss a profile
	// folder like C:\Users\Иван.
	DeleteFileW(widen(g_port_file).c_str());
	DeleteFileW(widen(g_status_file).c_str());

	std::string exe = agent_path();
	std::string cmd = "\"" + exe + "\" --token " + g_token + " --port-file \"" + g_port_file + "\" --parent-pid " +
			  std::to_string(GetCurrentProcessId()) + " --log-file \"" + g_log_file + "\"";
	if (g_manual_port >= 1024 && g_manual_port <= 65535)
		cmd += " --port " + std::to_string(g_manual_port);
	std::wstring wcmd = widen(cmd);
	STARTUPINFOW si = {};
	si.cb = sizeof si;
	PROCESS_INFORMATION pi = {};
	if (!CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
			    &pi)) {
		DWORD err = GetLastError();
		HANDLE h = nullptr;
		if (g_store.store) {
			std::string args = cmd.substr(exe.size() + 3); // drop the quoted exe path and the space
			h = activate_store_agent(args);
		}
		if (!h) {
			// The Store package (or the agent next to the plugin) was removed while OBS runs: retrying cannot
			// help, so stop for this session. The next OBS start removes the plugin (runtime_start).
			if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ||
			    (g_store.store && !package_installed(g_store.family))) {
				g_agent_gone = true;
				obs_log(LOG_WARNING, "agent %s is gone (error %lu); not restarting it until OBS restarts",
					exe.c_str(), err);
			} else {
				obs_log(LOG_ERROR, "cannot start agent %s (error %lu)", exe.c_str(), err);
			}
			return false;
		}
		pi = {};
		pi.hProcess = h;
		pi.dwProcessId = GetProcessId(h);
	}
	g_proc = pi;

	for (int i = 0; i < 100; ++i) { // до 5 секунд
		std::ifstream f(widen(g_port_file));
		int port = 0;
		if (f >> port && port > 0) {
			g_base_url = "http://127.0.0.1:" + std::to_string(port);
			read_port_status_locked(); // written before the port file
			obs_log(LOG_INFO, "agent started: %s/widget (pid %lu)", g_base_url.c_str(), pi.dwProcessId);
			post(g_base_url, g_token, "/api/config", options_json(g_opts));
			return true;
		}
		if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0)
			break;
	}
	read_port_status_locked(); // the agent writes it also when no port worked
	DWORD code = 0;
	if (GetExitCodeProcess(pi.hProcess, &code) && code == 2) // agent/main.cpp: no free port
		obs_log(LOG_ERROR,
			"agent found no free local port (busy or reserved by Windows; details in %s and "
			"`netsh interface ipv4 show excludedportrange protocol=tcp`)",
			g_status_file.c_str());
	else
		obs_log(LOG_ERROR, "agent did not report a port; see %s", g_log_file.c_str());
	return false;
}

void close_handles_locked()
{
	if (g_proc.hProcess)
		CloseHandle(g_proc.hProcess);
	if (g_proc.hThread)
		CloseHandle(g_proc.hThread);
	g_proc = {};
}

bool outputs_active()
{
	return obs_frontend_streaming_active() || obs_frontend_recording_active() || obs_frontend_replay_buffer_active() ||
	       obs_frontend_virtualcam_active();
}

// Asks the agent to show a dialog in OBS ("update", "nobrowser"): OBS language, theme and main window.
bool post_notice(const char *kind, const std::string &extra)
{
	const char *locale = obs_get_locale();
	std::string body = std::string("{\"kind\":\"") + kind + "\"" + extra + ",\"lang\":" +
			   json_string(locale ? locale : "en") + ",\"dark\":" +
			   (obs_frontend_is_theme_dark() ? "true" : "false") + ",\"owner\":" +
			   std::to_string(reinterpret_cast<uintptr_t>(obs_frontend_get_main_window_handle())) + "}";
	std::string base, token;
	DWORD pid = 0;
	{
		std::lock_guard<std::mutex> lk(g_mu);
		base = g_base_url;
		token = g_token;
		pid = g_proc.dwProcessId;
	}
	// The agent runs without a window; let its notice come to the front (works only while OBS is in front).
	if (pid)
		AllowSetForegroundWindow(pid);
	return post(base, token, "/api/notice", body);
}

// Microsoft Store build: after a Store update the agent replaces this plugin's files on disk and reports it in
// /api/health. Tell the user to restart OBS, but never in the middle of a stream or a recording.
void check_plugin_update()
{
	if (g_update_shown || !g_store.store)
		return;
	if (g_update_to.empty()) {
		obs_data_t *d = obs_data_create_from_json(runtime_get("/api/health").c_str());
		if (!d)
			return;
		const char *v = obs_data_get_string(d, "pluginUpdatedTo");
		if (v && *v && std::string(v) != PLUGIN_VERSION)
			g_update_to = v;
		obs_data_release(d);
		if (g_update_to.empty())
			return;
	}
	if (outputs_active())
		return;
	// The agent draws the dialog (Windows 10/11 styling, dark mode); we pass the OBS theme, language and window.
	if (post_notice("update", ",\"version\":" + json_string(g_update_to)))
		g_update_shown = true;
}

// The card is drawn by OBS's Browser source. Without it the source stays empty: say why, once, never during a
// stream or a recording.
void check_no_browser()
{
	if (!g_no_browser_pending || g_no_browser_shown || outputs_active())
		return;
	if (post_notice("nobrowser", ""))
		g_no_browser_shown = true;
}

void on_frontend_event(enum obs_frontend_event event, void *)
{
	switch (event) {
	case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
	case OBS_FRONTEND_EVENT_RECORDING_STOPPED:
	case OBS_FRONTEND_EVENT_REPLAY_BUFFER_STOPPED:
	case OBS_FRONTEND_EVENT_VIRTUALCAM_STOPPED:
		if (g_store.store && !g_update_shown)
			g_update_check_at = steady_ms() + 3000;
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		if (g_update_shown || g_no_browser_shown) { // close the notice together with OBS
			std::string base, token;
			{
				std::lock_guard<std::mutex> lk(g_mu);
				base = g_base_url;
				token = g_token;
			}
			post(base, token, "/api/notice", "{\"kind\":\"close\"}");
		}
		break;
	default:
		break;
	}
}

// Local days since 1970-01-01 (the user's calendar day, not UTC); 0 if unknown.
long long local_day()
{
	SYSTEMTIME st = {};
	GetLocalTime(&st);
	st.wHour = st.wMinute = st.wSecond = st.wMilliseconds = 0;
	FILETIME ft = {};
	if (!SystemTimeToFileTime(&st, &ft))
		return 0;
	ULARGE_INTEGER t;
	t.LowPart = ft.dwLowDateTime;
	t.HighPart = ft.dwHighDateTime;
	return (long long)(t.QuadPart / 864000000000ULL) - 134774; // 1601-01-01 to 1970-01-01
}

void save_review_locked()
{
	if (g_settings_file.empty())
		return;
	obs_data_t *cfg = obs_data_create_from_json_file(g_settings_file.c_str());
	if (!cfg)
		cfg = obs_data_create();
	obs_data_t *r = obs_data_create();
	if (g_review.done) { // the dates are not needed any more
		obs_data_set_bool(r, "done", true);
	} else {
		obs_data_set_int(r, "firstDay", g_review.first_day);
		obs_data_set_int(r, "lastDay", g_review.last_day);
		obs_data_set_int(r, "days", g_review.days);
	}
	obs_data_set_obj(cfg, "review", r);
	obs_data_release(r);
	const bool saved = obs_data_save_json_safe(cfg, g_settings_file.c_str(), "tmp", "bak");
	obs_data_release(cfg);
	// The backup is the previous file, still with the dates: the privacy policy says they are deleted.
	if (saved && g_review.done)
		os_unlink((g_settings_file + ".bak").c_str());
}

// Counts today if real music (not the demo track) plays. At most one request a minute, none once today is counted.
void count_review_day()
{
	const long long today = local_day();
	{
		std::lock_guard<std::mutex> lk(g_mu);
		if (!g_store.store || g_review.done || g_review.last_day == today)
			return;
	}
	obs_data_t *np = obs_data_create_from_json(runtime_get("/api/now-playing").c_str());
	if (!np)
		return;
	const std::string kind = obs_data_get_string(np, "kind");
	const bool playing = obs_data_get_bool(np, "active") && !strcmp(obs_data_get_string(np, "status"), "playing") &&
			     (kind == "extension" || kind == "smtc-app" || kind == "smtc-browser");
	obs_data_release(np);
	if (!playing)
		return;
	std::lock_guard<std::mutex> lk(g_mu);
	if (review_count_day(g_review, today))
		save_review_locked();
}

// Следит за агентом и перезапускает его при падении (не чаще 5 раз за минуту).
void watchdog_loop();

// No exception may leave this thread: std::terminate would take OBS down with it.
void watchdog()
{
	while (!g_stopping) {
		try {
			watchdog_loop();
			return;
		} catch (...) {
			obs_log(LOG_ERROR, "watchdog error; restarting it");
			std::this_thread::sleep_for(std::chrono::seconds(1));
		}
	}
}

// "Local port" changed: stop the agent (outside g_mu: shutting down takes up to 2 s) and start it on the new port.
void restart_for_port()
{
	std::string base, token;
	HANDLE proc = nullptr;
	{
		std::lock_guard<std::mutex> lk(g_mu);
		base = g_base_url;
		token = g_token;
		proc = g_proc.hProcess;
		g_base_url.clear(); // cards stop pointing at the old port right away
	}
	if (proc) {
		post(base, token, "/api/shutdown", "");
		if (WaitForSingleObject(proc, 2000) == WAIT_TIMEOUT)
			TerminateProcess(proc, 0);
		WaitForSingleObject(proc, 1000);
	}
	std::lock_guard<std::mutex> lk(g_mu);
	if (g_stopping || g_agent_gone)
		return;
	close_handles_locked();
	obs_log(LOG_INFO, "local port setting changed to %d; restarting the agent", g_manual_port);
	launch_locked();
}

void watchdog_loop()
{
	auto window_start = std::chrono::steady_clock::now();
	int restarts = 0;
	int tick = 0;
	while (!g_stopping) {
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
		const long long restart_at = g_restart_at;
		if (restart_at && steady_ms() >= restart_at) {
			g_restart_at = 0;
			restart_for_port();
			continue;
		}
		long long at = g_update_check_at;
		bool soon = at && steady_ms() >= at;
		if (soon)
			g_update_check_at = 0;
		if (++tick % 20 == 0 || soon) // every 10 s, outside the lock: it makes an HTTP request
			check_plugin_update();
		if (tick % 4 == 0) // every 2 s
			check_no_browser();
		if (tick % 120 == 0) // every minute
			count_review_day();
		std::lock_guard<std::mutex> lk(g_mu);
		if (g_stopping)
			break;
		if (g_agent_gone || (g_proc.hProcess && WaitForSingleObject(g_proc.hProcess, 0) == WAIT_TIMEOUT))
			continue;
		auto now = std::chrono::steady_clock::now();
		if (now - window_start > std::chrono::minutes(1)) {
			window_start = now;
			restarts = 0;
		}
		if (restarts >= 5)
			continue;
		++restarts;
		obs_log(LOG_WARNING, "agent is not running, restarting (%d)", restarts);
		close_handles_locked();
		launch_locked();
	}
}

} // namespace

bool runtime_start()
{
	// Leftover from a Store update that replaced a loaded DLL (agent/store_setup.cpp): next to this DLL copy.
	DeleteFileW(widen(module_dir() + "trackspin.dll.old").c_str());
	g_store = read_store_marker();
	if (g_store.store && !package_installed(g_store.family)) {
		g_inactive = true;
		if (g_store.sid.empty() || g_store.sid == current_user_sid()) {
			g_remove_on_unload = true;
			obs_log(LOG_INFO, "Trackspin was uninstalled from the Microsoft Store; removing the plugin");
		} else {
			obs_log(LOG_INFO, "Trackspin from the Microsoft Store is installed for another Windows user; inactive");
		}
		return false;
	}

	if (const std::string d = runtime_config_path(""); !d.empty()) {
		os_mkdirs(d.c_str());
		g_port_file = d + "agent-" + std::to_string(GetCurrentProcessId()) + ".port";
		g_status_file = d + "agent-" + std::to_string(GetCurrentProcessId()) + ".status.json";
		g_settings_file = d + "settings.json";
		g_log_file = d + "agent.log";
		if (obs_data_t *cfg = obs_data_create_from_json_file(g_settings_file.c_str())) {
			const int p = (int)obs_data_get_int(cfg, "port");
			g_manual_port = p >= 1024 && p <= 65535 ? p : 0;
			obs_data_set_default_bool(cfg, "checkUpdates", true);
			g_check_updates = obs_data_get_bool(cfg, "checkUpdates");
			if (obs_data_t *r = obs_data_get_obj(cfg, "review")) {
				g_review.first_day = obs_data_get_int(r, "firstDay");
				g_review.last_day = obs_data_get_int(r, "lastDay");
				g_review.days = (int)obs_data_get_int(r, "days");
				g_review.done = obs_data_get_bool(r, "done");
				obs_data_release(r);
			}
			obs_data_release(cfg);
		}
	}
	g_stopping = false;
	{
		std::lock_guard<std::mutex> lk(g_mu);
		launch_locked();
	}
	g_watchdog = std::thread(watchdog);
	obs_frontend_add_event_callback(on_frontend_event, nullptr);
	return true;
}

void runtime_stop()
{
	if (g_inactive) {
		if (g_remove_on_unload)
			schedule_self_removal();
		return;
	}
	obs_frontend_remove_event_callback(on_frontend_event, nullptr);
	g_stopping = true;
	if (g_watchdog.joinable())
		g_watchdog.join();
	// A settings request still in flight runs code from this DLL: let it finish (its timeouts are 1 s + 2 s).
	for (int i = 0; i < 80 && g_inflight > 0; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	std::lock_guard<std::mutex> lk(g_mu);
	if (g_proc.hProcess) {
		post(g_base_url, g_token, "/api/shutdown", "");
		if (WaitForSingleObject(g_proc.hProcess, 2000) == WAIT_TIMEOUT)
			TerminateProcess(g_proc.hProcess, 0);
		close_handles_locked();
	}
	g_base_url.clear();
	DeleteFileW(widen(g_port_file).c_str());
	DeleteFileW(widen(g_status_file).c_str());
}

void runtime_set_options(const RuntimeOptions &opts)
{
	std::string base, token, body;
	{
		std::lock_guard<std::mutex> lk(g_mu);
		g_opts = opts;
		base = g_base_url;
		token = g_token;
		body = options_json(opts);
	}
	// Не блокируем поток OBS сетевым запросом. Это колбэк OBS: исключение (не удалось создать поток) не должно
	// выйти наружу — оно завершило бы OBS.
	++g_inflight;
	try {
		std::thread([base, token, body] {
			post(base, token, "/api/config", body);
			--g_inflight;
		}).detach();
	} catch (...) {
		--g_inflight;
	}
}

void runtime_notice_no_browser()
{
	g_no_browser_pending = true;
}

std::string runtime_base_url()
{
	std::lock_guard<std::mutex> lk(g_mu);
	return g_base_url;
}

int runtime_manual_port()
{
	std::lock_guard<std::mutex> lk(g_mu);
	return g_manual_port;
}

void runtime_set_manual_port(int port)
{
	if (port < 1024 || port > 65535)
		port = 0;
	{
		std::lock_guard<std::mutex> lk(g_mu);
		if (port == g_manual_port)
			return;
		g_manual_port = port;
		if (!g_settings_file.empty()) {
			obs_data_t *cfg = obs_data_create_from_json_file(g_settings_file.c_str());
			if (!cfg)
				cfg = obs_data_create();
			obs_data_set_int(cfg, "port", port);
			obs_data_save_json_safe(cfg, g_settings_file.c_str(), "tmp", "bak");
			obs_data_release(cfg);
		}
	}
	if (!g_inactive)
		g_restart_at = steady_ms() + 1500;
}

bool runtime_is_store()
{
	return g_store.store;
}

bool runtime_review_due()
{
	if (!g_store.store || outputs_active())
		return false;
	std::lock_guard<std::mutex> lk(g_mu);
	return review_due(g_review, local_day());
}

void runtime_review_done()
{
	std::lock_guard<std::mutex> lk(g_mu);
	if (!g_store.store || g_review.done)
		return;
	g_review.done = true;
	save_review_locked();
}

bool runtime_check_updates()
{
	std::lock_guard<std::mutex> lk(g_mu);
	return g_check_updates;
}

void runtime_set_check_updates(bool on)
{
	RuntimeOptions opts;
	{
		std::lock_guard<std::mutex> lk(g_mu);
		if (on == g_check_updates)
			return;
		g_check_updates = on;
		if (!g_settings_file.empty()) {
			obs_data_t *cfg = obs_data_create_from_json_file(g_settings_file.c_str());
			if (!cfg)
				cfg = obs_data_create();
			obs_data_set_bool(cfg, "checkUpdates", on);
			obs_data_save_json_safe(cfg, g_settings_file.c_str(), "tmp", "bak");
			obs_data_release(cfg);
		}
		opts = g_opts;
	}
	runtime_set_options(opts); // the agent learns it with the next /api/config
}

std::string runtime_port_status()
{
	std::lock_guard<std::mutex> lk(g_mu);
	return g_status_json;
}

RuntimeOptions runtime_options()
{
	std::lock_guard<std::mutex> lk(g_mu);
	return g_opts;
}

std::string runtime_get(const char *path)
{
	std::string base, token;
	{
		std::lock_guard<std::mutex> lk(g_mu);
		base = g_base_url;
		token = g_token;
	}
	if (base.empty())
		return std::string();
	try {
		httplib::Client cli("127.0.0.1", port_from_url(base));
		cli.set_connection_timeout(0, 300000);
		cli.set_read_timeout(0, 500000);
		// With the token /api/health also lists player names and track titles (for the properties window).
		auto res = cli.Get(path, httplib::Headers{{"X-Trackspin-Token", token}});
		// The reply goes to obs_data_create_from_json; cap it (the agent's own replies are a few KB).
		return res && res->status == 200 && res->body.size() <= 1024 * 1024 ? res->body : std::string();
	} catch (...) {
		return std::string();
	}
}

std::string runtime_config_path(const char *sub)
{
	char *p = obs_module_config_path(sub);
	if (!p)
		return std::string();
	std::string s = p;
	bfree(p);
	return absolute_path(s);
}

#else // не Windows: агент пока только для Windows

bool runtime_start()
{
	return true;
}
void runtime_stop() {}
void runtime_set_options(const RuntimeOptions &) {}
RuntimeOptions runtime_options()
{
	return {};
}
void runtime_notice_no_browser() {}
std::string runtime_base_url()
{
	return std::string();
}
int runtime_manual_port()
{
	return 0;
}
std::string runtime_config_path(const char *sub)
{
	char *p = obs_module_config_path(sub);
	std::string s = p ? p : "";
	bfree(p);
	return s;
}
void runtime_set_manual_port(int) {}
bool runtime_is_store()
{
	return false;
}
bool runtime_review_due()
{
	return false;
}
void runtime_review_done() {}
bool runtime_check_updates()
{
	return false;
}
void runtime_set_check_updates(bool) {}
std::string runtime_port_status()
{
	return std::string();
}
std::string runtime_get(const char *)
{
	return std::string();
}

#endif

} // namespace trackspin
