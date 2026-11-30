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

#include <stdio.h>
#include <string.h>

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
};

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

/* Builds "file:///C:/.../overlay.html?<params>" from the plugin settings. */
static void build_page_url(char *dst, size_t dst_size, obs_data_t *s)
{
	char *path = obs_module_file("overlay.html");
	if (!path) {
		blog(LOG_ERROR,
		     "[twitch-chat-overlay] data/overlay.html not found — "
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

	char enc_path[1400], channel[300], mention[300], font[512];
	url_encode(norm, enc_path, sizeof(enc_path), true);
	url_encode(obs_data_get_string(s, "channel"), channel, sizeof(channel),
		   false);
	url_encode(obs_data_get_string(s, "highlight_mention"), mention,
		   sizeof(mention), false);
	url_encode(obs_data_get_string(s, "ct_font"), font, sizeof(font), false);

	uint32_t bg = (uint32_t)obs_data_get_int(s, "ct_bg");
	uint32_t txt = (uint32_t)obs_data_get_int(s, "ct_text");
	uint32_t acc = (uint32_t)obs_data_get_int(s, "ct_accent");

	/* page background for chroma keying: transparent, a preset hex, or custom */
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
		 "file:///%s?channel=%s&template=%s&max=%d&fade=%d"
		 "&scale=%s&fontsize=%d&badges=%d&timestamps=%d"
		 "&usercolors=%d&hidecmd=%d&subs=%d&raids=%d&notices=%d"
		 "&mention=%s&ctbg=%%23%02x%02x%02x&ctbgalpha=%d"
		 "&cttext=%%23%02x%02x%02x&ctaccent=%%23%02x%02x%02x"
		 "&ctfont=%s&ctradius=%d&ctgap=%d&ctblur=%d&ctshadow=%d&pagebg=%s",
		 enc_path, channel, obs_data_get_string(s, "template"),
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
		 mention,
		 bg & 0xff, (bg >> 8) & 0xff, (bg >> 16) & 0xff,
		 (int)obs_data_get_int(s, "ct_bg_alpha"),
		 txt & 0xff, (txt >> 8) & 0xff, (txt >> 16) & 0xff,
		 acc & 0xff, (acc >> 8) & 0xff, (acc >> 16) & 0xff,
		 font, (int)obs_data_get_int(s, "ct_radius"),
		 (int)obs_data_get_int(s, "ct_gap"),
		 (int)obs_data_get_int(s, "ct_blur"),
		 obs_data_get_bool(s, "ct_shadow") ? 1 : 0,
		 pagebg);
}

static void apply_child_settings(obs_data_t *child_settings, obs_data_t *s,
				 struct tto_source *ctx)
{
	char url[4096];
	build_page_url(url, sizeof(url), s);

	obs_data_set_string(child_settings, "url", url);
	obs_data_set_bool(child_settings, "is_local_file", false);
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
	} else {
		blog(LOG_ERROR,
		     "[twitch-chat-overlay] could not create browser_source — "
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
	bfree(ctx);
}

static void tto_update(void *data, obs_data_t *settings)
{
	struct tto_source *ctx = data;
	ctx->cx = (uint32_t)obs_data_get_int(settings, "width");
	ctx->cy = (uint32_t)obs_data_get_int(settings, "height");

	if (!ctx->child)
		return;

	obs_data_t *child_settings = obs_data_create();
	apply_child_settings(child_settings, settings, ctx);
	obs_source_update(ctx->child, child_settings);
	obs_data_release(child_settings);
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

static void tto_video_render(void *data, gs_effect_t *effect)
{
	UNUSED_PARAMETER(effect);
	struct tto_source *ctx = data;
	if (ctx->child)
		obs_source_video_render(ctx->child);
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
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO;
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

	obs_register_source(&info);
	blog(LOG_INFO, "[twitch-chat-overlay] plugin loaded (v1.0.0)");
	return true;
}
