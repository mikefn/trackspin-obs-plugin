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

// Источник «Сейчас играет»: внутри держит скрытый (private) источник obs-browser и рисует его.
// Пользователю не нужно знать URL и размеры — они задаются темой в свойствах источника.

#include "card-source.hpp"
#include "runtime.hpp"

#include <obs-module.h>
#include <util/platform.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <obs-frontend-api.h>
#endif
#include <plugin-support.h>

#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <utility>
#include <string>
#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace trackspin {
namespace {

constexpr const char *kSourceId = "trackspin_card";
constexpr const char *kThemeCompact = "compact";
constexpr const char *kThemeVinyl = "vinyl";
constexpr const char *kThemeStrip = "strip";

// Внешний вид карточки — всё, что уходит в адрес страницы виджета.
struct Look {
	std::string theme = kThemeCompact;
	std::string layout = "horizontal";
	std::string bg = "dark";
	int bg_alpha = 0; // прозрачность фона, %: 0 — как задумано темой, 100 — без фона и тени
	std::string font = "system";
	std::string accent; // RRGGBB или пусто — цвет темы
	std::string time = "off"; // время трека: off|elapsed|remaining|elapsed_total|elapsed_remaining
	int scale = 200; // страница рисуется в 2× (карточка остаётся чёткой при увеличении рамкой в сцене)
	int show_for = 0; // секунд после смены трека; 0 — показывать всегда
	bool hide_on_pause = false;
	bool show_progress = true;
	bool outline = false; // thin light edge around the card
	std::string anim = "fade";     // appearing and track change: fade|slide|pop|none
	std::string radius = "round";  // corners: round|soft|square
	std::string shadow = "soft";   // soft|none|strong
	bool show_cover = true;
	bool show_artist = true;
	bool show_album = false; // after the artist in every theme ("Vinyl record" always shows it)
	std::string label;       // small line above the title ("Now playing"); empty: none. Not in "Strip"
	std::string idle;        // text on the card when nothing plays; empty: the card hides
	// Festive look (web/widget/festive.js). It draws the whole card, so background, corners, shadow, outline and bar
	// color are not used with it.
	std::string festive = "off";   // off|dusk|tree|kraft|box|bulbs|garland
	std::string festive_variant;   // dusk: dusk|night|dawn; tree: whole|near
	std::string festive_color;     // depends on the look; bulbs: "custom" takes festive_custom
	std::string festive_custom;    // RRGGBB
	std::string blink = "turn";    // lights: turn|soft|run|spark|still
	std::string motion = "full";   // full|calm|off
};

struct ThemeSize {
	int width;
	int height;
};

// Festive cards are larger and reach over their edge (bow, bulbs, fir branches), so the page has wider margins.
// The numbers must stay equal to SIZE and size() in web/widget/festive.js.
ThemeSize festive_size(const Look &look)
{
	struct Margins {
		int side, top, bottom;
	};
	static const struct {
		const char *id;
		Margins card, strip;
		int tall_compact, tall_vinyl; // height of the vertical card
	} looks[] = {{"dusk", {12, 28, 14}, {12, 22, 12}, 368, 438},    {"tree", {12, 12, 14}, {12, 12, 12}, 338, 382},
		     {"kraft", {12, 12, 14}, {12, 12, 12}, 350, 394},   {"box", {16, 52, 14}, {16, 34, 12}, 352, 396},
		     {"bulbs", {40, 40, 40}, {24, 24, 24}, 336, 380},   {"garland", {42, 44, 14}, {26, 26, 12}, 352, 396}};
	const auto *f = &looks[0];
	for (const auto &l : looks)
		if (look.festive == l.id)
			f = &l;
	if (look.theme == kThemeStrip)
		return ThemeSize{440 + 2 * f->strip.side, 50 + f->strip.top + f->strip.bottom};
	const bool vinyl = look.theme == kThemeVinyl, tall = look.layout == "vertical";
	ThemeSize s = tall ? (vinyl ? ThemeSize{310, f->tall_vinyl} : ThemeSize{260, f->tall_compact})
			   : (vinyl ? ThemeSize{590, 184} : ThemeSize{480, 130});
	if (!vinyl || tall)
		s.height += (look.label.empty() ? 0 : 18) + (look.time == "off" ? 0 : 18);
	return ThemeSize{s.width + 2 * f->card.side, s.height + f->card.top + f->card.bottom};
}

// Размер страницы = карточка + отступ 12 px со всех сторон (см. web/widget/style.css), умноженный на масштаб.
ThemeSize look_size(const Look &look)
{
	if (look.festive != "off") {
		const ThemeSize f = festive_size(look);
		return ThemeSize{(f.width * look.scale + 50) / 100, (f.height * look.scale + 50) / 100};
	}
	const bool vinyl = look.theme == kThemeVinyl;
	if (look.theme == kThemeStrip) // one line, always horizontal
		return ThemeSize{(464 * look.scale + 50) / 100, (68 * look.scale + 50) / 100};
	ThemeSize s = look.layout == "vertical" ? (vinyl ? ThemeSize{312, 408} : ThemeSize{256, 336})
						 : (vinyl ? ThemeSize{600, 200} : ThemeSize{500, 140});
	if (look.layout == "vertical" && look.time != "off")
		s.height += 20; // строка времени под полосой
	if (!look.label.empty() && (!vinyl || look.layout == "vertical"))
		s.height += 18; // подпись над треком (горизонтальной «Пластинке» хватает места)
	s.width = (s.width * look.scale + 50) / 100;
	s.height = (s.height * look.scale + 50) / 100;
	return s;
}

// Цвет OBS хранится как 0xAABBGGRR.
std::string color_hex(long long c)
{
	char buf[8];
	snprintf(buf, sizeof(buf), "%02x%02x%02x", (unsigned)(c & 0xff), (unsigned)((c >> 8) & 0xff),
		 (unsigned)((c >> 16) & 0xff));
	return buf;
}

std::string percent_encode(const std::string &s)
{
	static const char *hex = "0123456789ABCDEF";
	std::string out;
	for (unsigned char c : s) {
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
		    c == '.' || c == '~') {
			out.push_back(static_cast<char>(c));
		} else {
			out.push_back('%');
			out.push_back(hex[c >> 4]);
			out.push_back(hex[c & 0xF]);
		}
	}
	return out;
}

// Карточку отдаёт встроенный сервер; если он не запустился — страница с понятной ошибкой.
std::string widget_url(const Look &look)
{
	std::string base = runtime_base_url();
	if (!base.empty()) {
		std::string url = base + "/widget?theme=" + look.theme;
		if (look.layout != "horizontal" && look.theme != kThemeStrip)
			url += "&layout=" + look.layout;
		const bool plain = look.festive == "off";
		if (plain && look.outline)
			url += "&outline=1";
		if (plain && look.bg != "dark")
			url += "&bg=" + look.bg;
		if (plain && look.bg_alpha > 0)
			url += "&bgAlpha=" + std::to_string(look.bg_alpha);
		if (look.font != "system")
			url += "&font=" + look.font;
		if (plain && !look.accent.empty())
			url += "&accent=" + look.accent;
		if (look.scale != 100)
			url += "&scale=" + std::to_string(look.scale / 100) + "." + (look.scale % 100 < 10 ? "0" : "") +
			       std::to_string(look.scale % 100);
		if (look.time != "off")
			url += "&time=" + look.time;
		if (look.show_for > 0)
			url += "&showFor=" + std::to_string(look.show_for);
		if (look.hide_on_pause)
			url += "&hideOnPause=1";
		if (!look.show_progress)
			url += "&progress=0";
		if (look.anim != "fade")
			url += "&anim=" + look.anim;
		if (plain && look.radius != "round")
			url += "&radius=" + look.radius;
		if (plain && look.shadow != "soft")
			url += "&shadow=" + look.shadow;
		if (!look.show_cover)
			url += "&cover=0";
		if (!look.show_artist)
			url += "&artist=0";
		if (look.show_album)
			url += "&album=1";
		if (!look.label.empty())
			url += "&label=" + percent_encode(look.label);
		if (!look.idle.empty())
			url += "&idle=" + percent_encode(look.idle);
		if (!plain) {
			url += "&winter=" + look.festive;
			if (!look.festive_variant.empty())
				url += "&wv=" + look.festive_variant;
			if (!look.festive_color.empty())
				url += "&wc=" + look.festive_color;
			if (look.festive_color == "custom")
				url += "&wcc=" + look.festive_custom;
			if (look.blink != "turn")
				url += "&blink=" + look.blink;
			if (look.motion != "full")
				url += "&motion=" + look.motion;
		}
		return url;
	}
	std::string html =
		"<!doctype html><meta charset=utf-8><style>html,body{margin:0;background:transparent;"
		"font:600 18px 'Segoe UI',sans-serif;color:#fff}div{margin:12px;padding:18px 22px;border-radius:16px;"
		"background:rgba(150,30,30,.85)}</style><div>Trackspin: the background program did not start "
		"(agent is not running). See OBS log.</div>";
	return "data:text/html;charset=utf-8," + percent_encode(html);
}

// The chosen festive look; a value this version doesn't know counts as "off".
std::string festive_look(obs_data_t *settings)
{
	const std::string v = obs_data_get_string(settings, "winter_look");
	for (const char *id : {"dusk", "tree", "kraft", "box", "bulbs", "garland"})
		if (v == id)
			return v;
	return "off";
}

struct Card {
	obs_source_t *self = nullptr;
	obs_source_t *browser = nullptr;
	Look look;
	std::string applied_base;
	std::string position = "manual"; // автовыравнивание в сцене: manual или top_left…bottom_right
	int margin = 40;                 // отступ от края сцены, px
	float align_timer = 0.0f; // адрес агента, с которым открыта карточка
	std::string simple_card_msg; // result of "Create a simple card", shown in the properties
	// "Apply port" restarts the agent about 2 s later: until its address changes, the properties say "Switching…",
	// then card_tick asks OBS to rebuild them so "Now listening on" and the API links show the new port.
	bool port_pending = false;
	std::string port_pending_from;
	float port_pending_time = 0.0f;
	// Status shown in this card's properties (Status::sig at the last put_status); empty until they are opened.
	// card_tick compares it with the background check and rebuilds the window when they differ. Under g_status_mu.
	std::string status_shown;
	float status_timer = 0.0f;
	obs_hotkey_id reveal_hotkey = OBS_INVALID_HOTKEY_ID; // "Show the card for a few seconds"
	int reveal_seconds = 10;                             // the same N as "for N seconds after a track change"
	// Festive looks only (draw_with_glow). The render thread reads festive; the textures belong to the graphics thread.
	std::atomic<bool> festive{false};
	gs_texrender_t *page = nullptr;
	gs_effect_t *glow = nullptr;
	bool glow_failed = false;
};

// The status in an open properties window follows the player by itself. OBS can't change one line of that window,
// only rebuild all of it (obs_source_update_properties), so a background thread reads the status every 1.5 s and
// card_tick asks for a rebuild when it differs from what the window shows. Not while the user works in OBS: a rebuild
// would move the cursor out of a text field or close an open list.
std::mutex g_status_mu;
std::string g_status_latest; // Status::sig from the background check; under g_status_mu
std::atomic<bool> g_status_run{false};
std::atomic<int> g_cards{0};
std::thread g_status_thread;

// OBS is the active program and the user typed, clicked or scrolled in the last 2.5 s.
bool user_busy()
{
#ifdef _WIN32
	DWORD pid = 0;
	GetWindowThreadProcessId(GetForegroundWindow(), &pid);
	if (pid != GetCurrentProcessId())
		return false;
	LASTINPUTINFO li = {sizeof(li), 0};
	return GetLastInputInfo(&li) && GetTickCount() - li.dwTime < 2500;
#else
	return false;
#endif
}

void status_loop(); // below read_status


// The card is a page in OBS's Browser source (obs-browser). Some OBS copies lack it: files removed, a broken
// install, a build without it. The type is registered by the time sources are created and properties are shown.
bool browser_available()
{
	return obs_source_get_display_name("browser_source") != nullptr;
}

void apply_browser_settings(Card *card)
{
	if (!card->browser)
		return;
	ThemeSize size = look_size(card->look);
	card->applied_base = runtime_base_url();
	obs_data_t *s = obs_data_create();
	obs_data_set_bool(s, "is_local_file", false);
	obs_data_set_string(s, "url", widget_url(card->look).c_str());
	obs_data_set_int(s, "width", size.width);
	obs_data_set_int(s, "height", size.height);
	obs_data_set_bool(s, "shutdown", false);
	obs_data_set_bool(s, "restart_when_active", false);
	obs_data_set_bool(s, "reroute_audio", false);
	obs_source_update(card->browser, s);
	obs_data_release(s);
}

const char *card_get_name(void *)
{
	return obs_module_text("SourceName");
}

void card_update(void *data, obs_data_t *settings)
{
	auto *card = static_cast<Card *>(data);
	auto str = [&](const char *key, const char *fallback) {
		const char *v = obs_data_get_string(settings, key);
		return std::string((v && *v) ? v : fallback);
	};
	Look &look = card->look;
	look.theme = str("theme", kThemeCompact);
	look.layout = str("layout", "horizontal");
	look.outline = obs_data_get_bool(settings, "card_outline");
	look.bg = str("background", "dark");
	look.bg_alpha = std::clamp((int)obs_data_get_int(settings, "bg_transparency"), 0, 100);
	look.font = str("font", "system");
	look.accent = obs_data_get_bool(settings, "accent_custom") ? color_hex(obs_data_get_int(settings, "accent"))
								   : std::string();
	look.time = str("time_format", "off");
	// Размер меняют рамкой источника в сцене, как у любого источника OBS; scale — внутреннее разрешение.
	look.hide_on_pause = str("pause_mode", "dim") == "hide";
	look.show_for = str("show_mode", "always") == "track" ? (int)obs_data_get_int(settings, "show_seconds") : 0;
	card->position = str("position", "manual");
	card->margin = (int)obs_data_get_int(settings, "position_margin");
	card->align_timer = 1.0f; // выровнять на ближайшем кадре
	look.show_progress = obs_data_get_bool(settings, "show_progress");
	look.anim = str("animation", "fade");
	look.radius = str("corners", "round");
	look.shadow = str("shadow", "soft");
	look.show_cover = obs_data_get_bool(settings, "show_cover");
	look.show_artist = obs_data_get_bool(settings, "show_artist");
	look.show_album = obs_data_get_bool(settings, "show_album");
	auto trimmed = [&](const char *key, size_t max) {
		std::string v = str(key, "");
		const size_t a = v.find_first_not_of(" \t\r\n"), b = v.find_last_not_of(" \t\r\n");
		v = a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
		if (v.size() > max) { // only bounds the URL (the card cuts by characters); never split a UTF-8 character
			while (max > 0 && (static_cast<unsigned char>(v[max]) & 0xC0) == 0x80)
				--max;
			v.resize(max);
		}
		return v;
	};
	look.label = trimmed("card_label", 160);
	look.idle = trimmed("idle_text", 240);
	look.festive = festive_look(settings);
	card->festive = look.festive != "off";
	look.festive_variant = look.festive == "dusk"   ? str("festive_sky", "dusk")
			       : look.festive == "tree" ? str("festive_tree", "whole")
							: "";
	look.festive_color = look.festive == "tree"      ? str("festive_balls", "red")
			     : look.festive == "kraft"   ? str("festive_twine", "red")
			     : look.festive == "box"     ? str("festive_box", "red")
			     : look.festive == "bulbs"   ? str("festive_bulbs", "multi")
			     : look.festive == "garland" ? str("festive_light", "warm")
							 : "";
	look.festive_custom = color_hex(obs_data_get_int(settings, "festive_bulbs_custom"));
	look.blink = str("festive_blink", "turn");
	look.motion = str("festive_motion", "full");
	card->reveal_seconds = (int)obs_data_get_int(settings, "show_seconds");
	apply_browser_settings(card);

	RuntimeOptions opts;
	opts.yandex = obs_data_get_bool(settings, "svc_yandex");
	opts.vk = obs_data_get_bool(settings, "svc_vk");
	opts.spotify = obs_data_get_bool(settings, "svc_spotify");
	opts.appleMusic = obs_data_get_bool(settings, "svc_apple_music");
	opts.youtubeMusic = obs_data_get_bool(settings, "svc_youtube_music");
	opts.soundcloud = obs_data_get_bool(settings, "svc_soundcloud");
	opts.deezer = obs_data_get_bool(settings, "svc_deezer");
	opts.tidal = obs_data_get_bool(settings, "svc_tidal");
	opts.amazonMusic = obs_data_get_bool(settings, "svc_amazon_music");
	opts.youtube = obs_data_get_bool(settings, "svc_youtube");
	opts.otherPlayers = obs_data_get_bool(settings, "other_players");
	opts.videoPlayers = obs_data_get_bool(settings, "video_players");
	opts.browser_without_extension = obs_data_get_bool(settings, "browser_smtc");
	opts.demo = obs_data_get_bool(settings, "demo");
	// «Не показывать»: каждая строка — исполнитель, название или «Исполнитель - Название».
	std::string text = obs_data_get_string(settings, "blocklist_text");
	for (size_t pos = 0; pos <= text.size();) {
		size_t nl = text.find('\n', pos);
		std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
		while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
			line.pop_back();
		if (!line.empty())
			opts.blocklist.push_back(line);
		if (nl == std::string::npos)
			break;
		pos = nl + 1;
	}
	// Записи из прежнего списка-виджета (версии до этой) тоже учитываем.
	obs_data_array_t *bl = obs_data_get_array(settings, "blocklist");
	for (size_t i = 0, n = bl ? obs_data_array_count(bl) : 0; i < n; ++i) {
		obs_data_t *item = obs_data_array_item(bl, i);
		const char *v = obs_data_get_string(item, "value");
		if (v && *v)
			opts.blocklist.push_back(v);
		obs_data_release(item);
	}
	obs_data_array_release(bl);
	if (obs_data_get_bool(settings, "text_files"))
		opts.output_dir = obs_data_get_string(settings, "text_files_dir");
	runtime_set_options(opts);
	// "Local port" is applied only by its "Apply" button (local_port_apply_clicked): OBS calls update on every
	// keystroke, and applying "4", "45", "450" would restart the agent on each of them.
}

// Hotkey "Show the card for a few seconds": the page gets the event through obs-browser's javascript_event and keeps
// the card visible for N seconds, also on pause and outside "for N seconds after a track change".
void reveal_pressed(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	auto *card = static_cast<Card *>(data);
	if (!pressed || !card->browser)
		return;
	proc_handler_t *ph = obs_source_get_proc_handler(card->browser);
	if (!ph)
		return;
	const std::string json = "{\"seconds\":" + std::to_string(std::clamp(card->reveal_seconds, 1, 120)) + "}";
	calldata_t cd;
	calldata_init(&cd);
	calldata_set_string(&cd, "eventName", "trackspinReveal");
	calldata_set_string(&cd, "jsonString", json.c_str());
	proc_handler_call(ph, "javascript_event", &cd);
	calldata_free(&cd);
}

void *card_create(obs_data_t *settings, obs_source_t *source)
{
	auto *card = new Card();
	card->self = source;
	// Without obs-browser, obs_source_create_private returns a placeholder source for the missing type rather
	// than NULL, so check the registered type itself.
	if (browser_available())
		card->browser = obs_source_create_private("browser_source", "trackspin-browser", nullptr);
	if (!card->browser) {
		obs_log(LOG_WARNING, "browser_source is not available: the card cannot be displayed");
		runtime_notice_no_browser();
	}
	if (obs_data_get_int(settings, "local_port") != runtime_manual_port())
		obs_data_set_int(settings, "local_port", runtime_manual_port());
	// Older versions kept the properties' status text in the settings; it would now hide the live status.
	obs_data_erase(settings, "status_now");
	obs_data_erase(settings, "status_sources");
	card_update(card, settings);
	card->reveal_hotkey =
		obs_hotkey_register_source(source, "trackspin.reveal", obs_module_text("Hotkey.Reveal"), reveal_pressed, card);
	++g_cards;
	if (!g_status_run.exchange(true))
		g_status_thread = std::thread(status_loop);
	return card;
}

void card_destroy(void *data)
{
	auto *card = static_cast<Card *>(data);
	if (card->reveal_hotkey != OBS_INVALID_HOTKEY_ID)
		obs_hotkey_unregister(card->reveal_hotkey);
	if (card->browser)
		obs_source_release(card->browser);
	if (card->page || card->glow) {
		obs_enter_graphics();
		gs_texrender_destroy(card->page);
		gs_effect_destroy(card->glow);
		obs_leave_graphics();
	}
	--g_cards;
	delete card;
}

void card_defaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, "theme", kThemeCompact);
	obs_data_set_default_string(settings, "layout", "horizontal");
	obs_data_set_default_string(settings, "background", "dark");
	obs_data_set_default_int(settings, "bg_transparency", 0);
	obs_data_set_default_string(settings, "font", "system");
	obs_data_set_default_bool(settings, "accent_custom", false);
	obs_data_set_default_int(settings, "accent", 0xff2b4ef0); // коралловый #F04E2B
	obs_data_set_default_string(settings, "time_format", "off");
	obs_data_set_default_bool(settings, "text_files", false);
	if (const std::string dir = runtime_config_path("now-playing"); !dir.empty())
		obs_data_set_default_string(settings, "text_files_dir", dir.c_str());
	obs_data_set_default_string(settings, "show_mode", "always");
	obs_data_set_default_int(settings, "show_seconds", 10);
	obs_data_set_default_string(settings, "position", "manual");
	obs_data_set_default_int(settings, "position_margin", 40);
	obs_data_set_default_string(settings, "pause_mode", "dim");
	obs_data_set_default_bool(settings, "show_progress", true);
	obs_data_set_default_string(settings, "animation", "fade");
	obs_data_set_default_string(settings, "corners", "round");
	obs_data_set_default_string(settings, "shadow", "soft");
	obs_data_set_default_bool(settings, "show_cover", true);
	obs_data_set_default_bool(settings, "show_artist", true);
	obs_data_set_default_bool(settings, "show_album", false);
	obs_data_set_default_string(settings, "winter_look", "off"); // off for everyone until they turn it on
	obs_data_set_default_string(settings, "festive_sky", "dusk");
	obs_data_set_default_string(settings, "festive_tree", "whole");
	obs_data_set_default_string(settings, "festive_balls", "red");
	obs_data_set_default_string(settings, "festive_twine", "red");
	obs_data_set_default_string(settings, "festive_box", "red");
	obs_data_set_default_string(settings, "festive_bulbs", "multi");
	obs_data_set_default_int(settings, "festive_bulbs_custom", 0xff20b5ff); // #FFB520
	obs_data_set_default_string(settings, "festive_light", "warm");
	obs_data_set_default_string(settings, "festive_blink", "turn");
	obs_data_set_default_string(settings, "festive_motion", "full");
	obs_data_set_default_bool(settings, "svc_yandex", true);
	obs_data_set_default_bool(settings, "svc_vk", true);
	obs_data_set_default_bool(settings, "svc_spotify", true);
	obs_data_set_default_bool(settings, "svc_apple_music", true);
	obs_data_set_default_bool(settings, "svc_youtube_music", true);
	obs_data_set_default_bool(settings, "svc_soundcloud", true);
	obs_data_set_default_bool(settings, "svc_deezer", true);
	obs_data_set_default_bool(settings, "svc_tidal", true);
	obs_data_set_default_bool(settings, "svc_amazon_music", true);
	obs_data_set_default_bool(settings, "svc_youtube", false);
	obs_data_set_default_bool(settings, "other_players", true);
	obs_data_set_default_bool(settings, "video_players", false);
	obs_data_set_default_bool(settings, "browser_smtc", false);
	obs_data_set_default_bool(settings, "demo", false);
	obs_data_set_default_bool(settings, "check_updates", true);
	obs_data_set_default_int(settings, "local_port", 0);
}

const char *service_name(const char *s)
{
	static const struct {
		const char *id, *key;
	} names[] = {{"yandex", "Service.Yandex"},        {"vk", "Service.Vk"},
		     {"spotify", "Service.Spotify"},      {"apple-music", "Service.AppleMusic"},
		     {"youtube-music", "Service.YouTubeMusic"}, {"youtube", "Service.YouTube"},
		     {"soundcloud", "Service.SoundCloud"}, {"deezer", "Service.Deezer"},
		     {"tidal", "Service.Tidal"},          {"amazon-music", "Service.AmazonMusic"}};
	for (const auto &n : names)
		if (!strcmp(s, n.id))
			return obs_module_text(n.key);
	return obs_module_text("Service.Unknown");
}

// Имя для статуса: у «других» плееров — их собственное имя (AIMP, VLC…).
std::string source_name(obs_data_t *d)
{
	const char *svc = obs_data_get_string(d, "service");
	const char *player = obs_data_get_string(d, "player");
	if (!strcmp(svc, "other") && player && *player)
		return player;
	return service_name(svc);
}

const char *browser_name(const char *app)
{
	static const struct {
		const char *id, *name;
	} names[] = {{"chrome", "Chrome"},   {"edge", "Edge"},       {"firefox", "Firefox"},
		     {"opera", "Opera"},     {"yandex-browser", "Yandex Browser"}};
	for (const auto &n : names)
		if (!strcmp(app, n.id))
			return n.name;
	return app;
}

std::string html_escape(const std::string &s)
{
	std::string out;
	for (char c : s) {
		if (c == '<')
			out += "&lt;";
		else if (c == '>')
			out += "&gt;";
		else if (c == '&')
			out += "&amp;";
		else
			out += c;
	}
	return out;
}

// Track text from players can be Hebrew or Arabic. Isolated (FSI…PDI) after an LRM, it can't turn the whole
// label right-to-left: "Playing", the times in the history and the separators stay in place.
std::string bidi_isolate(const std::string &text)
{
	return "\xE2\x80\x8E\xE2\x81\xA8" + text + "\xE2\x81\xA9";
}

// Состояние для окна свойств: что показывает карточка и какие плееры подключены (спрашиваем у агента).
struct Status {
	enum Level { Ok, Idle, Down } level = Ok;
	std::string now;
	std::string sources; // rich text: one line per source, already escaped
	bool demo = false;   // only the demo track: the card shows an example, not music
	std::string sig;     // everything above in one string: changes when the window should be rebuilt
	std::string update; // website build: a newer version on trackspin.app
	bool need_extension = false; // a browser plays without the extension: link to it after the text
};

// "Install the extension" → trackspin.app/extension: the page offers the store for the user's browser.
std::string extension_link()
{
	return std::string("<a href='") + obs_module_text("Link.ExtensionUrl") + "'>" +
	       obs_module_text("Link.Extension") + "</a>";
}

std::string replace_all(std::string text, const std::string &key, const std::string &value);

Status read_status()
{
	Status st;
	if (!browser_available()) {
		st.level = Status::Down;
		st.now = obs_module_text("Status.NoBrowser");
	}
	std::string health = runtime_get("/api/health");
	if (health.empty()) {
		st.level = Status::Down;
		st.now = obs_module_text("Status.AgentDown");
		st.sources = "—";
		st.sig = "down";
		return st;
	}
	obs_data_t *np = obs_data_create_from_json(runtime_get("/api/now-playing").c_str());
	// Without the Browser source keep that text; the player list below still helps.
	const bool no_browser = st.level == Status::Down;
	std::string shown_id, shown_key, shown_status;
	if (np && obs_data_get_bool(np, "active")) {
		shown_id = obs_data_get_string(np, "source");
		shown_status = obs_data_get_string(np, "status");
		shown_key = std::string(obs_data_get_string(np, "artist")) + "\n" + obs_data_get_string(np, "title");
	}
	if (!no_browser && !shown_id.empty()) {
		st.now = std::string(obs_module_text(shown_status == "playing" ? "Status.Playing" : "Status.Paused")) +
			 ": " + bidi_isolate(obs_data_get_string(np, "artist")) + " — " +
			 bidi_isolate(obs_data_get_string(np, "title")) + " · " + source_name(np);
	} else if (!no_browser) {
		st.level = Status::Idle;
		st.now = obs_module_text("Status.Nothing");
	}
	obs_data_release(np);

	obs_data_t *h = obs_data_create_from_json(health.c_str());
	if (h)
		st.update = obs_data_get_string(h, "updateAvailable");
	std::string hidden_title;
	if (h) {
		if (obs_data_t *hid = obs_data_get_obj(h, "hidden")) {
			hidden_title = obs_data_get_string(hid, "title");
			if (st.level == Status::Idle)
				st.now = std::string(obs_module_text("Status.Hidden")) + ": " +
					 bidi_isolate(obs_data_get_string(hid, "artist")) + " — " + bidi_isolate(hidden_title);
			obs_data_release(hid);
		} else if (const char *fb = obs_data_get_string(h, "filteredBrowser"); st.level == Status::Idle && fb && *fb) {
			// Only the browser's name: without the extension its track can be any tab title.
			st.now = replace_all(obs_module_text("Status.BrowserFiltered"), "%1", browser_name(fb));
			st.need_extension = true;
		}
	}
	// One line per source: what it is, whether it plays, and whether it is the one on the card (and if not, why).
	const RuntimeOptions opts = runtime_options();
	// Other players and unknown sites have their own switches and are not reported here.
	auto service_on = [&opts](const std::string &svc) {
		const std::pair<const char *, bool> on[] = {
			{"yandex", opts.yandex},           {"vk", opts.vk},           {"spotify", opts.spotify},
			{"apple-music", opts.appleMusic},  {"youtube-music", opts.youtubeMusic}, {"youtube", opts.youtube},
			{"soundcloud", opts.soundcloud},   {"deezer", opts.deezer},   {"tidal", opts.tidal},
			{"amazon-music", opts.amazonMusic}};
		for (const auto &o : on)
			if (svc == o.first)
				return o.second;
		return true;
	};
	obs_data_array_t *arr = h ? obs_data_get_array(h, "sources") : nullptr;
	const size_t n = arr ? obs_data_array_count(arr) : 0;
	std::set<std::string> ext_browsers; // a browser with the extension also shows up as its media session: skip that
	for (size_t i = 0; i < n; ++i) {
		obs_data_t *src = obs_data_array_item(arr, i);
		if (!strcmp(obs_data_get_string(src, "kind"), "extension"))
			ext_browsers.insert(obs_data_get_string(src, "app"));
		obs_data_release(src);
	}
	std::vector<std::string> lines;
	bool only_demo = n > 0;
	for (size_t i = 0; i < n; ++i) {
		obs_data_t *src = obs_data_array_item(arr, i);
		const std::string kind = obs_data_get_string(src, "kind");
		const std::string app = obs_data_get_string(src, "app");
		const std::string svc = obs_data_get_string(src, "service");
		const std::string status = obs_data_get_string(src, "status");
		const std::string id = obs_data_get_string(src, "id");
		const std::string title = obs_data_get_string(src, "title");
		std::string name;
		if (kind == "smtc-app") {
			name = source_name(src) + " (" + obs_module_text("Status.App") + ")";
		} else if (kind == "extension") {
			name = browser_name(app.c_str());
			if (!svc.empty() && svc != "unknown")
				name += ", " + std::string(service_name(svc.c_str()));
			name += std::string(" (") + obs_module_text("Status.Extension") + ")";
		} else if (kind == "smtc-browser") {
			if (ext_browsers.count(app)) {
				obs_data_release(src);
				continue;
			}
			name = std::string(browser_name(app.c_str())) + " (" + obs_module_text("Status.NoExtension") + ")";
		} else {
			name = obs_module_text("Status.Demo");
		}
		if (kind != "mock")
			only_demo = false;
		// The card merges one track from several sources (an app and a remote, a site and its media session).
		const bool on_card = !shown_id.empty() && (id == shown_id || (!title.empty() && shown_key.size() > 1 &&
									 shown_key.substr(shown_key.find('\n') + 1) == title &&
									 status == shown_status));
		const char *state;
		if (on_card)
			state = status == "playing" ? "Src.OnCardPlaying" : "Src.OnCardPaused";
		else if (status == "playing" && !service_on(svc))
			state = "Src.ServiceOff";
		else if (status == "playing" && kind == "smtc-browser" && !opts.browser_without_extension)
			state = "Src.NoExtension";
		else if (!hidden_title.empty() && title == hidden_title)
			state = "Src.Hidden";
		else if (status == "playing")
			state = shown_status == "playing" ? "Src.AlsoPlaying" : "Src.Playing";
		else if (status == "paused")
			state = "Src.Paused";
		else
			state = "Src.Stopped";
		const std::string line = html_escape(name) + " — " + html_escape(obs_module_text(state));
		if (std::find(lines.begin(), lines.end(), line) == lines.end())
			lines.push_back(line);
		obs_data_release(src);
	}
	obs_data_array_release(arr);
	obs_data_release(h);
	st.demo = only_demo;
	std::string list;
	for (const auto &l : lines)
		list += (list.empty() ? "" : "<br>") + l;
	st.sources = list.empty() ? html_escape(obs_module_text("Status.None")) : list;
	st.sig = std::to_string(st.level) + "\n" + st.now + "\n" + st.sources + "\n" + st.update +
		 (st.need_extension ? "\next" : "");
	return st;
}

void status_loop()
{
	while (g_status_run) {
		if (g_cards > 0) {
			const std::string sig = read_status().sig;
			std::lock_guard<std::mutex> lk(g_status_mu);
			g_status_latest = sig;
		}
		for (int i = 0; i < 15 && g_status_run; ++i)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
}

// Status text goes into the long description, not the source settings: OBS shows an info property's long
// description when its value is empty, keeping the caption on the left. Writing it into settings made OBS ask
// "unsaved changes?" on Cancel even when nothing was changed.
void put_status(obs_properties_t *props, Card *card)
{
	if (!props)
		return;
	Status st = read_status();
	if (card) {
		std::lock_guard<std::mutex> lk(g_status_mu);
		card->status_shown = st.sig;
	}
	// QLabel uses Qt::AutoText: a title like «<a href=…>» would become markup, so escape and wrap in <span>.
	// The demo track is an example, not music that plays: say so
	const bool demo = st.demo;
	// Nothing playing is normal, not a warning: the logo's orange instead of the theme's yellow. The exact #F04A26 is
	// too dim for small text, so it is lighter on dark themes (5:1 on the default one) and deeper on light ones.
	const bool nothing = st.level == Status::Idle && st.now == obs_module_text("Status.Nothing");
	const std::string color = !nothing                       ? ""
				  : obs_frontend_is_theme_dark() ? " style='color:#ff6a45'"
								 : " style='color:#b8341a'";
	const std::string now = "<span" + color + ">" +
				(demo ? std::string(obs_module_text("Status.DemoNow")) + " " : std::string()) +
				html_escape(st.now) + "</span>" + (st.need_extension ? "<br>" + extension_link() : std::string());
	const std::string sources = "<span>" + st.sources + "</span>";
	enum obs_text_info_type type = st.level == Status::Down               ? OBS_TEXT_INFO_ERROR
				       : st.level == Status::Idle && !nothing ? OBS_TEXT_INFO_WARNING
									      : OBS_TEXT_INFO_NORMAL;
	if (obs_property_t *p = obs_properties_get(props, "status_now")) {
		obs_property_set_long_description(p, now.c_str());
		obs_property_text_set_info_type(p, type);
	}
	if (obs_property_t *p = obs_properties_get(props, "status_sources")) {
		obs_property_set_long_description(p, sources.c_str());
		obs_property_text_set_info_type(p, st.level == Status::Down ? OBS_TEXT_INFO_ERROR : OBS_TEXT_INFO_NORMAL);
	}
	if (obs_property_t *p = obs_properties_get(props, "update_notice")) {
		// The agent accepts only a plain version ("0.2.3"); escape anyway, it goes into rich text.
		const std::string html = st.update.empty()
						 ? std::string()
						 : replace_all(obs_module_text("Update.Available"), "%1", html_escape(st.update)) +
							   " <a href='" + obs_module_text("Link.DownloadUrl") + "'>" +
							   obs_module_text("Update.Download") + "</a>";
		obs_property_set_long_description(p, html.c_str());
		obs_property_set_visible(p, !st.update.empty());
	}
	// Not next to an error. put_status also runs on "Check again", so the block disappears once a stream starts.
	if (obs_property_t *p = obs_properties_get(props, "grp_review"))
		obs_property_set_visible(p, st.level != Status::Down && runtime_review_due());
}

// ── Local port ───────────────────────────────────────────────────────────────────────────────────────────────
std::string replace_all(std::string text, const std::string &key, const std::string &value)
{
	for (size_t pos = text.find(key); pos != std::string::npos; pos = text.find(key, pos + value.size()))
		text.replace(pos, key.size(), value);
	return text;
}

// What the user should know about the port, from the agent's status file: it moved to a fallback port (and why:
// busy by which program, or reserved by Windows), or no port worked. Empty when 48210 (or the manual port) works.
std::string port_notice(enum obs_text_info_type &type)
{
	const std::string json = runtime_port_status();
	if (json.empty())
		return {};
	obs_data_t *d = obs_data_create_from_json(json.c_str());
	if (!d)
		return {};
	std::string msg;
	const bool ok = obs_data_get_bool(d, "ok");
	const std::string port = std::to_string(obs_data_get_int(d, "port"));
	if (!ok) {
		type = OBS_TEXT_INFO_ERROR;
		msg = replace_all(obs_module_text("Port.None"), "{list}", obs_data_get_string(d, "failedList"));
	} else if (obs_data_get_bool(d, "fallback")) {
		type = OBS_TEXT_INFO_WARNING;
		obs_data_array_t *arr = obs_data_get_array(d, "attempts");
		obs_data_t *first = arr && obs_data_array_count(arr) ? obs_data_array_item(arr, 0) : nullptr;
		const std::string result = first ? obs_data_get_string(first, "result") : "";
		if (result == "reserved") {
			std::string range = first ? obs_data_get_string(first, "range") : "";
			if (range.empty())
				range = std::to_string(obs_data_get_int(first, "port"));
			msg = replace_all(obs_module_text("Port.Reserved"), "{range}", range) + " " +
			      replace_all(obs_module_text("Port.AddressChanged"), "{port}", port);
		} else {
			std::string text = obs_module_text("Port.Busy");
			const long long pid = first ? obs_data_get_int(first, "pid") : 0;
			std::string process = first ? obs_data_get_string(first, "process") : "";
			if (process.empty())
				process = obs_module_text("Port.UnknownProcess");
			if (!pid)
				text = replace_all(text, " (PID {pid})", "");
			text = replace_all(text, "{wanted}", std::to_string(first ? obs_data_get_int(first, "port") : 48210));
			text = replace_all(text, "{process}", process);
			text = replace_all(text, "{pid}", std::to_string(pid));
			msg = replace_all(text, "{port}", port);
		}
		obs_data_release(first);
		obs_data_array_release(arr);
		// The browser extension finds Trackspin only on the 15 standard ports; elsewhere (the port remembered
		// when all of them were taken) the user has to enter it there.
		const long long p = obs_data_get_int(d, "port");
		const bool standard = (p >= 48210 && p <= 48214) || (p >= 42170 && p <= 42174) || (p >= 37210 && p <= 37214);
		if (!standard)
			msg += " " + replace_all(obs_module_text("Port.ExtensionHint"), "{port}", port);
	}
	obs_data_release(d);
	return msg;
}

void refresh_port_info(obs_properties_t *props);

// "Apply" next to "Local port": validate, switch the agent to the port (0 = automatic), update the warnings and
// "Now listening on". Applying here rather than on every change lets the user type the number: a property rebuild
// while typing takes the focus away from the field.
bool local_port_apply_clicked(obs_properties_t *props, obs_property_t *, void *data)
{
	auto *card = static_cast<Card *>(data);
	if (!card || !card->self)
		return false;
	obs_data_t *settings = obs_source_get_settings(card->self);
	const long long v = obs_data_get_int(settings, "local_port");
	const bool valid = v == 0 || (v >= 1024 && v <= 65535);
	const bool switching = valid && v != runtime_manual_port();
	if (switching) {
		card->port_pending = true;
		card->port_pending_from = runtime_base_url();
		card->port_pending_time = 0.0f;
		runtime_set_manual_port((int)v);
	}
	if (!valid)
		obs_data_set_int(settings, "local_port", runtime_manual_port());
	obs_data_release(settings);
	if (obs_property_t *dyn = obs_properties_get(props, "local_port_dynamic"))
		obs_property_set_visible(dyn, runtime_manual_port() >= 49152);
	if (obs_property_t *bad = obs_properties_get(props, "local_port_invalid"))
		obs_property_set_visible(bad, !valid);
	refresh_port_info(props);
	if (switching) {
		if (obs_property_t *cur = obs_properties_get(props, "local_port_current")) {
			const std::string text =
				v == 0 ? std::string(obs_module_text("LocalPort.SwitchingAuto"))
				       : replace_all(obs_module_text("LocalPort.Switching"), "%1", std::to_string(v));
			obs_property_set_description(cur, text.c_str());
			obs_property_set_visible(cur, true);
		}
	}
	return true;
}

// "Show advanced settings": sources beyond the music services, the port, the API. Opens by itself when the port
// has a problem (the notice in "Status" points there).
bool advanced_changed(obs_properties_t *props, obs_property_t *, obs_data_t *settings)
{
	enum obs_text_info_type type = OBS_TEXT_INFO_NORMAL;
	const bool port_problem = !port_notice(type).empty();
	const bool on = obs_data_get_bool(settings, "show_advanced") || port_problem;
	for (const char *g : {"grp_other", "grp_advanced"})
		if (obs_property_t *p = obs_properties_get(props, g))
			obs_property_set_visible(p, on);
	return true;
}

// "Check for updates" is a global plugin setting; the source settings only carry a copy (see sync_local_port).
bool check_updates_changed(obs_properties_t *, obs_property_t *, obs_data_t *settings)
{
	runtime_set_check_updates(obs_data_get_bool(settings, "check_updates"));
	return false;
}

void add_advanced_group(obs_properties_t *props, Card *card)
{
	obs_properties_t *adv = obs_properties_create();
	obs_property_t *port = obs_properties_add_int(adv, "local_port", obs_module_text("LocalPort"), 0, 65535, 1);
	obs_property_set_long_description(port, obs_module_text("LocalPort.Hint"));
	obs_properties_add_button2(adv, "local_port_apply", obs_module_text("LocalPort.Apply"), local_port_apply_clicked,
				   card);
	obs_property_t *dyn =
		obs_properties_add_text(adv, "local_port_dynamic", obs_module_text("LocalPort.Dynamic"), OBS_TEXT_INFO);
	obs_property_text_set_info_type(dyn, OBS_TEXT_INFO_WARNING);
	obs_property_text_set_info_word_wrap(dyn, true);
	obs_property_set_visible(dyn, runtime_manual_port() >= 49152);
	obs_property_t *bad =
		obs_properties_add_text(adv, "local_port_invalid", obs_module_text("LocalPort.Invalid"), OBS_TEXT_INFO);
	obs_property_text_set_info_type(bad, OBS_TEXT_INFO_WARNING);
	obs_property_text_set_info_word_wrap(bad, true);
	obs_property_set_visible(bad, false);
	obs_properties_add_text(adv, "local_port_current", "", OBS_TEXT_INFO); // refresh_port_info fills it
	if (!runtime_is_store()) { // the Microsoft Store updates its build itself
		obs_property_t *upd = obs_properties_add_bool(adv, "check_updates", obs_module_text("CheckUpdates"));
		obs_property_set_long_description(upd, obs_module_text("CheckUpdates.Description"));
		obs_property_set_modified_callback(upd, check_updates_changed);
	}
	obs_property_text_set_info_word_wrap(obs_properties_add_text(adv, "api_info", "", OBS_TEXT_INFO), true);
	obs_properties_add_group(props, "grp_advanced", obs_module_text("Group.Advanced"), OBS_GROUP_NORMAL, adv);
}

// The source settings carry a copy of the global "Local port": refreshed from the plugin setting whenever the
// source is created or its properties open, so a stale copy in another source never overrides it.
void sync_local_port(Card *card)
{
	obs_data_t *s = obs_source_get_settings(card->self);
	if (obs_data_get_int(s, "local_port") != runtime_manual_port())
		obs_data_set_int(s, "local_port", runtime_manual_port());
	if (obs_data_get_bool(s, "check_updates") != runtime_check_updates())
		obs_data_set_bool(s, "check_updates", runtime_check_updates());
	obs_data_release(s);
}

// Everything that depends on the agent's current port: the port notice, "Now listening on" and the API links.
// Called when the properties open and on "Refresh" (after the port changes the agent restarts on its own).
void refresh_port_info(obs_properties_t *props)
{
	if (obs_property_t *n = obs_properties_get(props, "port_notice")) {
		enum obs_text_info_type type = OBS_TEXT_INFO_WARNING;
		const std::string notice = port_notice(type);
		obs_property_set_description(n, ("<span>" + html_escape(notice) + "</span>").c_str());
		obs_property_text_set_info_type(n, type);
		obs_property_set_visible(n, !notice.empty());
	}
	const std::string base = runtime_base_url();
	if (obs_property_t *cur = obs_properties_get(props, "local_port_current")) {
		const std::string text =
			base.empty() ? std::string()
				     : replace_all(obs_module_text(runtime_manual_port() == 0 ? "LocalPort.CurrentAuto"
											   : "LocalPort.Current"),
						   "%1", base.substr(std::string("http://").size()));
		obs_property_set_description(cur, text.c_str());
		obs_property_set_visible(cur, !base.empty());
	}
	if (obs_property_t *api = obs_properties_get(props, "api_info")) {
		const std::string text = base.empty() ? std::string()
						      : std::string(obs_module_text("Api.Info")) + "<br>" + base +
								"/api/now-playing &nbsp;·&nbsp; " + base + "/events";
		obs_property_set_description(api, text.c_str());
		obs_property_set_visible(api, !base.empty());
	}
}


// Recent tracks open in the browser (a page of the agent) instead of growing the properties window.
bool history_open_clicked(obs_properties_t *, obs_property_t *, void *)
{
	const std::string base = runtime_base_url();
	if (base.empty())
		return false;
	const char *l = obs_get_locale();
	const std::string url = base + "/history?lang=" + (l && strncmp(l, "ru", 2) == 0 ? "ru" : "en");
#ifdef _WIN32
	ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
	return false;
}

// "Strip" is one line: no layout choice there.
bool theme_changed(obs_properties_t *props, obs_property_t *, obs_data_t *settings)
{
	const bool strip = strcmp(obs_data_get_string(settings, "theme"), kThemeStrip) == 0;
	if (obs_property_t *p = obs_properties_get(props, "layout"))
		obs_property_set_visible(p, !strip);
	return true;
}

// Custom bar color: only with the bar, and not with a festive look (it has its own bar).
void show_bar_options(obs_properties_t *props, obs_data_t *settings)
{
	const bool bar = obs_data_get_bool(settings, "show_progress") && festive_look(settings) == "off";
	obs_property_set_visible(obs_properties_get(props, "accent_custom"), bar);
	obs_property_set_visible(obs_properties_get(props, "accent"), bar && obs_data_get_bool(settings, "accent_custom"));
}

// "Festive look": shows the options of the chosen look and hides those of the ordinary card that it doesn't use (their
// values stay saved and work again when the look is off). Turning it on fills an empty "Label above the track" with
// "Now playing 🎄"; text the user wrote is never touched. Turning it off removes that label only if it is still the
// suggestion. OBS calls this every time the window opens, so winter_label remembers that the label was offered: a label
// the user cleared while the festive look is on stays empty.
bool winter_changed(obs_properties_t *props, obs_property_t *, obs_data_t *settings)
{
	const std::string look = festive_look(settings);
	const bool on = look != "off";
	auto show = [&](const char *key, bool visible) { obs_property_set_visible(obs_properties_get(props, key), visible); };
	for (const char *key : {"background", "bg_transparency", "card_outline", "corners", "shadow"})
		show(key, !on);
	show_bar_options(props, settings);
	show("festive_sky", look == "dusk");
	show("festive_tree", look == "tree");
	show("festive_balls", look == "tree");
	show("festive_twine", look == "kraft");
	show("festive_box", look == "box");
	show("festive_bulbs", look == "bulbs");
	show("festive_bulbs_custom",
	     look == "bulbs" && strcmp(obs_data_get_string(settings, "festive_bulbs"), "custom") == 0);
	show("festive_light", look == "garland");
	show("festive_blink", look == "tree" || look == "bulbs" || look == "garland");
	show("festive_motion", on);
	const std::string label = obs_data_get_string(settings, "card_label");
	const char *suggestion = obs_module_text("WinterLook.Label");
	const bool offered = obs_data_get_bool(settings, "winter_label");
	if (on && !offered) {
		if (label.find_first_not_of(" \t\r\n") == std::string::npos)
			obs_data_set_string(settings, "card_label", suggestion);
		obs_data_set_bool(settings, "winter_label", true);
	} else if (!on && offered) {
		if (label == suggestion)
			obs_data_set_string(settings, "card_label", "");
		obs_data_set_bool(settings, "winter_label", false);
	}
	return true;
}

bool status_refresh_clicked(obs_properties_t *props, obs_property_t *, void *data)
{
	put_status(props, static_cast<Card *>(data));
	refresh_port_info(props);
	return true;
}

// The same Store page for everyone, whatever they think of Trackspin: no question first, no reward. Whether a review
// was written is not known. The answer is saved only when the Store really opened.
bool review_open_clicked(obs_properties_t *props, obs_property_t *, void *)
{
#ifdef _WIN32
	const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open",
							       L"ms-windows-store://review/?ProductId=9ND2QC0J6T09",
							       nullptr, nullptr, SW_SHOWNORMAL));
	if (r <= 32) {
		obs_log(LOG_WARNING, "cannot open the Microsoft Store review page (error %d)", (int)r);
		return false;
	}
#endif
	runtime_review_done();
	obs_property_set_visible(obs_properties_get(props, "grp_review"), false);
	return true;
}

bool review_hide_clicked(obs_properties_t *props, obs_property_t *, void *)
{
	runtime_review_done();
	obs_property_set_visible(obs_properties_get(props, "grp_review"), false);
	return true;
}

// Последние 10 треков: «21:04  Исполнитель — Название». Пусто, если агент не отвечает или истории нет.

// Шапка: логотип, имя, версия и ссылки (QLabel понимает простой HTML).
std::string about_html()
{
	std::string logo;
	if (char *path = obs_module_file("header-logo.png")) {
		logo = path;
		bfree(path);
		for (char &c : logo)
			if (c == '\\')
				c = '/';
	}
	std::string html = "<table cellspacing=0 cellpadding=0><tr>";
	if (!logo.empty())
		html += "<td style='padding-right:10px'><img src='" + logo + "' width=40 height=40></td>";
	html += "<td><b style='font-size:15px'>Trackspin</b> " + std::string(PLUGIN_VERSION) + "<br><a href='" +
		obs_module_text("Link.SiteUrl") + "'>trackspin.app</a> &nbsp;·&nbsp; <a href='" +
		obs_module_text("Link.HelpUrl") + "'>" + obs_module_text("Link.Help") + "</a></td></tr></table>";
	return html;
}

obs_property_t *add_list(obs_properties_t *props, const char *key, const char *label,
			 std::initializer_list<std::pair<const char *, const char *>> items)
{
	obs_property_t *p = obs_properties_add_list(props, key, obs_module_text(label), OBS_COMBO_TYPE_LIST,
						    OBS_COMBO_FORMAT_STRING);
	for (const auto &it : items)
		obs_property_list_add_string(p, obs_module_text(it.first), it.second);
	return p;
}

// «Свой цвет полосы» имеет смысл, только когда полоса включена.
bool bar_options_changed(obs_properties_t *props, obs_property_t *, obs_data_t *settings)
{
	show_bar_options(props, settings);
	return true;
}

// Открыть папку с файлами в Проводнике (создаём, если её ещё нет).
bool open_folder_clicked(obs_properties_t *, obs_property_t *, void *data)
{
	auto *card = static_cast<Card *>(data);
	if (!card)
		return false;
	obs_data_t *s = obs_source_get_settings(card->self);
	std::string dir = obs_data_get_string(s, "text_files_dir");
	obs_data_release(s);
	if (dir.empty())
		return false;
	os_mkdirs(dir.c_str());
#ifdef _WIN32
	wchar_t *wdir = nullptr;
	if (os_utf8_to_wcs_ptr(dir.c_str(), 0, &wdir)) {
		ShellExecuteW(nullptr, L"open", wdir, nullptr, nullptr, SW_SHOWNORMAL);
		bfree(wdir);
	}
#endif
	return false;
}

bool behavior_changed(obs_properties_t *props, obs_property_t *, obs_data_t *settings)
{
	obs_property_set_visible(obs_properties_get(props, "show_seconds"),
				 strcmp(obs_data_get_string(settings, "show_mode"), "track") == 0);
	obs_property_set_visible(obs_properties_get(props, "position_margin"),
				 strcmp(obs_data_get_string(settings, "position"), "manual") != 0);
	return true;
}

#ifdef _WIN32
// ── Simple card from standard sources, for an OBS without the Browser source ──────────────────────────────────
// An Image source with cover.jpg and two Text (GDI+) sources with title.txt and artist.txt from the track files the
// agent already writes (TextFiles). Every source is marked in its private settings, so a second click finds the
// group instead of adding another one, and the parts are reused (as references) in other scenes.

constexpr const char *kSimpleMark = "trackspin_simple_card"; // value: "group", "cover", "title", "artist"

std::string fill(std::string text, std::initializer_list<std::string> args)
{
	int n = 1;
	for (const auto &a : args) {
		const std::string key = "%" + std::to_string(n++);
		size_t pos = text.find(key);
		if (pos != std::string::npos)
			text.replace(pos, key.size(), a);
	}
	return text;
}

std::string simple_mark(obs_source_t *src)
{
	obs_data_t *ps = obs_source_get_private_settings(src);
	std::string v = ps ? obs_data_get_string(ps, kSimpleMark) : "";
	obs_data_release(ps);
	return v;
}

void set_simple_mark(obs_source_t *src, const char *part)
{
	obs_data_t *ps = obs_source_get_private_settings(src);
	if (ps)
		obs_data_set_string(ps, kSimpleMark, part);
	obs_data_release(ps);
}

// Our group in this scene, or nullptr (not addref'd: valid while the scene is held).
obs_sceneitem_t *find_simple_group(obs_scene_t *scene)
{
	struct Ctx {
		obs_sceneitem_t *found = nullptr;
	} ctx;
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *param) {
			auto *c = static_cast<Ctx *>(param);
			if (obs_sceneitem_is_group(item) && simple_mark(obs_sceneitem_get_source(item)) == "group") {
				c->found = item;
				return false;
			}
			return true;
		},
		&ctx);
	return ctx.found;
}

// An existing part with this mark anywhere in OBS (addref'd), or nullptr.
obs_source_t *find_simple_part(const char *part)
{
	struct Ctx {
		const char *part;
		obs_source_t *found = nullptr;
	} ctx{part};
	obs_enum_sources(
		[](void *param, obs_source_t *src) {
			auto *c = static_cast<Ctx *>(param);
			if (simple_mark(src) == c->part) {
				c->found = obs_source_get_ref(src);
				return false;
			}
			return true;
		},
		&ctx);
	return ctx.found;
}

// OBS source names are unique: "Name", then "Name 2", "Name 3"…
std::string unique_name(const std::string &base)
{
	std::string name = base;
	for (int i = 2; i < 100; ++i) {
		obs_source_t *other = obs_get_source_by_name(name.c_str());
		if (!other)
			return name;
		obs_source_release(other);
		name = base + " " + std::to_string(i);
	}
	return name;
}

obs_data_t *text_settings(const std::string &file, int size, bool bold, long long color)
{
	obs_data_t *s = obs_data_create();
	obs_data_set_bool(s, "read_from_file", true);
	obs_data_set_string(s, "file", file.c_str());
	obs_data_set_int(s, "color", color);
	obs_data_t *font = obs_data_create();
	obs_data_set_string(font, "face", "Segoe UI");
	obs_data_set_int(font, "size", size);
	obs_data_set_string(font, "style", bold ? "Bold" : "Regular");
	obs_data_set_int(font, "flags", bold ? 1 : 0); // OBS_FONT_BOLD
	obs_data_set_obj(s, "font", font);
	obs_data_release(font);
	return s;
}

// Returns the part (addref'd): the existing one, or a new source.
obs_source_t *simple_part(const char *part, const char *type, const char *name_key, obs_data_t *settings)
{
	if (obs_source_t *src = find_simple_part(part))
		return src;
	const char *id = obs_get_latest_input_type_id(type);
	if (!id)
		return nullptr;
	obs_source_t *src = obs_source_create(id, unique_name(obs_module_text(name_key)).c_str(), settings, nullptr);
	if (src)
		set_simple_mark(src, part);
	return src;
}

bool create_simple_card_clicked(obs_properties_t *, obs_property_t *, void *data)
{
	auto *card = static_cast<Card *>(data);
	if (!card)
		return false;
	obs_source_t *scene_src = obs_frontend_get_current_scene();
	obs_scene_t *scene = obs_scene_from_source(scene_src);
	if (!scene) {
		obs_source_release(scene_src);
		return false;
	}
	const std::string scene_name = obs_source_get_name(scene_src);

	// Track files: turn them on in this source if they're off (default folder plugin_config\trackspin\now-playing).
	// Also on a second click: the simple card reads these files.
	obs_data_t *settings = obs_source_get_settings(card->self);
	std::string dir = obs_data_get_string(settings, "text_files_dir");
	if (dir.empty()) {
		dir = runtime_config_path("now-playing");
		obs_data_set_string(settings, "text_files_dir", dir.c_str());
	}
	if (char *abs = os_get_abs_path_ptr(dir.c_str())) { // portable OBS: the config path is relative
		dir = abs;
		bfree(abs);
	}
	while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\'))
		dir.pop_back();
	obs_data_set_string(settings, "text_files_dir", dir.c_str());
	obs_data_set_bool(settings, "text_files", true);
	obs_source_update(card->self, settings);
	obs_data_release(settings);
	os_mkdirs(dir.c_str());

	if (obs_sceneitem_t *group = find_simple_group(scene)) { // a second click: nothing to add
		card->simple_card_msg =
			fill(obs_module_text("NoBrowser.Exists"),
			     {scene_name, obs_source_get_name(obs_sceneitem_get_source(group))});
		obs_source_release(scene_src);
		return true;
	}

	obs_data_t *cover_s = obs_data_create();
	obs_data_set_string(cover_s, "file", (dir + "/cover.jpg").c_str());
	obs_data_set_bool(cover_s, "unload", false);
	obs_data_t *title_s = text_settings(dir + "/title.txt", 44, true, 0xFFFFFFFF);
	obs_data_t *artist_s = text_settings(dir + "/artist.txt", 32, false, 0xFFD0D0D0);
	obs_source_t *parts[3] = {simple_part("cover", "image_source", "SimpleCard.Cover", cover_s),
				  simple_part("title", "text_gdiplus", "SimpleCard.Title", title_s),
				  simple_part("artist", "text_gdiplus", "SimpleCard.Artist", artist_s)};
	obs_data_release(cover_s);
	obs_data_release(title_s);
	obs_data_release(artist_s);

	if (parts[0] && parts[1] && parts[2]) {
		obs_sceneitem_t *items[3] = {};
		const float xy[3][2] = {{0.0f, 0.0f}, {136.0f, 18.0f}, {136.0f, 74.0f}};
		for (int i = 0; i < 3; ++i) {
			items[i] = obs_scene_add(scene, parts[i]);
			vec2 pos;
			vec2_set(&pos, xy[i][0], xy[i][1]);
			if (items[i])
				obs_sceneitem_set_pos(items[i], &pos);
		}
		if (items[0]) { // the cover fits a 120×120 box whatever its size
			vec2 box;
			vec2_set(&box, 120.0f, 120.0f);
			obs_sceneitem_set_bounds_type(items[0], OBS_BOUNDS_SCALE_INNER);
			obs_sceneitem_set_bounds(items[0], &box);
		}
		const std::string name = unique_name(obs_module_text("SimpleCard.Group"));
		obs_sceneitem_t *group = items[0] && items[1] && items[2]
						 ? obs_scene_insert_group2(scene, name.c_str(), items, 3, true)
						 : nullptr;
		if (group) {
			set_simple_mark(obs_sceneitem_get_source(group), "group");
			obs_video_info ovi = {};
			if (obs_get_video_info(&ovi)) { // bottom left, 40 px from the edges
				vec2 at;
				vec2_set(&at, 40.0f, (float)ovi.base_height - 160.0f);
				obs_sceneitem_set_pos(group, &at);
			}
			card->simple_card_msg = fill(obs_module_text("NoBrowser.Created"), {name, scene_name, dir});
			obs_log(LOG_INFO, "simple card added to the current scene");
		} else {
			card->simple_card_msg = obs_module_text("NoBrowser.Failed");
		}
	} else {
		card->simple_card_msg = obs_module_text("NoBrowser.Failed");
		obs_log(LOG_WARNING, "simple card: Text (GDI+) or Image source is not available");
	}
	for (obs_source_t *p : parts)
		obs_source_release(p);
	obs_source_release(scene_src);
	return true;
}

// Top of the properties when OBS has no Browser source: why the card is empty, how to get it back, and the simple
// card as a fallback.
void add_no_browser_group(obs_properties_t *props, Card *card)
{
	obs_properties_t *g = obs_properties_create();
	obs_property_t *why = obs_properties_add_text(g, "nobrowser_text", obs_module_text("NoBrowser.Text"), OBS_TEXT_INFO);
	obs_property_text_set_info_type(why, OBS_TEXT_INFO_WARNING);
	obs_property_text_set_info_word_wrap(why, true);
	obs_property_text_set_info_word_wrap(
		obs_properties_add_text(g, "nobrowser_simple", obs_module_text("NoBrowser.Simple"), OBS_TEXT_INFO), true);
	obs_properties_add_button2(g, "nobrowser_create", obs_module_text("NoBrowser.Create"), create_simple_card_clicked,
				   card);
	if (card && !card->simple_card_msg.empty()) {
		const std::string msg = "<span>" + html_escape(card->simple_card_msg) + "</span>";
		obs_property_text_set_info_word_wrap(
			obs_properties_add_text(g, "nobrowser_result", msg.c_str(), OBS_TEXT_INFO), true);
	}
	obs_properties_add_group(props, "grp_nobrowser", obs_module_text("Group.NoBrowser"), OBS_GROUP_NORMAL, g);
}
#endif

// "Festive look": the look, then only the options that belong to it (winter_changed).
void add_festive_group(obs_properties_t *props)
{
	obs_properties_t *g = obs_properties_create();
	obs_property_t *winter = add_list(g, "winter_look", "WinterLook",
					  {{"WinterLook.Off", "off"},
					   {"WinterLook.Dusk", "dusk"},
					   {"WinterLook.Tree", "tree"},
					   {"WinterLook.Kraft", "kraft"},
					   {"WinterLook.Box", "box"},
					   {"WinterLook.Bulbs", "bulbs"},
					   {"WinterLook.Garland", "garland"}});
	obs_property_set_long_description(winter, obs_module_text("WinterLook.Description"));
	obs_property_set_modified_callback(winter, winter_changed);
	add_list(g, "festive_sky", "FestiveSky",
		 {{"FestiveSky.Dusk", "dusk"}, {"FestiveSky.Night", "night"}, {"FestiveSky.Dawn", "dawn"}});
	add_list(g, "festive_tree", "FestiveTree", {{"FestiveTree.Whole", "whole"}, {"FestiveTree.Near", "near"}});
	add_list(g, "festive_balls", "FestiveBalls",
		 {{"FestiveColor.Red", "red"}, {"FestiveColor.Gold", "gold"}, {"FestiveColor.Blue", "blue"}});
	add_list(g, "festive_twine", "FestiveTwine",
		 {{"FestiveColor.Red", "red"}, {"FestiveColor.Green", "green"}, {"FestiveColor.Blue", "blue"}});
	add_list(g, "festive_box", "FestiveBox",
		 {{"FestiveColor.Red", "red"},
		  {"FestiveColor.Green", "green"},
		  {"FestiveColor.Blue", "blue"},
		  {"FestiveColor.Pink", "pink"}});
	obs_property_t *bulbs = add_list(g, "festive_bulbs", "FestiveBulbs",
					 {{"FestiveBulbs.Multi", "multi"},
					  {"FestiveBulbs.Warm", "warm"},
					  {"FestiveBulbs.RedGreen", "redgreen"},
					  {"FestiveBulbs.Custom", "custom"}});
	obs_property_set_modified_callback(bulbs, winter_changed);
	obs_properties_add_color(g, "festive_bulbs_custom", obs_module_text("FestiveBulbs.CustomColor"));
	add_list(g, "festive_light", "FestiveLight",
		 {{"FestiveLight.Warm", "warm"}, {"FestiveLight.Cool", "cool"}, {"FestiveLight.Pink", "pink"}});
	add_list(g, "festive_blink", "FestiveBlink",
		 {{"FestiveBlink.Turn", "turn"},
		  {"FestiveBlink.Soft", "soft"},
		  {"FestiveBlink.Run", "run"},
		  {"FestiveBlink.Spark", "spark"},
		  {"FestiveBlink.Still", "still"}});
	obs_property_t *motion = add_list(g, "festive_motion", "FestiveMotion",
					  {{"FestiveMotion.Full", "full"},
					   {"FestiveMotion.Calm", "calm"},
					   {"FestiveMotion.Off", "off"}});
	obs_property_set_long_description(motion, obs_module_text("FestiveMotion.Description"));
	obs_properties_add_group(props, "grp_festive", obs_module_text("Group.Festive"), OBS_GROUP_NORMAL, g);
}

obs_properties_t *card_properties(void *data)
{
	auto *card = static_cast<Card *>(data);
	obs_properties_t *props = obs_properties_create();

	obs_property_t *about = obs_properties_add_text(props, "about", about_html().c_str(), OBS_TEXT_INFO);
	obs_property_text_set_info_word_wrap(about, false);
	obs_property_t *upd = obs_properties_add_text(props, "update_notice", "", OBS_TEXT_INFO); // put_status fills it
	obs_property_text_set_info_word_wrap(upd, true);
	obs_property_set_visible(upd, false);
	if (runtime_is_store()) {
		obs_properties_t *review = obs_properties_create();
		obs_property_text_set_info_word_wrap(
			obs_properties_add_text(review, "review_text", obs_module_text("Review.Text"), OBS_TEXT_INFO), true);
		obs_properties_add_button2(review, "review_open", obs_module_text("Review.Open"), review_open_clicked, nullptr);
		obs_properties_add_button2(review, "review_hide", obs_module_text("Review.Hide"), review_hide_clicked, nullptr);
		obs_property_t *g = obs_properties_add_group(props, "grp_review", obs_module_text("Review.Title"),
							     OBS_GROUP_NORMAL, review);
		obs_property_set_visible(g, false); // put_status shows it when it's time
	}
#ifdef _WIN32
	if (!browser_available())
		add_no_browser_group(props, card);
#endif

	if (card)
		sync_local_port(card);
	obs_properties_t *status = obs_properties_create();
	obs_property_text_set_info_word_wrap(obs_properties_add_text(status, "port_notice", "", OBS_TEXT_INFO), true);
	obs_property_text_set_info_word_wrap(
		obs_properties_add_text(status, "status_now", obs_module_text("Status.Now"), OBS_TEXT_INFO), true);
	obs_property_text_set_info_word_wrap(
		obs_properties_add_text(status, "status_sources", obs_module_text("Status.Connected"), OBS_TEXT_INFO),
		true);
	obs_properties_add_button2(status, "status_refresh", obs_module_text("Status.Refresh"), status_refresh_clicked,
				   card);
	obs_properties_add_button2(status, "history_open", obs_module_text("History.Open"), history_open_clicked, card);
	obs_property_t *demo = obs_properties_add_bool(status, "demo", obs_module_text("Demo"));
	obs_property_set_long_description(demo, obs_module_text("Demo.Description"));
	obs_properties_add_group(props, "grp_status", obs_module_text("Group.Status"), OBS_GROUP_NORMAL, status);

	put_status(props, card);

	obs_properties_t *look = obs_properties_create();
	add_list(look, "theme", "Theme",
		 {{"Theme.Compact", kThemeCompact}, {"Theme.Vinyl", kThemeVinyl}, {"Theme.Strip", kThemeStrip}});
	obs_property_set_modified_callback(obs_properties_get(look, "theme"), theme_changed);
	add_list(look, "layout", "Layout", {{"Layout.Horizontal", "horizontal"}, {"Layout.Vertical", "vertical"}});
	add_list(look, "background", "Background",
		 {{"Background.Dark", "dark"},
		  {"Background.Light", "light"},
		  {"Background.Cover", "cover"},
		  {"Background.Blur", "blur"}});
	obs_property_int_set_suffix(
		obs_properties_add_int_slider(look, "bg_transparency", obs_module_text("BgTransparency"), 0, 100, 5), "%");
	add_list(look, "font", "Font",
		 {{"Font.System", "system"}, {"Font.Onest", "onest"}, {"Font.Unbounded", "unbounded"}});
	obs_property_t *ol = obs_properties_add_bool(look, "card_outline", obs_module_text("Outline"));
	obs_property_set_long_description(ol, obs_module_text("Outline.Description"));
	add_list(look, "corners", "Corners",
		 {{"Corners.Round", "round"}, {"Corners.Soft", "soft"}, {"Corners.Square", "square"}});
	add_list(look, "shadow", "Shadow",
		 {{"Shadow.Soft", "soft"}, {"Shadow.None", "none"}, {"Shadow.Strong", "strong"}});
	obs_properties_add_bool(look, "show_cover", obs_module_text("ShowCover"));
	obs_properties_add_bool(look, "show_artist", obs_module_text("ShowArtist"));
	obs_property_t *album = obs_properties_add_bool(look, "show_album", obs_module_text("ShowAlbum"));
	obs_property_set_long_description(album, obs_module_text("ShowAlbum.Description"));
	obs_property_t *lbl = obs_properties_add_text(look, "card_label", obs_module_text("CardLabel"), OBS_TEXT_DEFAULT);
	obs_property_set_long_description(lbl, obs_module_text("CardLabel.Description"));
	obs_property_t *pos = add_list(look, "position", "Position",
				       {{"Position.Manual", "manual"},
					{"Position.TopLeft", "top_left"},
					{"Position.TopCenter", "top_center"},
					{"Position.TopRight", "top_right"},
					{"Position.MiddleLeft", "middle_left"},
					{"Position.Center", "center"},
					{"Position.MiddleRight", "middle_right"},
					{"Position.BottomLeft", "bottom_left"},
					{"Position.BottomCenter", "bottom_center"},
					{"Position.BottomRight", "bottom_right"}});
	obs_property_set_long_description(pos, obs_module_text("Position.Description"));
	obs_property_set_modified_callback(pos, behavior_changed);
	obs_property_t *margin =
		obs_properties_add_int(look, "position_margin", obs_module_text("PositionMargin"), 0, 400, 4);
	obs_property_int_set_suffix(margin, " px");
	obs_properties_add_group(props, "grp_look", obs_module_text("Group.Look"), OBS_GROUP_NORMAL, look);
	add_festive_group(props);

	obs_properties_t *time = obs_properties_create();
	obs_property_t *bar = obs_properties_add_bool(time, "show_progress", obs_module_text("ShowProgress"));
	obs_property_set_modified_callback(bar, bar_options_changed);
	obs_property_t *ac = obs_properties_add_bool(time, "accent_custom", obs_module_text("AccentCustom"));
	obs_property_set_modified_callback(ac, bar_options_changed);
	obs_properties_add_color(time, "accent", obs_module_text("Accent"));
	add_list(time, "time_format", "TimeFormat",
		 {{"TimeFormat.Off", "off"},
		  {"TimeFormat.Elapsed", "elapsed"},
		  {"TimeFormat.Remaining", "remaining"},
		  {"TimeFormat.ElapsedTotal", "elapsed_total"},
		  {"TimeFormat.ElapsedRemaining", "elapsed_remaining"}});
	obs_properties_add_group(props, "grp_time", obs_module_text("Group.Time"), OBS_GROUP_NORMAL, time);

	obs_properties_t *behavior = obs_properties_create();
	obs_property_t *show = add_list(behavior, "show_mode", "ShowMode",
					{{"ShowMode.Always", "always"}, {"ShowMode.Track", "track"}});
	obs_property_set_modified_callback(show, behavior_changed);
	obs_property_t *secs =
		obs_properties_add_int(behavior, "show_seconds", obs_module_text("ShowSeconds"), 3, 120, 1);
	obs_property_int_set_suffix(secs, obs_module_text("Unit.Seconds"));
	add_list(behavior, "pause_mode", "PauseMode", {{"PauseMode.Dim", "dim"}, {"PauseMode.Hide", "hide"}});
	add_list(behavior, "animation", "Animation",
		 {{"Animation.Fade", "fade"},
		  {"Animation.Slide", "slide"},
		  {"Animation.Pop", "pop"},
		  {"Animation.None", "none"}});
	obs_property_t *idle = obs_properties_add_text(behavior, "idle_text", obs_module_text("IdleText"), OBS_TEXT_DEFAULT);
	obs_property_set_long_description(idle, obs_module_text("IdleText.Description"));
	obs_property_text_set_info_word_wrap(
		obs_properties_add_text(behavior, "reveal_info", obs_module_text("Hotkey.Info"), OBS_TEXT_INFO), true);
	obs_property_t *bl =
		obs_properties_add_text(behavior, "blocklist_text", obs_module_text("Blocklist"), OBS_TEXT_MULTILINE);
	obs_property_set_long_description(bl, obs_module_text("Blocklist.Description"));
	std::string bl_help = std::string("<a href='") + obs_module_text("Link.HelpUrl") + "#blocklist'>" +
			      obs_module_text("Blocklist.Help") + "</a>";
	obs_properties_add_text(behavior, "blocklist_help", bl_help.c_str(), OBS_TEXT_INFO);
	obs_properties_add_group(props, "grp_behavior", obs_module_text("Group.Behavior"), OBS_GROUP_NORMAL, behavior);

	obs_properties_t *services = obs_properties_create();
	obs_property_text_set_info_word_wrap(
		obs_properties_add_text(services, "services_info", obs_module_text("Services.Info"), OBS_TEXT_INFO), true);
	static const char *const svc[][2] = {{"svc_yandex", "Service.Yandex"},
					      {"svc_vk", "Service.Vk"},
					      {"svc_spotify", "Service.Spotify"},
					      {"svc_youtube_music", "Service.YouTubeMusic"},
					      {"svc_apple_music", "Service.AppleMusic"},
					      {"svc_soundcloud", "Service.SoundCloud"},
					      {"svc_deezer", "Service.Deezer"},
					      {"svc_tidal", "Service.Tidal"},
					      {"svc_amazon_music", "Service.AmazonMusic"}};
	for (const auto &s : svc)
		obs_properties_add_bool(services, s[0], obs_module_text(s[1]));
	obs_properties_add_group(props, "grp_services", obs_module_text("Group.Services"), OBS_GROUP_NORMAL, services);

	// Файлы для других источников OBS (текст, изображение)
	obs_properties_t *files = obs_properties_create();
	obs_property_t *dir = obs_properties_add_path(files, "text_files_dir", obs_module_text("TextFiles.Dir"),
						      OBS_PATH_DIRECTORY, nullptr, nullptr);
	obs_property_set_long_description(dir, obs_module_text("TextFiles.Info"));
	obs_properties_add_button2(files, "text_files_open", obs_module_text("TextFiles.Open"), open_folder_clicked,
				   card);
	obs_properties_add_group(props, "text_files", obs_module_text("TextFiles"), OBS_GROUP_CHECKABLE, files);

	obs_property_t *more = obs_properties_add_bool(props, "show_advanced", obs_module_text("ShowAdvanced"));
	obs_property_set_modified_callback(more, advanced_changed);
	obs_properties_t *other = obs_properties_create();
	obs_properties_add_bool(other, "other_players", obs_module_text("OtherPlayers"));
	obs_properties_add_bool(other, "video_players", obs_module_text("VideoPlayers"));
	obs_properties_add_bool(other, "svc_youtube", obs_module_text("Service.YouTubeVideos"));
	obs_property_t *br = obs_properties_add_bool(other, "browser_smtc", obs_module_text("BrowserSmtc"));
	obs_property_set_long_description(br, obs_module_text("BrowserSmtc.Description"));
	// The description is a tooltip, where links can't be clicked: a line of its own.
	obs_properties_add_text(other, "extension_link", extension_link().c_str(), OBS_TEXT_INFO);
	obs_properties_add_group(props, "grp_other", obs_module_text("Group.Other"), OBS_GROUP_NORMAL, other);
	add_advanced_group(props, card);
	refresh_port_info(props);

	// License terms and privacy policy at the very bottom, as links (OBS opens them in the browser).
	std::string legal = std::string("<a href='") + obs_module_text("Link.TermsUrl") + "'>" +
			    obs_module_text("Link.Terms") + "</a> &nbsp;·&nbsp; <a href='" +
			    obs_module_text("Link.PrivacyUrl") + "'>" + obs_module_text("Link.Privacy") + "</a>";
	obs_properties_add_text(props, "legal_links", legal.c_str(), OBS_TEXT_INFO);
	return props;
}

// OBS видит карточку в обычном размере, а браузер внутри рисует её в look.scale/100 раз крупнее.
uint32_t card_width(void *data)
{
	auto *card = static_cast<Card *>(data);
	return card->browser ? obs_source_get_width(card->browser) * 100 / card->look.scale : 0;
}

uint32_t card_height(void *data)
{
	auto *card = static_cast<Card *>(data);
	return card->browser ? obs_source_get_height(card->browser) * 100 / card->look.scale : 0;
}

// OBS blends in linear light, and its Browser source turns the page's half-transparent colors into darker ones: the glow
// of bulbs and fir lights becomes a gray halo on a light scene. The festive looks have such light outside the card, so
// for them the page goes to a texture first and is drawn in two steps that give the colors a browser would show on a
// black and on a white background: "Keep" dims the scene under the card, separately for red, green and blue, and
// "Add" puts the card's light on top. Opaque pixels come out the same as without this.
const char *const kGlowEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;

sampler_state def_sampler {
	Filter   = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};

struct VertInOut {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VertInOut VSDefault(VertInOut vert_in)
{
	VertInOut vert_out;
	vert_out.pos = mul(float4(vert_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = vert_in.uv;
	return vert_out;
}

float to_linear_channel(float u)
{
	return (u <= 0.04045) ? (u / 12.92) : pow((u + 0.055) / 1.055, 2.4);
}

float3 to_linear(float3 v)
{
	return float3(to_linear_channel(v.r), to_linear_channel(v.g), to_linear_channel(v.b));
}

float4 PSKeep(VertInOut vert_in) : TARGET
{
	float4 p = image.Sample(def_sampler, vert_in.uv);
	float3 light = min(p.rgb, float3(p.a, p.a, p.a));
	float rest = 1.0 - p.a;
	float3 cover = float3(1.0, 1.0, 1.0) + to_linear(light) - to_linear(light + float3(rest, rest, rest));
	return float4(saturate(cover), p.a);
}

float4 PSAdd(VertInOut vert_in) : TARGET
{
	float4 p = image.Sample(def_sampler, vert_in.uv);
	return float4(to_linear(p.rgb), 0.0);
}

technique Keep
{
	pass
	{
		vertex_shader = VSDefault(vert_in);
		pixel_shader  = PSKeep(vert_in);
	}
}

technique Add
{
	pass
	{
		vertex_shader = VSDefault(vert_in);
		pixel_shader  = PSAdd(vert_in);
	}
}
)";

// Returns false when it can't draw; the caller then draws the page the usual way.
bool draw_with_glow(Card *card)
{
	if (card->glow_failed)
		return false;
	if (!card->glow) {
		char *error = nullptr;
		card->glow = gs_effect_create(kGlowEffect, "trackspin-glow.effect", &error);
		if (!card->glow) {
			obs_log(LOG_WARNING, "festive look: the glow effect did not compile: %s", error ? error : "");
			card->glow_failed = true;
		}
		bfree(error);
		if (!card->glow)
			return false;
	}
	if (!card->page)
		card->page = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	const uint32_t w = obs_source_get_width(card->browser), h = obs_source_get_height(card->browser);
	if (!card->page || !w || !h)
		return false;
	gs_texrender_reset(card->page);
	if (!gs_texrender_begin(card->page, w, h))
		return false;
	vec4 clear;
	vec4_zero(&clear);
	gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
	gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
	obs_source_video_render(card->browser);
	gs_texrender_end(card->page);
	gs_texture_t *page = gs_texrender_get_texture(card->page);
	if (!page)
		return false;

	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_effect_set_texture(gs_effect_get_param_by_name(card->glow, "image"), page);
	gs_blend_function_separate(GS_BLEND_ZERO, GS_BLEND_INVSRCCOLOR, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	while (gs_effect_loop(card->glow, "Keep"))
		gs_draw_sprite(page, 0, w, h);
	gs_effect_set_texture(gs_effect_get_param_by_name(card->glow, "image"), page);
	gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_ONE, GS_BLEND_ZERO, GS_BLEND_ONE);
	while (gs_effect_loop(card->glow, "Add"))
		gs_draw_sprite(page, 0, w, h);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previous);
	return true;
}

void card_render(void *data, gs_effect_t *)
{
	auto *card = static_cast<Card *>(data);
	if (!card->browser)
		return;
	const float k = 100.0f / (float)card->look.scale;
	gs_matrix_push();
	gs_matrix_scale3f(k, k, 1.0f);
	if (!card->festive || !draw_with_glow(card))
		obs_source_video_render(card->browser);
	gs_matrix_pop();
}

// Автовыравнивание: ставим точку привязки элемента сцены в нужный угол/край, позицию — с отступом от края.
// Карточка растёт от своей точки привязки, поэтому при смене темы остаётся на месте.
struct AlignTarget {
	uint32_t align;
	float x, y;
};

bool position_target(const std::string &pos, float w, float h, float m, AlignTarget &t)
{
	const float cx = w / 2, cy = h / 2;
	static const struct {
		const char *id;
		uint32_t align;
		int hx, vy; // -1 край слева/сверху, 0 центр, 1 справа/снизу
	} table[] = {{"top_left", OBS_ALIGN_TOP | OBS_ALIGN_LEFT, -1, -1},
		     {"top_center", OBS_ALIGN_TOP, 0, -1},
		     {"top_right", OBS_ALIGN_TOP | OBS_ALIGN_RIGHT, 1, -1},
		     {"middle_left", OBS_ALIGN_LEFT, -1, 0},
		     {"center", OBS_ALIGN_CENTER, 0, 0},
		     {"middle_right", OBS_ALIGN_RIGHT, 1, 0},
		     {"bottom_left", OBS_ALIGN_BOTTOM | OBS_ALIGN_LEFT, -1, 1},
		     {"bottom_center", OBS_ALIGN_BOTTOM, 0, 1},
		     {"bottom_right", OBS_ALIGN_BOTTOM | OBS_ALIGN_RIGHT, 1, 1}};
	for (const auto &e : table) {
		if (pos != e.id)
			continue;
		t.align = e.align;
		t.x = e.hx < 0 ? m : e.hx > 0 ? w - m : cx;
		t.y = e.vy < 0 ? m : e.vy > 0 ? h - m : cy;
		return true;
	}
	return false;
}

struct AlignCtx {
	Card *card;
	float w, h;
};

bool align_item(obs_scene_t *, obs_sceneitem_t *item, void *param)
{
	auto *ctx = static_cast<AlignCtx *>(param);
	if (obs_sceneitem_get_source(item) != ctx->card->self)
		return true;
	vec2 scale;
	obs_sceneitem_get_scale(item, &scale);
	// Внутри страницы вокруг карточки прозрачный отступ 12 px — вычитаем, чтобы отступ считался от самой карточки.
	AlignTarget t;
	const float inner = 12.0f * scale.x;
	if (!position_target(ctx->card->position, ctx->w, ctx->h, (float)ctx->card->margin - inner, t))
		return true;
	if (t.align == OBS_ALIGN_CENTER || !(t.align & (OBS_ALIGN_LEFT | OBS_ALIGN_RIGHT)))
		t.x = ctx->w / 2;
	if (t.align == OBS_ALIGN_CENTER || !(t.align & (OBS_ALIGN_TOP | OBS_ALIGN_BOTTOM)))
		t.y = ctx->h / 2;
	vec2 pos;
	obs_sceneitem_get_pos(item, &pos);
	if (obs_sceneitem_get_alignment(item) != t.align)
		obs_sceneitem_set_alignment(item, t.align);
	if (fabsf(pos.x - t.x) > 0.5f || fabsf(pos.y - t.y) > 0.5f) {
		vec2 np = {};
		np.x = t.x;
		np.y = t.y;
		obs_sceneitem_set_pos(item, &np);
	}
	return true;
}

bool align_in_scene(void *param, obs_source_t *scene_source)
{
	obs_scene_t *scene = obs_scene_from_source(scene_source);
	if (scene)
		obs_scene_enum_items(scene, align_item, param);
	return true;
}

void align_card(Card *card)
{
	if (card->position == "manual")
		return;
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi))
		return;
	AlignCtx ctx{card, (float)ovi.base_width, (float)ovi.base_height};
	obs_enum_scenes(align_in_scene, &ctx);
}

// Сцены меняем в потоке интерфейса, а не в потоке отрисовки; источник к этому моменту мог быть удалён.
void align_task(void *param)
{
	obs_weak_source_t *weak = static_cast<obs_weak_source_t *>(param);
	obs_source_t *source = obs_weak_source_get_source(weak);
	obs_weak_source_release(weak);
	if (!source)
		return;
	if (auto *card = static_cast<Card *>(obs_obj_get_data(source)))
		align_card(card);
	obs_source_release(source);
}

// Rebuilds an open properties window of the source (UI thread). Takes ownership of the weak reference.
void update_properties_task(void *param)
{
	auto *weak = static_cast<obs_weak_source_t *>(param);
	if (obs_source_t *src = obs_weak_source_get_source(weak)) {
		obs_source_update_properties(src);
		obs_source_release(src);
	}
	obs_weak_source_release(weak);
}

// Агент мог перезапуститься на другом порту — тогда переоткрываем карточку.
void card_tick(void *data, float seconds)
{
	auto *card = static_cast<Card *>(data);
	// Раз в секунду: новые элементы сцены с нашим источником и сдвинутые вручную встают на место.
	card->align_timer += seconds;
	if (card->align_timer >= 1.0f) {
		card->align_timer = 0.0f;
		if (card->position != "manual")
			obs_queue_task(OBS_TASK_UI, align_task, obs_source_get_weak_source(card->self), false);
	}
	if (runtime_base_url() != card->applied_base)
		apply_browser_settings(card);
	card->status_timer += seconds;
	if (card->status_timer >= 1.0f) {
		card->status_timer = 0.0f;
		bool rebuild = false;
		{
			std::lock_guard<std::mutex> lk(g_status_mu);
			if (!card->status_shown.empty() && !g_status_latest.empty() && g_status_latest != card->status_shown &&
			    !user_busy()) {
				card->status_shown = g_status_latest; // once per change; the rebuild sets the real value
				rebuild = true;
			}
		}
		if (rebuild)
			obs_queue_task(OBS_TASK_UI, update_properties_task, obs_source_get_weak_source(card->self), false);
	}
	if (card->port_pending) {
		card->port_pending_time += seconds;
		const std::string base = runtime_base_url();
		if ((!base.empty() && base != card->port_pending_from) || card->port_pending_time > 8.0f) {
			card->port_pending = false;
			obs_queue_task(OBS_TASK_UI, update_properties_task, obs_source_get_weak_source(card->self), false);
		}
	}
}

// Через перечисление детей OBS активирует/показывает скрытый браузер вместе с нашим источником.
void card_enum_sources(void *data, obs_source_enum_proc_t enum_callback, void *param)
{
	auto *card = static_cast<Card *>(data);
	if (card->browser)
		enum_callback(card->self, card->browser, param);
}

// Своя иконка в списке источников (OBS 33+): OBS сам освобождает строку через bfree, obs_module_file отдаёт bmalloc.
const char *card_dark_icon(void *)
{
	return obs_module_file("source-icon-dark.svg");
}

const char *card_light_icon(void *)
{
	return obs_module_file("source-icon-light.svg");
}

// Поля get_dark_icon/get_light_icon появились в конце obs_source_info в OBS 33. Собираемся с заголовками 31,
// поэтому дописываем их сами и передаём больший размер только тем OBS, которые его знают.
struct SourceInfoV33 {
	obs_source_info base;
	const char *(*get_dark_icon)(void *type_data);
	const char *(*get_light_icon)(void *type_data);
};

} // namespace

void register_card_source()
{
	obs_source_info info = {};
	info.id = kSourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
	info.icon_type = OBS_ICON_TYPE_MEDIA;
	const bool custom_icons = obs_get_version() >= MAKE_SEMANTIC_VERSION(33, 0, 0);
	info.get_name = card_get_name;
	info.create = card_create;
	info.destroy = card_destroy;
	info.update = card_update;
	info.get_defaults = card_defaults;
	info.get_properties = card_properties;
	info.get_width = card_width;
	info.get_height = card_height;
	info.video_render = card_render;
	info.video_tick = card_tick;
	info.enum_active_sources = card_enum_sources;
	info.enum_all_sources = card_enum_sources;
	if (custom_icons) {
		SourceInfoV33 v33 = {};
		v33.base = info;
		v33.base.icon_type = OBS_ICON_TYPE_CUSTOM;
		v33.get_dark_icon = card_dark_icon;
		v33.get_light_icon = card_light_icon;
		obs_register_source_s(&v33.base, sizeof(v33));
	} else {
		obs_register_source(&info);
	}
}

void stop_card_source()
{
	if (g_status_run.exchange(false) && g_status_thread.joinable())
		g_status_thread.join();
}

} // namespace trackspin
