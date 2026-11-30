/*
 * twitch-chat-overlay — OBS plugin source
 *
 * Registers a "Twitch Chat Overlay" input source. Internally it drives an
 * obs-browser (browser_source) instance pointed at the bundled overlay.html,
 * passing all settings as URL query parameters. Chat connects to Twitch
 * anonymously — no API keys or tokens anywhere.
 */
#include <obs-module.h>
#include <obs.h>
#include <util/base.h>
#include <util/platform.h>

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <shlwapi.h>
#endif

#include <ctype.h>

/* obs-frontend-api is optional: it is what lets a plugin ask OBS to open the
   source's own browser window (the Interactions window). CMake links it when
   the package is found and defines TTO_HAS_FRONTEND_API. */
#if defined(TTO_HAS_FRONTEND_API)
#include <obs-frontend-api.h>
#endif

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("twitch-chat-overlay", "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Local Twitch chat overlay source (anonymous, no API)";
}

struct tto_source {
	obs_source_t *source;
	obs_source_t *child;
	uint32_t cx;
	uint32_t cy;
	char page[1400];     /* generated local page holding the current settings */
	uint32_t page_hash;  /* hash of the settings baked into page */
	bool local_page;
	obs_data_t *pending;   /* settings waiting for the debounce window */
	int64_t pending_ns;
};

/* forward declarations used by the Properties buttons */
static void apply_child_settings(obs_data_t *child_settings, obs_data_t *s,
				 struct tto_source *ctx);
static void flush_pending(struct tto_source *ctx);

/* ---------------------------------------------------------------- helpers */

static void url_encode(const char *src, char *dst, size_t dst_size,
		       bool for_path)
{
	static const char hex[] = "0123456789ABCDEF";
	size_t o = 0;

	if (!src) {
		if (dst_size)
			dst[0] = 0;
		return;
	}
	for (size_t i = 0; src[i] && o + 4 < dst_size; i++) {
		unsigned char c = (unsigned char)src[i];
		bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
			    (c >= '0' && c <= '9') || c == '-' || c == '_' ||
			    c == '.' || c == '~' || (for_path && c == '/');
		if (safe) {
			dst[o++] = (char)c;
		} else {
			dst[o++] = '%';
			dst[o++] = hex[c >> 4];
			dst[o++] = hex[c & 15];
		}
	}
	dst[o] = 0;
}

/* Builds the parameter string for the overlay from the plugin settings. */
static void build_params(char *dst, size_t dst_size, obs_data_t *s)
{
	char channel[300], mention[300], font[512];
	url_encode(obs_data_get_string(s, "channel"), channel, sizeof(channel),
		   false);
	url_encode(obs_data_get_string(s, "highlight_mention"), mention,
		   sizeof(mention), false);
	url_encode(obs_data_get_string(s, "ct_font"), font, sizeof(font), false);

	uint32_t bg = (uint32_t)obs_data_get_int(s, "ct_bg");
	uint32_t txt = (uint32_t)obs_data_get_int(s, "ct_text");
	uint32_t acc = (uint32_t)obs_data_get_int(s, "ct_accent");

	const char *bg_mode = obs_data_get_string(s, "page_bg_mode");
	char pagebg[16];
	if (strcmp(bg_mode, "custom") == 0) {
		uint32_t pbg = (uint32_t)obs_data_get_int(s, "page_bg_color");
		snprintf(pagebg, sizeof(pagebg), "%%23%02x%02x%02x", pbg & 0xff,
			 (pbg >> 8) & 0xff, (pbg >> 16) & 0xff);
	} else if (bg_mode[0] == '#') {
		snprintf(pagebg, sizeof(pagebg), "%%23%s", bg_mode + 1);
	} else {
		snprintf(pagebg, sizeof(pagebg), "transparent");
	}

	snprintf(dst, dst_size,
		 "channel=%s&template=%s&max=%d&fade=%d"
		 "&scale=%s&fontsize=%d&badges=%d&timestamps=%d"
		 "&usercolors=%d&hidecmd=%d&subs=%d&raids=%d&notices=%d"
		 "&mention=%s&ctbg=%%23%02x%02x%02x&ctbgalpha=%d"
		 "&cttext=%%23%02x%02x%02x&ctaccent=%%23%02x%02x%02x"
		 "&ctfont=%s&ctradius=%d&ctgap=%d&ctblur=%d&ctshadow=%d&pagebg=%s",
		 channel, obs_data_get_string(s, "template"),
		 (int)obs_data_get_int(s, "max_messages"),
		 (int)obs_data_get_int(s, "fade"),
		 obs_data_get_string(s, "scale"),
		 (int)obs_data_get_int(s, "font_size"),
		 obs_data_get_bool(s, "show_badges") ? 1 : 0,
		 obs_data_get_bool(s, "show_timestamps") ? 1 : 0,
		 obs_data_get_bool(s, "username_colors") ? 1 : 0,
		 obs_data_get_bool(s, "hide_commands") ? 1 : 0,
		 obs_data_get_bool(s, "show_subs") ? 1 : 0,
		 obs_data_get_bool(s, "show_raids") ? 1 : 0,
		 obs_data_get_bool(s, "show_notices") ? 1 : 0,
		 mention, bg & 0xff, (bg >> 8) & 0xff, (bg >> 16) & 0xff,
		 (int)obs_data_get_int(s, "ct_bg_alpha"),
		 txt & 0xff, (txt >> 8) & 0xff, (txt >> 16) & 0xff,
		 acc & 0xff, (acc >> 8) & 0xff, (acc >> 16) & 0xff,
		 font,
		 (int)obs_data_get_int(s, "ct_radius"),
		 (int)obs_data_get_int(s, "ct_gap"),
		 (int)obs_data_get_int(s, "ct_blur"),
		 obs_data_get_bool(s, "ct_shadow") ? 1 : 0,
		 pagebg);
}

/* Builds "file:///C:/.../overlay.html?<params>" from the plugin settings.
   Kept for reference: Chromium drops the query string on file:// URLs, so this
   form delivers no settings to the page - see write_settings_page() below. */
static void build_page_url(char *dst, size_t dst_size, obs_data_t *s)
{
	char *path = obs_module_file("overlay.html");
	if (!path) {
		blog(LOG_ERROR,
		     "[twitch-chat-overlay] data/overlay.html not found - "
		     "is the data folder installed next to the plugin?");
		dst[0] = 0;
		return;
	}

	/* normalize backslashes so the URL is well-formed */
	char norm[1024];
	size_t j = 0;
	for (size_t i = 0; path[i] && j + 1 < sizeof(norm); i++)
		norm[j++] = path[i] == '\\' ? '/' : path[i];
	norm[j] = 0;
	bfree(path);

	char enc_path[1400];
	url_encode(norm, enc_path, sizeof(enc_path), true);

	char params[2048];
	build_params(params, sizeof(params), s);
	snprintf(dst, dst_size, "file:///%s?%s", enc_path, params);
}

/* ------------------------------------------------- settings -> local page
 *
 * obs-browser loads local pages in "local file" mode (is_local_file +
 * local_file) and serves them from its own http://absolute/ origin. A query
 * string is not part of that scheme, and Chromium also drops the query
 * string on file:// URLs, so "overlay.html?channel=x&..." reaches the page
 * with an EMPTY query: every property set in the Properties dialog is
 * silently ignored and the page falls back to its saved memory.
 *
 * The settings are therefore injected into a generated copy of the bundled
 * page: overlay.html gains a window.__TTO_QUERY string, and the page uses it
 * exactly like a query string (see the boot code in data/overlay.html).
 * The generated file name carries a hash of the settings, because
 * obs-browser compares URLs and skips reloading when the URL is unchanged —
 * a new hash means a new URL means a real reload.
 */
#define GENERATED_PAGE_PREFIX "tto-settings-"

static uint32_t hash_params(const char *s)
{
	uint32_t h = 2166136261u;
	for (; *s; s++) {
		h ^= (unsigned char)*s;
		h *= 16777619u;
	}
	return h;
}

static bool file_exists(const char *path)
{
	FILE *f = os_fopen(path, "rb");
	if (!f)
		return false;
	fclose(f);
	return true;
}

static bool write_settings_page(const char *params, char *dst, size_t dst_size,
				uint32_t *hash_out)
{
	uint32_t h = hash_params(params);
	if (hash_out)
		*hash_out = h;

	char *template = obs_module_file("overlay.html");
	if (!template) {
		blog(LOG_ERROR,
		     "[twitch-chat-overlay] data/overlay.html not found - "
		     "is the data folder installed next to the plugin?");
		return false;
	}

	/* write next to the bundled page: that folder exists and is writable
	   for a per-user plugin install */
	char dir[1024];
	snprintf(dir, sizeof(dir), "%s", template);
	char *slash = strrchr(dir, '/');
	char *bslash = strrchr(dir, '\\');
	if (bslash && (!slash || bslash > slash))
		slash = bslash;
	if (!slash) {
		bfree(template);
		return false;
	}
	*slash = 0;

	/* the file name is the hash, so identical settings land on the same
	   file: reuse it instead of rewriting (and re-reading the template) */
#ifdef _WIN32
	snprintf(dst, dst_size, "%s\\%s%08lx.html", dir, GENERATED_PAGE_PREFIX,
		 (unsigned long)h);
#else
	snprintf(dst, dst_size, "%s/%s%08lx.html", dir, GENERATED_PAGE_PREFIX,
		 (unsigned long)h);
#endif
	if (file_exists(dst)) {
		bfree(template);
		return true;
	}

	FILE *in = os_fopen(template, "rb");
	bfree(template);
	if (!in)
		return false;

	fseek(in, 0, SEEK_END);
	long size = ftell(in);
	fseek(in, 0, SEEK_SET);
	if (size <= 0 || size > 8 * 1024 * 1024) {
		fclose(in);
		return false;
	}

	char *buf = bmalloc((size_t)size + 1);
	size_t read = fread(buf, 1, (size_t)size, in);
	fclose(in);
	buf[read] = 0;

	/* url_encode() has already escaped quotes and backslashes, so the
	   parameter string is safe inside a JS string literal */
	char inject[3200];
	snprintf(inject, sizeof(inject),
		 "<script>window.__TTO_QUERY=\"%s\";</script>", params);

	/* inject right after <head> so the value exists before the page script runs */
	char *head = strstr(buf, "<head>");
	char *out = NULL;
	size_t out_len = read;
	if (head) {
		size_t pre = (size_t)(head - buf) + 6;
		size_t inj = strlen(inject);
		out = bmalloc(read + inj + 1);
		memcpy(out, buf, pre);
		memcpy(out + pre, inject, inj);
		memcpy(out + pre + inj, buf + pre, read - pre);
		out_len = read + inj;
		out[out_len] = 0;
	}

	bool ok = false;
	FILE *fp = os_fopen(dst, "wb");
	if (fp) {
		ok = fwrite(out ? out : buf, 1, out_len, fp) == out_len;
		fclose(fp);
	}
	if (!ok)
		blog(LOG_ERROR,
		     "[twitch-chat-overlay] cannot write the generated settings "
		     "page: %s",
		     dst);

	if (out)
		bfree(out);
	bfree(buf);

	if (!ok)
		return false;

	/* every settings change creates a new hashed file, so clear out the
	   older generated pages and keep only the one in use */
	char current[80];
	snprintf(current, sizeof(current), "%s%08lx.html", GENERATED_PAGE_PREFIX,
		 (unsigned long)h);
	os_dir_t *d = os_opendir(dir);
	if (d) {
		struct os_dirent *ent;
		while ((ent = os_readdir(d)) != NULL) {
			if (ent->directory)
				continue;
			if (strncmp(ent->d_name, GENERATED_PAGE_PREFIX,
				    strlen(GENERATED_PAGE_PREFIX)) != 0)
				continue;
			if (strcmp(ent->d_name, current) == 0)
				continue;
			char victim[1400];
#ifdef _WIN32
			snprintf(victim, sizeof(victim), "%s\\%s", dir,
				 ent->d_name);
#else
			snprintf(victim, sizeof(victim), "%s/%s", dir,
				 ent->d_name);
#endif
			os_unlink(victim);
		}
		os_closedir(d);
	}

	blog(LOG_INFO, "[twitch-chat-overlay] settings page: %s", dst);
	return true;
}

/* Turns a local path into a file:// URL a browser accepts. */
static void to_file_url(char *dst, size_t cap, const char *path)
{
	char norm[1400];
	size_t j = 0;
	for (size_t i = 0; path[i] && j + 1 < sizeof(norm); i++)
		norm[j++] = path[i] == '\\' ? '/' : path[i];
	norm[j] = 0;

	char enc[2600];
	url_encode(norm, enc, sizeof(enc), true);
	snprintf(dst, cap, "file:///%s", enc);
}

/* Opens the overlay in a window outside OBS - the streamer's own chat viewer.
   It is the same generated page the source renders, so the window shows the
   same channel, template, colors, badges and fade as the stream overlay. */
#ifdef _WIN32
/* Runs a command line and reports whether the process started. */
static bool launch_command(const wchar_t *cmd_line)
{
	wchar_t buf[4200];
	wcsncpy_s(buf, 4200, cmd_line, _TRUNCATE);

	STARTUPINFOW si = {0};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi = {0};

	if (!CreateProcessW(NULL, buf, NULL, NULL, FALSE, 0, NULL, NULL, &si,
			    &pi)) {
		blog(LOG_ERROR,
		     "[twitch-chat-overlay] launch failed (%lu): %S",
		     GetLastError(), cmd_line);
		return false;
	}

	WaitForSingleObject(pi.hProcess, 3000);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	blog(LOG_INFO, "[twitch-chat-overlay] launched: %S", cmd_line);
	return true;
}

/* Builds a command line that opens the page in the browser registered for
   .html, as its own window: firefox -new-window <url>,
   chrome/edge --new-window <url>, and for anything else the registered
   open command with %1 replaced. */
static bool browser_command(wchar_t *cmd, size_t cap, const wchar_t *url)
{
	wchar_t exe[1024];
	DWORD len = 1024;
	if (AssocQueryStringW(ASSOCF_INIT_DEFAULTTOSTAR, ASSOCSTR_EXECUTABLE,
			      L".html", NULL, exe, &len) != S_OK) {
		blog(LOG_WARNING, "[twitch-chat-overlay] no .html handler found");
		return false;
	}

	wchar_t base[260];
	wcsncpy_s(base, 260, exe, _TRUNCATE);
	wchar_t *slash = wcsrchr(base, L'\\');
	if (slash)
		wcsncpy_s(base, 260, slash + 1, _TRUNCATE);
	for (wchar_t *c = base; *c; c++)
		*c = (wchar_t) tolower(*c);

	bool firefox = wcsstr(base, L"firefox") != NULL;
	bool chromium = wcsstr(base, L"chrome") != NULL ||
			wcsstr(base, L"msedge") != NULL ||
			wcsstr(base, L"edge") != NULL;

	if (firefox || chromium) {
		_snwprintf(cmd, cap, L"\"%s\" %s \"%s\"", exe,
			   firefox ? L"-new-window" : L"--new-window", url);
		return true;
	}

	wchar_t tmpl[2048];
	DWORD tlen = 2048;
	if (AssocQueryStringW(ASSOCF_INIT_DEFAULTTOSTAR, ASSOCSTR_COMMAND,
			      L".html", L"open", tmpl, &tlen) == S_OK) {
		/* %1 (also %2, %l, %u forms) is the document the handler opens */
		wchar_t *slot = wcsstr(tmpl, L"%1");
		if (!slot)
			slot = wcsstr(tmpl, L"%2");
		if (slot) {
			wchar_t head[2048];
			size_t head_len = (size_t)(slot - tmpl);
			wcsncpy_s(head, 2048, tmpl, head_len);
			const wchar_t *tail = slot + 2;
			_snwprintf(cmd, cap, L"%s\"%s\"%s", head, url, tail);
			return true;
		}
		_snwprintf(cmd, cap, L"%s \"%s\"", tmpl, url);
		return true;
	}

	_snwprintf(cmd, cap, L"\"%s\" \"%s\"", exe, url);
	return true;
}

static bool win_open(const wchar_t *wurl, const wchar_t *wpath)
{
	/* 1. the document form (what double-clicking the .html does) */
	INT_PTR r = (INT_PTR) ShellExecuteW(NULL, L"open", wpath, NULL, NULL,
					   SW_SHOWNORMAL);
	blog(LOG_INFO, "[twitch-chat-overlay] ShellExecuteW(path) -> %lld",
	     (long long) r);
	if (r > 32)
		return true;

	/* 2. the file:// URL form */
	r = (INT_PTR) ShellExecuteW(NULL, L"open", wurl, NULL, NULL,
				    SW_SHOWNORMAL);
	blog(LOG_INFO, "[twitch-chat-overlay] ShellExecuteW(url) -> %lld",
	     (long long) r);
	if (r > 32)
		return true;

	/* 3. inside OBS, ShellExecute can refuse (SE_ERR_FNF), so start the
	   registered browser directly. Note explorer.exe is NOT a usable
	   fallback: explorer.exe <path> selects the file in a File Explorer
	   window instead of opening it. */
	wchar_t cmd[4200];
	if (browser_command(cmd, 4200, wurl))
		return launch_command(cmd);

	return false;
}
#endif

static bool open_chat_window(const char *page_path)
{
	char url[3000];
	to_file_url(url, sizeof(url), page_path);
	if (!url[0])
		return false;

#ifdef _WIN32
	WCHAR wurl[3000], wpath[1500];
	if (MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 3000) <= 0)
		return false;
	if (MultiByteToWideChar(CP_UTF8, 0, page_path, -1, wpath, 1500) <= 0)
		return false;
	return win_open(wurl, wpath);
#elif defined(__APPLE__)
	char cmd[3100];
	snprintf(cmd, sizeof(cmd), "open '%s'", url);
	return system(cmd) == 0;
#else
	char cmd[3100];
	snprintf(cmd, sizeof(cmd), "xdg-open '%s' >/dev/null 2>&1", url);
	return system(cmd) == 0;
#endif
}

/* Properties button: regenerate the settings page from the source's current
   settings, then open it in a browser window. */
static bool tto_open_window_button(obs_properties_t *props,
				   obs_property_t *property, void *data)
{
	struct tto_source *ctx = data;
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(property);

	obs_data_t *s = obs_source_get_settings(ctx->source);
	if (!s)
		return false;

	flush_pending(ctx);

	char params[3000];
	build_params(params, sizeof(params), s);
	obs_data_release(s);

	char page[1400];
	if (!write_settings_page(params, page, sizeof(page), NULL))
		return true;

	ctx->local_page = true;
	snprintf(ctx->page, sizeof(ctx->page), "%s", page);

	bool opened = open_chat_window(page);
	blog(LOG_INFO, "[twitch-chat-overlay] streamer window %s: %s",
	     opened ? "opened" : "failed to open", page);
	return true; /* true = reload the properties dialog */
}

/* Properties button: open the source's browser window *inside* OBS - the
   Interactions window. It shows the same page obs-browser is already rendering
   for this source, so no external browser is launched. The window docks in OBS
   (Interactions) and can be floated as its own window from its title bar.
   Needs obs-frontend-api; CMake defines TTO_HAS_FRONTEND_API when it is found. */
static bool tto_open_obs_window_button(obs_properties_t *props,
				       obs_property_t *property, void *data)
{
	struct tto_source *ctx = data;
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(property);

#if defined(TTO_HAS_FRONTEND_API)
	/* apply any queued property changes, then show the same page the
	   source is rendering */
	flush_pending(ctx);

	obs_data_t *s = obs_source_get_settings(ctx->source);
	if (s) {
		obs_data_t *cs = obs_data_create();
		apply_child_settings(cs, s, ctx);
		if (ctx->child)
			obs_source_update(ctx->child, cs);
		obs_data_release(cs);
		obs_data_release(s);
	}

	obs_frontend_open_source_interaction(ctx->source);
	blog(LOG_INFO,
	     "[twitch-chat-overlay] opened the OBS browser window for '%s'",
	     obs_source_get_name(ctx->source));
#else
	blog(LOG_WARNING,
	     "[twitch-chat-overlay] this build has no obs-frontend-api, so the "
	     "OBS browser window button is not available (see CMakeLists.txt)");
#endif
	return true;
}

static void apply_child_settings(obs_data_t *child_settings, obs_data_t *s,
				 struct tto_source *ctx)
{
	char params[3000];
	build_params(params, sizeof(params), s);

	uint32_t h = 0;
	char page[1400];
	if (write_settings_page(params, page, sizeof(page), &h)) {
		ctx->local_page = true;
		ctx->page_hash = h;
		snprintf(ctx->page, sizeof(ctx->page), "%s", page);

		obs_data_set_bool(child_settings, "is_local_file", true);
		obs_data_set_string(child_settings, "local_file", page);
		obs_data_set_string(child_settings, "url", page);
	} else {
		/* fallback: the page still loads, but without its settings
		   (Chromium drops the query string on file://) */
		ctx->local_page = false;
		ctx->page[0] = 0;

		char url[4096];
		build_page_url(url, sizeof(url), s);

		obs_data_set_bool(child_settings, "is_local_file", false);
		obs_data_set_string(child_settings, "local_file", "");
		obs_data_set_string(child_settings, "url", url);
	}

	obs_data_set_int(child_settings, "width", ctx->cx);
	obs_data_set_int(child_settings, "height", ctx->cy);
	obs_data_set_string(child_settings, "css", "");
	obs_data_set_bool(child_settings, "shutdown", false);
	obs_data_set_bool(child_settings, "restart_when_active", false);
}

/* ----------------------------------------------------------- source hooks */

static const char *tto_get_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return obs_module_text("TwitchChatOverlay");
}

static void *tto_create(obs_data_t *settings, obs_source_t *source)
{
	struct tto_source *ctx = bzalloc(sizeof(*ctx));
	ctx->source = source;
	ctx->cx = (uint32_t)obs_data_get_int(settings, "width");
	ctx->cy = (uint32_t)obs_data_get_int(settings, "height");

	obs_data_t *child_settings = obs_data_create();
	apply_child_settings(child_settings, settings, ctx);
	ctx->child = obs_source_create_private("browser_source",
					       "tto_browser_child",
					       child_settings);
	obs_data_release(child_settings);

	if (ctx->child) {
		obs_source_add_active_child(source, ctx->child);
		blog(LOG_INFO, "[twitch-chat-overlay] source '%s' rendering %s",
		     obs_source_get_name(source),
		     ctx->local_page ? ctx->page : "the bundled page URL");
	} else {
		blog(LOG_ERROR,
		     "[twitch-chat-overlay] could not create browser_source - "
		     "the obs-browser plugin seems to be missing");
	}
	return ctx;
}

static void tto_destroy(void *data)
{
	struct tto_source *ctx = data;
	if (ctx->child) {
		obs_source_remove_active_child(ctx->source, ctx->child);
		obs_source_release(ctx->child);
	}
	if (ctx->pending)
		obs_data_release(ctx->pending);
	bfree(ctx);
}

static void tto_update(void *data, obs_data_t *settings)
{
	struct tto_source *ctx = data;
	ctx->cx = (uint32_t)obs_data_get_int(settings, "width");
	ctx->cy = (uint32_t)obs_data_get_int(settings, "height");

	if (!ctx->child)
		return;

	/* The Properties controls fire update() on every tick (the color pickers
	   fire dozens of times during one drag), and every applied change means a
	   new settings page, a new URL and a full page reload - which also drops
	   and re-establishes the chat connection. Collect the settings instead,
	   and apply them once the controls have been quiet for TTO_DEBOUNCE_MS:
	   tto_video_render() applies them (the source renders continuously), and
	   the two buttons flush them immediately. */
	if (ctx->pending)
		obs_data_release(ctx->pending);
	ctx->pending = settings;
	obs_data_addref(settings);
	ctx->pending_ns = os_gettime_ns();
}

static uint32_t tto_get_width(void *data)
{
	struct tto_source *ctx = data;
	return ctx->cx;
}

static uint32_t tto_get_height(void *data)
{
	struct tto_source *ctx = data;
	return ctx->cy;
}

/* Settings changes are collected in tto_update and applied once the controls
   stop firing, so dragging a color picker reloads the page once - not dozens
   of times, each reload restarting the chat connection. */
#define TTO_DEBOUNCE_MS 400

static void flush_pending(struct tto_source *ctx)
{
	if (!ctx->pending)
		return;

	if (ctx->child) {
		obs_data_t *cs = obs_data_create();
		apply_child_settings(cs, ctx->pending, ctx);
		obs_source_update(ctx->child, cs);
		obs_data_release(cs);
	}

	obs_data_release(ctx->pending);
	ctx->pending = NULL;
}

static void tto_video_render(void *data, gs_effect_t *effect)
{
	UNUSED_PARAMETER(effect);
	struct tto_source *ctx = data;
	if (!ctx->child)
		return;

	if (ctx->pending &&
	    os_gettime_ns() - ctx->pending_ns >= (int64_t)TTO_DEBOUNCE_MS * 1000000)
		flush_pending(ctx);

	obs_source_video_render(ctx->child);
}

/* obs-browser throttles a browser source that is not "showing". A proxy source
   is never showing on its own, so the state is forwarded to the child: without
   it the preview keeps painting, and it stops when the scene is hidden. */
static void tto_show(void *data)
{
	struct tto_source *ctx = data;
	flush_pending(ctx);
	if (ctx->child)
		obs_source_inc_showing(ctx->child);
}

static void tto_hide(void *data)
{
	struct tto_source *ctx = data;
	if (ctx->child)
		obs_source_dec_showing(ctx->child);
}

/* libobs only ticks the sources it is told about. Without this callback the
   private browser_source is never activated, and libobs then wraps every
   frame in its own draw effect around ours: "gs_effect_loop: An effect is
   already active" floods the log and OBS can crash on scene teardown. */
static void tto_enum_active_sources(void *data,
				    obs_source_enum_proc_t enum_callback,
				    void *param)
{
	struct tto_source *ctx = data;
	if (ctx->child)
		enum_callback(ctx->source, ctx->child, param);
}

/* OBS routes the source's Interactions window to this source, so the mouse and
   keyboard events go to us. Hand them to the page. Without this the documented
   "right-click the source -> Interactions..." path does nothing. */
static void tto_mouse_click(void *data, const struct obs_mouse_event *event,
			    int32_t type, bool mouse_up, uint32_t click_count)
{
	struct tto_source *ctx = data;
	if (ctx->child)
		obs_source_send_mouse_click(ctx->child, event, type, mouse_up,
					    click_count);
}

static void tto_mouse_move(void *data, const struct obs_mouse_event *event,
			   bool mouse_leave)
{
	struct tto_source *ctx = data;
	if (ctx->child)
		obs_source_send_mouse_move(ctx->child, event, mouse_leave);
}

static void tto_mouse_wheel(void *data,
			    const struct obs_mouse_event *event, int x_delta,
			    int y_delta)
{
	struct tto_source *ctx = data;
	if (ctx->child)
		obs_source_send_mouse_wheel(ctx->child, event, x_delta,
					    y_delta);
}

static void tto_focus(void *data, bool focus)
{
	struct tto_source *ctx = data;
	if (ctx->child)
		obs_source_send_focus(ctx->child, focus);
}

static void tto_key_click(void *data, const struct obs_key_event *event,
			  bool key_up)
{
	struct tto_source *ctx = data;
	if (ctx->child)
		obs_source_send_key_click(ctx->child, event, key_up);
}

static void tto_defaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "width", 400);
	obs_data_set_default_int(settings, "height", 900);
	obs_data_set_default_string(settings, "channel", "");
	obs_data_set_default_string(settings, "template", "dark-glass");
	obs_data_set_default_int(settings, "max_messages", 10);
	obs_data_set_default_int(settings, "fade", 0);
	obs_data_set_default_string(settings, "scale", "auto");
	obs_data_set_default_int(settings, "font_size", 20);
	obs_data_set_default_bool(settings, "show_badges", true);
	obs_data_set_default_bool(settings, "show_timestamps", false);
	obs_data_set_default_bool(settings, "username_colors", true);
	obs_data_set_default_bool(settings, "hide_commands", true);
	obs_data_set_default_bool(settings, "show_subs", true);
	obs_data_set_default_bool(settings, "show_raids", true);
	obs_data_set_default_bool(settings, "show_notices", true);
	obs_data_set_default_string(settings, "highlight_mention", "");
	/* custom template defaults (#0e0d14 on 78% alpha, #f5f2ea text) */
	obs_data_set_default_int(settings, "ct_bg", 0x140d0e);
	obs_data_set_default_int(settings, "ct_bg_alpha", 78);
	obs_data_set_default_int(settings, "ct_text", 0xeaf2f5);
	obs_data_set_default_int(settings, "ct_accent", 0xd6d1ff);
	obs_data_set_default_string(settings, "ct_font",
				    "'Segoe UI', 'Inter', system-ui, sans-serif");
	obs_data_set_default_int(settings, "ct_radius", 12);
	obs_data_set_default_int(settings, "ct_gap", 10);
	obs_data_set_default_int(settings, "ct_blur", 8);
	obs_data_set_default_bool(settings, "ct_shadow", true);
	obs_data_set_default_string(settings, "page_bg_mode", "transparent");
	obs_data_set_default_int(settings, "page_bg_color", 0x00ff00);
}

static obs_properties_t *tto_properties(void *data)
{
	UNUSED_PARAMETER(data);
	obs_properties_t *props = obs_properties_create();

	obs_properties_add_text(props, "channel",
				obs_module_text("Channel"), OBS_TEXT_DEFAULT);

	obs_property_t *win_btn = obs_properties_add_button(
		props, "open_chat_window", obs_module_text("OpenChatWindow"),
		tto_open_window_button);
	obs_property_set_long_description(win_btn,
					  obs_module_text("OpenChatWindowHelp"));

	obs_property_t *obs_btn = obs_properties_add_button(
		props, "open_obs_window", obs_module_text("OpenObsWindow"),
		tto_open_obs_window_button);
	obs_property_set_long_description(obs_btn,
					  obs_module_text("OpenObsWindowHelp"));

	obs_property_t *p = obs_properties_add_list(
		props, "template", obs_module_text("Template"),
		OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, obs_module_text("TemplateDarkGlass"),
				     "dark-glass");
	obs_property_list_add_string(p, obs_module_text("TemplateMinimalLight"),
				     "minimal-light");
	obs_property_list_add_string(p, obs_module_text("TemplateNeon"),
				     "neon");
	obs_property_list_add_string(p, obs_module_text("TemplateBoxed"),
				     "boxed-classic");
	obs_property_list_add_string(p, obs_module_text("TemplateCustom"),
				     "custom");

	obs_properties_add_int(props, "width", obs_module_text("Width"), 100,
			       4096, 10);
	obs_properties_add_int(props, "height", obs_module_text("Height"), 100,
			       4096, 10);

	obs_properties_add_int(props, "max_messages",
				obs_module_text("MaxMessages"), 1, 60, 1);
	obs_properties_add_int(props, "fade", obs_module_text("FadeSeconds"),
				0, 3600, 1);
	obs_properties_add_int(props, "font_size", obs_module_text("FontSize"),
				8, 72, 1);

	p = obs_properties_add_list(props, "scale",
				    obs_module_text("ScaleMode"),
				    OBS_COMBO_TYPE_LIST,
				    OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, obs_module_text("ScaleAuto"), "auto");
	obs_property_list_add_string(p, obs_module_text("ScaleFixed"), "fixed");

	obs_properties_add_bool(props, "show_badges",
				obs_module_text("ShowBadges"));
	obs_properties_add_bool(props, "show_timestamps",
				obs_module_text("ShowTimestamps"));
	obs_properties_add_bool(props, "username_colors",
				obs_module_text("UsernameColors"));
	obs_properties_add_bool(props, "hide_commands",
				obs_module_text("HideCommands"));
	obs_properties_add_bool(props, "show_subs",
				obs_module_text("ShowSubs"));
	obs_properties_add_bool(props, "show_raids",
				obs_module_text("ShowRaids"));
	obs_properties_add_bool(props, "show_notices",
				obs_module_text("ShowNotices"));
	obs_properties_add_text(props, "highlight_mention",
				obs_module_text("HighlightMention"),
				OBS_TEXT_DEFAULT);

	p = obs_properties_add_list(props, "page_bg_mode",
				    obs_module_text("PageBackground"),
				    OBS_COMBO_TYPE_LIST,
				    OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, obs_module_text("PageBgTransparent"),
				     "transparent");
	obs_property_list_add_string(p, obs_module_text("PageBgGreen"),
				     "#00ff00");
	obs_property_list_add_string(p, obs_module_text("PageBgMagenta"),
				     "#ff00ff");
	obs_property_list_add_string(p, obs_module_text("PageBgCustom"),
				     "custom");
	obs_properties_add_color(props, "page_bg_color",
				 obs_module_text("PageBgColor"));

	obs_properties_t *grp = obs_properties_create();
	obs_properties_add_color(grp, "ct_bg",
				 obs_module_text("CustomBackground"));
	obs_properties_add_int(grp, "ct_bg_alpha",
			       obs_module_text("CustomBackgroundAlpha"), 0,
			       100, 1);
	obs_properties_add_color(grp, "ct_text",
				 obs_module_text("CustomText"));
	obs_properties_add_color(grp, "ct_accent",
				 obs_module_text("CustomAccent"));
	obs_properties_add_text(grp, "ct_font",
				obs_module_text("CustomFont"),
				OBS_TEXT_DEFAULT);
	obs_properties_add_int(grp, "ct_radius",
			       obs_module_text("CustomRadius"), 0, 40, 1);
	obs_properties_add_int(grp, "ct_gap", obs_module_text("CustomGap"), 0,
			       40, 1);
	obs_properties_add_int(grp, "ct_blur",
			       obs_module_text("CustomBlur"), 0, 30, 1);
	obs_properties_add_bool(grp, "ct_shadow",
				obs_module_text("CustomShadow"));
	obs_properties_add_group(props, "custom_group",
				 obs_module_text("CustomTemplate"),
				 OBS_GROUP_NORMAL, grp);

	return props;
}

/* --------------------------------------------------------------- module */

bool obs_module_load(void)
{
	struct obs_source_info info = {0};
	info.id = "twitch_chat_overlay";
	info.unversioned_id = "twitch_chat_overlay";
	info.type = OBS_SOURCE_TYPE_INPUT;
	/* OBS_SOURCE_CUSTOM_DRAW: this source only draws a child source, so
	   libobs must not set up its own effect for the frame (see the note on
	   tto_enum_active_sources).
	   OBS_SOURCE_DO_NOT_DUPLICATE: one browser page per source - duplicating
	   the source (preview + program, filters) would spin up a second CEF
	   browser on the same page.
	   OBS_SOURCE_INTERACTION: enables the Interactions window, which is how
	   the channel is typed in from the preview. */
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW |
			    OBS_SOURCE_INTERACTION |
			    OBS_SOURCE_DO_NOT_DUPLICATE;
	info.icon_type = OBS_ICON_TYPE_BROWSER;
	info.get_name = tto_get_name;
	info.create = tto_create;
	info.destroy = tto_destroy;
	info.update = tto_update;
	info.get_defaults = tto_defaults;
	info.get_properties = tto_properties;
	info.get_width = tto_get_width;
	info.get_height = tto_get_height;
	info.video_render = tto_video_render;
	info.show = tto_show;
	info.hide = tto_hide;
	info.enum_active_sources = tto_enum_active_sources;
	info.enum_all_sources = tto_enum_active_sources;
	info.mouse_click = tto_mouse_click;
	info.mouse_move = tto_mouse_move;
	info.mouse_wheel = tto_mouse_wheel;
	info.focus = tto_focus;
	info.key_click = tto_key_click;

	obs_register_source(&info);
	blog(LOG_INFO, "[twitch-chat-overlay] plugin loaded (v1.0.3)");
	return true;
}
