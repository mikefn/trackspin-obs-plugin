#pragma once
// Связь с агентом (trackspin-agent.exe): запуск вместе с OBS, перезапуск при падении, передача настроек.
#include <string>
#include <vector>

namespace trackspin {

struct RuntimeOptions {
	bool yandex = true;
	bool vk = true;
	bool spotify = true;
	bool appleMusic = true;
	bool youtubeMusic = true;
	bool soundcloud = true;
	bool deezer = true;
	bool tidal = true;
	bool amazonMusic = true;
	bool youtube = false;
	bool otherPlayers = true;
	bool videoPlayers = false;
	bool browser_without_extension = false;
	bool demo = false;
	std::vector<std::string> blocklist; // «Не показывать»: исполнители и треки
	std::string output_dir;             // папка для текстовых файлов; пусто — выключено
};

// Returns false when the plugin must stay inactive (its Microsoft Store package was uninstalled).
bool runtime_start();
void runtime_stop();
// Настройки общие; применяются из свойств источника «Сейчас играет» (последний изменённый — главный).
void runtime_set_options(const RuntimeOptions &opts);
// The options last set (for the status in the properties: which services are switched off).
RuntimeOptions runtime_options();
// OBS has no Browser source, so the card can't be drawn: the agent explains it in a dialog over OBS once per session
// (deferred while streaming or recording).
void runtime_notice_no_browser();
// Адрес агента вида http://127.0.0.1:48210 или пустая строка, если агент не запущен.
std::string runtime_base_url();
// "Local port" (global plugin setting in plugin_config\trackspin\settings.json): 0 = automatic, else 1024-65535.
// A change is saved and the agent restarts on the new port about 1.5 s later (typing a number changes it per digit).
int runtime_manual_port();
// obs_module_config_path(sub) as an absolute UTF-8 path. Portable OBS gives a path relative to its working folder
// (bin\64bit); the agent and helper processes run elsewhere, so they need absolute paths.
std::string runtime_config_path(const char *sub);
void runtime_set_manual_port(int port);
// Microsoft Store build (store-package.txt next to the plugin): the Store updates it, so no update check.
bool runtime_is_store();
// "Write a review" block in the source properties: Microsoft Store build only, after music has played on 5 different
// days and a week since the first of them (src/review-prompt.hpp). Never during a stream, a recording, the replay
// buffer or the virtual camera. The days and the answer stay in settings.json; nothing is sent anywhere.
bool runtime_review_due();
// Either button was clicked: never show the block again.
void runtime_review_done();
// "Check for updates" (global plugin setting "checkUpdates" in settings.json, on by default; website build only):
// the agent asks trackspin.app for the latest version once a day and /api/health reports "updateAvailable".
bool runtime_check_updates();
void runtime_set_check_updates(bool on);
// agent-<pid>.status.json written by the agent: the chosen port and the result for every port tried (busy and by
// whom, reserved by Windows and in which range). Empty when the agent hasn't written it.
std::string runtime_port_status();
// GET к агенту (для строки состояния в свойствах источника). Пустая строка — агент недоступен.
std::string runtime_get(const char *path);

} // namespace trackspin
