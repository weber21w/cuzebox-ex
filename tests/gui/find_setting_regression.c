/* Settings search, markers on changed settings, RESET PAGE, and reaching
** controls and their help from the keyboard. */
#define SDL_MAIN_HANDLED
#undef main
#define main find_emulator_main
#include "../../main.c"
#undef main
#include "../../microui/mui_integration.c"
#define CHECK(c, msg) do { if (!(c)) { fprintf(stderr,"FAIL: %s (%d)\n",msg,__LINE__); return 1; } } while(0)
#define CW 640U
#define CH 560U
static uint32 canvas[CW*CH];
static void draw(int n){ while (n-- > 0){ memset(canvas,0,sizeof(canvas)); mui_render_overlay(canvas,CW,CW,CH); } }
static mu_TextCommand* find_text(char const* text)
{
	mu_Command* cmd = NULL;
	mu_TextCommand* hit = NULL;
	while (mu_next_command(mui_state.ctx,&cmd)){
		if (cmd->type == MU_COMMAND_TEXT && strncmp(cmd->text.str,text,strlen(text)) == 0){ hit = &cmd->text; }
	}
	return hit;
}
static void key(SDL_Keycode sym, auint mod)
{
	SDL_Event e = {0};
	e.type = SDL_KEYDOWN; e.key.keysym.sym = sym; e.key.keysym.mod = (Uint16)mod;
	(void)mui_handle_event(&e);
	e.type = SDL_KEYUP;
	draw(1);
	(void)mui_handle_event(&e);
	draw(4);
}
static void type(char const* text)
{
	SDL_Event e = {0};
	e.type = SDL_TEXTINPUT; snprintf(e.text.text,sizeof(e.text.text),"%s",text);
	(void)mui_handle_event(&e); draw(2);
}
static int click(char const* text)
{
	mu_TextCommand* t = find_text(text);
	int x, y;
	if (t == NULL){ fprintf(stderr,"no \"%s\" to click\n",text); return 0; }
	x = t->pos.x + 3; y = t->pos.y + 4;
	mu_input_mousemove(mui_state.ctx,x,y); draw(2);
	mu_input_mousedown(mui_state.ctx,x,y,MU_MOUSE_LEFT); draw(1);
	mu_input_mouseup(mui_state.ctx,x,y,MU_MOUSE_LEFT); draw(2);
	return 1;
}
static void shot(char const* name)
{
	SDL_Surface* s = SDL_CreateRGBSurfaceFrom(canvas,CW,CH,32,CW*4,0x00ff0000,0x0000ff00,0x000000ff,0);
	if (s != NULL){ SDL_SaveBMP(s,name); SDL_FreeSurface(s); }
}
/* What a query's best match is, or "". */
static char const* best(char const* query)
{
	int rank; auint i;
	for (rank = 0; rank <= 4; rank++){
		for (i = 0U; i < mui_find_count; i++){ if (mui_find_rank(&mui_find_index[i],query) == rank){ return mui_find_index[i].label; } }
	}
	return "";
}
/* Labels seen by a page, to prove that the settings table names real ones. */
static char seen[1024][48]; static auint nseen; static auint seen_page[1024];
static void see(mu_Context* ctx, char const* str, mu_Rect r)
{
	(void)ctx; (void)r;
	if (nseen < 1024U){ snprintf(seen[nseen],48,"%s",str); seen_page[nseen++] = (auint)mui_cfg_page; }
}

int main(void)
{
	mu_Context* scratch;
	mu_TextCommand* t;
	auint i, j;
	int p, start;
	appcfg_defaults(&main_cfg); main_headless = TRUE;
	main_cfgfile = "find.cfg";
	CHECK(guicore_init(GUICORE_HEADLESS,"Find test"),"offscreen canvas");
	mui_state.ctx = calloc(1U,sizeof(*mui_state.ctx)); CHECK(mui_state.ctx,"allocate GUI");
	mu_init(mui_state.ctx);
	mui_state.ctx->text_width = mui_text_width; mui_state.ctx->text_height = mui_text_height;
	mui_filedialog_init(&mui_rom_dialog); mui_filedialog_init(&mui_dir_dialog); mui_filedialog_init(&mui_cfg_file_dialog);
	main_cfg_apply_runtime();

	/* Every labeled setting exists on its page. */
	main_cfg.tv_sync_pll = TRUE;            /* shows the PLL sliders */
	scratch = calloc(1U,sizeof(*scratch)); mu_init(scratch);
	scratch->text_width = mui_text_width; scratch->text_height = mui_text_height; scratch->text_hook = see;
	mui_state.texw = CW; mui_state.texh = CH;
	mui_input_cfg_tab = 1U;
	for (p = 0; p <= 5; p++){
		mui_cfg_page = p; *mui_window_show_ptr(mui_cfg_page_to_window_id(p)) = TRUE;
		mu_begin(scratch); mui_build_config_page_window(scratch); mu_end(scratch);
		*mui_window_show_ptr(mui_cfg_page_to_window_id(p)) = FALSE;
	}
	free(scratch);
	for (i = 0U; i < MAIN_SETTINGS_COUNT; i++){
		if (main_settings[i].label == NULL){ continue; }
#ifndef ENABLE_GUI_VKEYBOARD
		if (strcmp(main_settings[i].label,"VIRTUAL KEYBOARD") == 0){ continue; }
#endif
#ifndef ENABLE_DISPLAY_FILTERS
		if (main_settings[i].off == offsetof(app_config_t,filter_pre_mode) || main_settings[i].off == offsetof(app_config_t,filter_scale_mode) || main_settings[i].off == offsetof(app_config_t,filter_crt_mode)){ continue; }
#endif
		for (j = 0U; j < nseen; j++){ if (seen_page[j] == main_settings[i].page && strcmp(seen[j],main_settings[i].label) == 0){ break; } }
		if (j == nseen){ fprintf(stderr,"setting \"%s\" is not on page %u\n",main_settings[i].label,(unsigned)main_settings[i].page); }
		CHECK(j < nseen,"settings table names a control that exists");
	}
	main_cfg.tv_sync_pll = FALSE;

	/* Ctrl+F opens the search with the cursor in it. */
	mui_input_cfg_tab = 0U;
	mui_window_open(mui_state.ctx,MUI_WIN_CONFIG); mui_refresh_visibility(); draw(3);
	key(SDLK_f,KMOD_LCTRL);
	CHECK(mui_state.show_find_setting,"Ctrl+F opens the search");
	CHECK(mui_find_count > 60U,"index filled");
	for (i = 0U; i < mui_find_count; i++){ CHECK(mui_find_index[i].tip[0] != 0,"every entry has help"); }
	for (i = 0U; i < sizeof(mui_find_words)/sizeof(mui_find_words[0]); i++){
		for (j = 0U; j < mui_find_count; j++){ if (strcmp(mui_find_index[j].label,mui_find_words[i].label) == 0){ break; } }
		if (j == mui_find_count){ fprintf(stderr,"\"%s\" is not indexed\n",mui_find_words[i].label); }
#ifdef ENABLE_DISPLAY_FILTERS
		CHECK(j < mui_find_count,"extra search words name an indexed setting");
#endif
	}
	CHECK(strcmp(best("vsync"),"FRAME RATE LIMITER") == 0,"vsync finds the limiter");
	CHECK(strcmp(best("deadzone"),"CONTROLLER MAPPING") == 0,"deadzone finds controller mapping");
	CHECK(strcmp(best("volume"),"VOLUME") == 0,"exact name first");
	CHECK(strcmp(best("sd sub"),"SD SUBFOLDERS") == 0,"all words must match");
	CHECK(strcmp(best("fullscreen"),"FULLSCREEN") == 0,"fullscreen is listed");
	CHECK(best("zzz")[0] == 0,"nonsense finds nothing");
	for (i = 0U; i < mui_find_count; i++){ CHECK(strcmp(mui_find_index[i].label,"SAVE") != 0 && strcmp(mui_find_index[i].label,"RESET PAGE") != 0,"page buttons are not settings"); }

	type("sd sub");
	CHECK(find_text("DEVICES > SD SUBFOLDERS"),"typed query lists the match");
	shot("find-results.bmp");
	key(SDLK_RETURN,0);
	draw(10);
	CHECK(!mui_state.show_find_setting && mui_state.show_config_devices,"Enter opens the page");
	t = find_text("SD SUBFOLDERS"); CHECK(t,"setting drawn");
	{
		mu_Container* c = mui_find_container(mui_state.ctx,"DEVICES");
		CHECK(t->pos.y > c->body.y && t->pos.y + 8 < c->body.y + c->body.h,"page scrolled to the setting");
	}
	shot("find-goal.bmp");
	CHECK(mainui_get_sd_subfolders(),"opening a setting does not change it");

	/* A tab inside INPUT. */
	key(SDLK_f,KMOD_LCTRL); type("trap cursor"); key(SDLK_RETURN,0); draw(6);
	CHECK(mui_state.show_config_input && mui_input_cfg_tab == 1U && find_text("TRAP CURSOR"),"search opens the right INPUT tab");
	/* Another window with its own draft. */
	key(SDLK_f,KMOD_LCTRL); type("hotkey"); key(SDLK_RETURN,0); draw(6);
	CHECK(mui_state.show_shortcuts && mui_shortcuts.active,"search opens SHORTCUTS ready to edit");
	mui_close_all_windows(); draw(3);
	CHECK(!mui_shortcuts.active,"shortcuts closed");

	/* Changed markers and RESET PAGE. */
	for (p = 0; p <= 5; p++){ if (mainui_config_page_changed((auint)p)){ fprintf(stderr,"page %d\n",p); } CHECK(!mainui_config_page_changed((auint)p),"a new config shows nothing as changed"); }
	mainui_set_audio_master_volume(55U); mainui_set_audio_latency(AUDIO_LATENCY_SAFE); mainui_set_fast_flash(FALSE);
	CHECK(mainui_config_label_changed(3U,"VOLUME") && mainui_config_label_changed(3U,"LATENCY") && !mainui_config_label_changed(3U,"RESAMPLER"),"only changed settings are marked");
	CHECK(!mainui_config_label_changed(0U,"VOLUME"),"labels belong to their page");
	mui_open_config_page(mui_state.ctx,3); mui_refresh_visibility(); draw(4);
	shot("find-marks.bmp");
	CHECK(click("RESET PAGE") && find_text("SURE?"),"reset asks first");
	CHECK(mainui_get_audio_master_volume() == 55U,"one click changes nothing");
	CHECK(click("SURE?"),"second click");
	CHECK(mainui_get_audio_master_volume() == 100U && mainui_get_audio_latency() == AUDIO_LATENCY_NORMAL && !mainui_config_page_changed(3U),"page reset");
	CHECK(!mainui_get_fast_flash(),"other pages keep their settings");
	/* An unanswered SURE? goes away. */
	mainui_set_audio_master_volume(55U); draw(2);
	CHECK(click("RESET PAGE"),"reset again"); draw(260);
	CHECK(!find_text("SURE?") && mainui_get_audio_master_volume() == 55U,"reset question expires");
	/* Every page can be reset, and says it is at its defaults after. */
	mainui_set_filter_scale_mode(FILTER_SCALE_HQ2X); mainui_set_emulation_speed_pct(50U); mainui_set_mouse_scale(3U);
	mainui_set_spiram_pages_mode(3U); mainui_set_resident_bootloader_version(CU_BOOTLOADER_VERSION_V5); mainui_set_sd_allow_new_files(TRUE); mainui_set_save_path("elsewhere");
	mainui_set_gui_theme_file("other.cfg");
	main_cfg_capture_gui_runtime();         /* skipped while headless */
	main_cfg_apply_runtime_pending();
	for (p = 0; p <= 5; p++){
		if (!mainui_config_page_changed((auint)p)){ fprintf(stderr,"page %d\n",p); }
		CHECK(mainui_config_page_changed((auint)p),"page has changes");
		mainui_config_page_reset((auint)p); main_cfg_apply_runtime_pending();
		if (mainui_config_page_changed((auint)p)){ fprintf(stderr,"page %d\n",p); }
		CHECK(!mainui_config_page_changed((auint)p),"page back at its defaults");
	}
	CHECK(!mainui_get_mouse_enable() && strcmp(mainui_get_save_path(),"savestates") == 0,"values restored");
	CHECK(mainui_get_resident_bootloader_version() == CU_BOOTLOADER_VERSION_V6,"bootloader back at its default");

	/* Keyboard: Tab walks the controls in order, showing their help. */
	mui_close_all_windows(); draw(2);
	mui_open_config_page(mui_state.ctx,2); mui_refresh_visibility(); draw(4);
	mu_input_mousemove(mui_state.ctx,2,(int)CH - 2); draw(2);
	key(SDLK_TAB,0);
	CHECK(mui_state.ctx->nav_id != 0 && mui_nav_root == mui_find_container(mui_state.ctx,"DEVICES"),"Tab selects a control of the front window");
	draw(MU_TOOLTIP_DELAY + 2);
	CHECK(find_text("Searches every settings page"),"help shows for the selected control");
	start = 0;
	while (start++ < 40){
		mu_Context* c = mui_state.ctx;
		mu_Container* w = mui_nav_root;
		int at = mui_nav_find(c,w,c->nav_id,mui_nav_rect);
		CHECK(at >= 0,"selection exists");
		CHECK(c->nav_items[at].rect.y >= w->body.y - 1 && c->nav_items[at].rect.y + c->nav_items[at].rect.h <= w->body.y + w->body.h + 1,"selection is scrolled into view");
		CHECK(c->hover == c->nav_id,"pointer rests on the selection");
		if (c->nav_id != 0 && find_text("FAST FLASH") && mui_state.mouse_y >= find_text("FAST FLASH")->pos.y - 8 && mui_state.mouse_y <= find_text("FAST FLASH")->pos.y + 20){ break; }
		key(SDLK_TAB,0);
	}
	CHECK(start < 40,"Tab reaches FAST FLASH");
	draw(MU_TOOLTIP_DELAY + 2);
	CHECK(find_text("Runs faster than real time"),"its help shows without a mouse");
	shot("find-keyboard.bmp");
	CHECK(mainui_get_fast_flash(),"moving changes nothing");
	key(SDLK_SPACE,0);
	CHECK(!mainui_get_fast_flash(),"Space toggles it");
	key(SDLK_RETURN,0);
	CHECK(mainui_get_fast_flash(),"Enter toggles it back");
	{
		mu_Id here = mui_state.ctx->nav_id;
		key(SDLK_DOWN,0); CHECK(mui_state.ctx->nav_id != here,"Down moves on");
		key(SDLK_TAB,KMOD_LSHIFT); CHECK(mui_state.ctx->nav_id == here,"Shift+Tab moves back");
	}
	/* A choice: open it, pick with the keys, land back on it. */
	mui_nav_stop(); key(SDLK_TAB,0);
	while (!(find_text("SPI RAM") && abs(mui_state.mouse_y - find_text("SPI RAM")->pos.y) < 16)){ key(SDLK_TAB,0); CHECK(start++ < 200,"Tab reaches SPI RAM"); }
	{
		mu_Rect choice = mui_nav_rect;
		auint before = mainui_get_spiram_pages_mode();
		key(SDLK_RETURN,0); key(SDLK_TAB,0);
		CHECK(mui_nav_root != mui_find_container(mui_state.ctx,"DEVICES"),"Tab enters the open list");
		key(SDLK_DOWN,0); key(SDLK_DOWN,0); key(SDLK_RETURN,0);
		CHECK(mainui_get_spiram_pages_mode() != before,"list item chosen by keyboard");
		key(SDLK_TAB,0);
		CHECK(mui_nav_rect.x == choice.x && mui_nav_rect.y == choice.y,"selection returns to the choice");
	}
	/* A slider moves with Left and Right. */
	mainui_set_tv_sync_pll(TRUE);
	mui_open_config_page(mui_state.ctx,0); mui_refresh_visibility(); draw(4); mui_nav_stop(); key(SDLK_TAB,0);
	start = 0;
	while (!(find_text("PLL SKEW %") && abs(mui_state.mouse_y - find_text("PLL SKEW %")->pos.y - 4) < 8)){ key(SDLK_TAB,0); CHECK(start++ < 200,"Tab reaches the slider"); }
	key(SDLK_LEFT,0); key(SDLK_LEFT,0);
	CHECK(mainui_get_tv_sync_strength() == 98U,"Left lowers the slider");
	key(SDLK_RIGHT,0);
	CHECK(mainui_get_tv_sync_strength() == 99U,"Right raises it");
	/* The mouse takes over again. */
	{
		SDL_Event e = {0}; e.type = SDL_MOUSEMOTION; e.motion.x = 5; e.motion.y = 5;
		(void)mui_handle_event(&e);
		CHECK(mui_state.ctx->nav_id == 0,"moving the mouse ends keyboard selection");
	}
	/* Typing in a text box still types. */
	key(SDLK_f,KMOD_LCTRL); type("a b");
	CHECK(strcmp(mui_find_query,"a b") == 0,"space goes to the text box");
	key(SDLK_TAB,0);
	CHECK(mui_state.ctx->focus == 0 && mui_state.ctx->nav_id != 0,"Tab leaves the text box");

	guicore_quit();
	printf("PASS: search over %u settings, changed markers, page reset, keyboard control and help\n",(unsigned)mui_find_count);
	return 0;
}
