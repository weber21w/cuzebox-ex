/* Settings search, changed markers and keyboard navigation. Part of
** mui_integration.c. */

static void mui_build_config_page_window(mu_Context* ctx);
#ifdef ENABLE_NETPLAY
static void mui_build_netplay_settings_window(mu_Context* ctx);
#endif

/* ---- Finding a control by its label ---- */

/* Scrolls cnt so that rect, drawn this frame, will be inside it. */
static void mui_scroll_into_view(mu_Container* cnt, mu_Rect rect)
{
	int margin = 6;
	if (cnt == NULL){ return; }
	if (rect.y < cnt->body.y + margin){
		cnt->scroll.y -= cnt->body.y + margin - rect.y;
	}else if (rect.y + rect.h > cnt->body.y + cnt->body.h - margin){
		cnt->scroll.y += rect.y + rect.h + margin - (cnt->body.y + cnt->body.h);
	}
	if (cnt->scroll.y < 0){ cnt->scroll.y = 0; }
}

#define MUI_FIND_SHOW_FRAMES 150
static char mui_find_goal[48];          /* label to scroll to and outline */
static mui_window_id_t mui_find_goal_win;
static int  mui_find_goal_frames = 0;   /* frames left to outline it */

/* ---- Markers on settings changed from their defaults ---- */

static mu_Container* mui_mark_cnt = NULL;
static auint mui_mark_page = 0U;

static void mui_mark_draw(mu_Context* ctx, char const* label, mu_Rect rect)
{
	int size = 5;
	int x = rect.x + ctx->style->padding + mui_get_text_width(label, -1) + 4;
	if (x + size > rect.x + rect.w){ x = rect.x + rect.w - size; }
	mu_draw_rect(ctx, mu_rect(x, rect.y + (rect.h - size) / 2, size, size), ctx->style->colors[MU_COLOR_TEXT]);
}

/* Every control text drawn. Only labels directly in the page count, not the
** same words in a popup over it. */
static void mui_text_hook(mu_Context* ctx, char const* str, mu_Rect rect)
{
	mu_Container* root = mu_get_root_container(ctx);
	if ((mui_mark_cnt != NULL) && (root == mui_mark_cnt) && mainui_config_label_changed(mui_mark_page, str)){
		mui_mark_draw(ctx, str, rect);
	}
	if ((mui_find_goal_frames > 0) && (strcmp(str, mui_find_goal) == 0) &&
	    (root != NULL) && (root == mui_find_container(ctx, mui_window_desc(mui_find_goal_win)->title))){
		mu_Rect box = mu_rect(rect.x - 1, rect.y - 1, rect.w + 2, rect.h + 2);
		int w = mui_get_text_width(str, -1) + ctx->style->padding * 2 + 10;
		if (box.w > w){ box.w = w; }
		mu_draw_box(ctx, box, ctx->style->colors[MU_COLOR_TEXT]);
		/* Sizes settle over the first frames, so keep following it. */
		if (mui_find_goal_frames > MUI_FIND_SHOW_FRAMES - 8){ mui_scroll_into_view(mu_get_current_container(ctx), rect); }
	}
}

static void mui_mark_begin(mu_Context* ctx, auint page)
{
	mui_mark_page = page;
	mui_mark_cnt = mu_get_root_container(ctx);
}

static void mui_mark_end(void)
{
	mui_mark_cnt = NULL;
}

/* ---- The index: labels and help of every settings page ---- */

#define MUI_FIND_MAX  256U
#define MUI_FIND_ROWS 10U

typedef struct{
	char  label[48];
	char  tip[256];
	mui_window_id_t win;
	int   page;             /* settings page, or -1 for another window */
	auint tab;              /* INPUT's tab */
	auint sub;              /* VIRT DEV's sub-page */
} mui_find_entry_t;

/* What people may call a setting that its label and help do not. */
static struct{ char const* label; char const* words; } const mui_find_words[] = {
	{ "PATH", "filters scanlines crt shader smoothing hq2x xbr renderer" },
	{ "POST", "crt filter shader" },
	{ "SCALER", "filter upscale" },
	{ "FRAME RATE LIMITER", "vsync fps turbo fast forward uncapped" },
	{ "FRAME MERGE", "flicker ghosting" },
	{ "SAMPLING", "aspect stretch" },
	{ "EMULATION SPEED", "slowdown" },
	{ "GUI CURSOR SPEED", "joystick" },
	{ "HOVER HELP", "tooltips tips" },
	{ "LATENCY", "lag buffer stutter" },
	{ "VOLUME", "loudness mute quiet" },
	{ "THEME", "colours skin dark light" },
	{ "SERIAL", "wifi uart rs232 internet" },
	{ "ALLOW NEW SD FILES", "write protect saves" },
	{ "SPLIT GAMEPADS P1/P2", "joystick two players allocation" },
	{ "CONTROLLER MAPPING", "deadzone buttons remap joystick stick" },
	{ "SHORTCUTS", "hotkeys keys bindings" },
};

static mui_find_entry_t mui_find_index[MUI_FIND_MAX];
static auint mui_find_count = 0U;
static char  mui_find_query[40];
static boole mui_find_focus = FALSE;

/* Where the scan is, and the last few texts it saw. */
static mui_find_entry_t mui_find_scan;
static struct{ char str[48]; mu_Rect rect; } mui_find_texts[4];
static auint mui_find_text_pos = 0U;

static void mui_find_add(char const* label, char const* tip)
{
	/* The buttons every page has. */
	static char const* const skip[] = { "FIND...", "RESET PAGE", "SURE?", "SAVE", "RELOAD", "DEFAULTS", "SAVED", "MODIFIED" };
	mui_find_entry_t* e;
	auint i;
	for (i = 0U; i < sizeof(skip) / sizeof(skip[0]); i++){ if (strcmp(label, skip[i]) == 0){ return; } }
	if ((label[0] == 0) || (mui_find_count >= MUI_FIND_MAX)){ return; }
	for (i = 0U; i < mui_find_count; i++){
		e = &mui_find_index[i];
		if ((e->win == mui_find_scan.win) && (strcmp(e->label, label) == 0)){ return; }
	}
	e = &mui_find_index[mui_find_count++];
	*e = mui_find_scan;
	snprintf(e->label, sizeof(e->label), "%s", label);
	snprintf(e->tip, sizeof(e->tip), "%s", tip);
}

static void mui_find_scan_text(mu_Context* ctx, char const* str, mu_Rect rect)
{
	auint i = mui_find_text_pos++ % 4U;
	(void)ctx;
	snprintf(mui_find_texts[i].str, sizeof(mui_find_texts[i].str), "%s", str);
	mui_find_texts[i].rect = rect;
}

/* Help was offered for r: the setting is named by the latest text inside it. */
static void mui_find_scan_tip(mu_Context* ctx, mu_Rect r, char const* tip)
{
	auint n;
	(void)ctx;
	/* A choice offers the same help again on its button, which shows a value. */
	if (strcmp(tip, mui_find_scan.tip) == 0){ return; }
	for (n = 1U; (n <= 4U) && (n <= mui_find_text_pos); n++){
		auint i = (mui_find_text_pos - n) % 4U;
		mu_Rect t = mui_find_texts[i].rect;
		if ((t.x >= r.x) && (t.y >= r.y) && (t.x + t.w <= r.x + r.w) && (t.y + t.h <= r.y + r.h)){
			mui_find_add(mui_find_texts[i].str, tip);
			snprintf(mui_find_scan.tip, sizeof(mui_find_scan.tip), "%s", tip);
			return;
		}
	}
}

static void mui_find_scan_window(mu_Context* ctx, mui_window_id_t win, void (*build)(mu_Context*))
{
	boole* show = mui_window_show_ptr(win);
	if ((show == NULL) || !mui_window_available(win)){ return; }
	*show = TRUE;
	mui_find_scan.win = win;
	mui_find_scan.tip[0] = 0;
	mui_find_text_pos = 0U;
	mu_begin(ctx);
	build(ctx);
	mu_end(ctx);
	*show = FALSE;
}

/* Lays the pages out once in a context nobody sees or clicks, so that the
** index always holds what the pages really offer right now. */
static void mui_find_build_index(mu_Context* main_ctx)
{
	mui_state_t saved = mui_state;
	boole seen[MUI_WIN_COUNT];
	int   page = mui_cfg_page;
	auint tab = mui_input_cfg_tab;
	auint sub = mui_vdev_page;
	boole picker = mui_cfg_gui_picker_open;
	boole picker_new = mui_cfg_gui_picker_just_opened;
	int   p;
	mu_Context* ctx = (mu_Context*)calloc(1U, sizeof(*ctx));
	mui_find_count = 0U;
	if (ctx == NULL){ return; }
	memcpy(seen, mui_window_seen_frame, sizeof(seen));
	mu_init(ctx);
	ctx->text_width = mui_text_width;
	ctx->text_height = mui_text_height;
	ctx->_style = *main_ctx->style;
	ctx->tooltip_off = 1;
	ctx->mouse_pos = mu_vec2(-1000, -1000);
	ctx->text_hook = mui_find_scan_text;
	ctx->tip_hook = mui_find_scan_tip;
	mui_state.ctx = ctx;
	mui_cfg_gui_picker_open = FALSE;
	memset(&mui_find_scan, 0, sizeof(mui_find_scan));
	for (p = 0; p <= 5; p++){
		auint tabs = (p == 1) ? 3U : 1U;
		auint t;
		for (t = 0U; t < tabs; t++){
			static auint const subs[] = { 0U, 2U, 3U };
			auint s;
			for (s = 0U; s < ((t == 2U) ? 3U : 1U); s++){
				mui_cfg_page = p;
				mui_input_cfg_tab = t;
				mui_vdev_page = subs[s];
				mui_find_scan.page = p;
				mui_find_scan.tab = t;
				mui_find_scan.sub = subs[s];
				mui_find_scan_window(ctx, mui_cfg_page_to_window_id(p), mui_build_config_page_window);
			}
		}
	}
	mui_find_scan.page = -1;
	mui_find_scan_window(ctx, MUI_WIN_SCREENSHOT, mui_build_tool_screenshot_window);
#ifdef ENABLE_NETPLAY
	mui_find_scan_window(ctx, MUI_WIN_NETPLAY_SETTINGS, mui_build_netplay_settings_window);
#endif
	/* These two edit a draft of their own, so they are only listed. */
	if (mui_window_available(MUI_WIN_SHORTCUTS)){
		mui_find_scan.win = MUI_WIN_SHORTCUTS;
		mui_find_add("SHORTCUTS", "Which keys and gamepad buttons control the emulator.");
	}
	mui_find_scan.win = MUI_WIN_CONTROLLER_MAPPING;
	mui_find_add("CONTROLLER MAPPING", "Assign physical gamepads to players and set their buttons.");
	mui_state = saved;
	mui_cfg_page = page;
	mui_input_cfg_tab = tab;
	mui_vdev_page = sub;
	mui_cfg_gui_picker_open = picker;
	mui_cfg_gui_picker_just_opened = picker_new;
	memcpy(mui_window_seen_frame, seen, sizeof(seen));
	free(ctx);
}

/* ---- Matching ---- */

/* Where word (any case) starts in text, or -1. */
static int mui_find_word_at(char const* text, char const* word, size_t len)
{
	int at;
	for (at = 0; text[at] != 0; at++){
		if (SDL_strncasecmp(text + at, word, len) == 0){ return at; }
	}
	return -1;
}

/* 0 is the best match, -1 none: every word must be in the entry somewhere. */
static int mui_find_rank(mui_find_entry_t const* e, char const* query)
{
	int rank = -1;
	while (*query != 0){
		size_t len;
		int r;
		auint i;
		while (*query == ' '){ query++; }
		len = strcspn(query, " ");
		if (len == 0U){ break; }
		r = mui_find_word_at(e->label, query, len);
		if (r >= 0){
			r = (r == 0) ? 0 : 1;
		}else{
			for (i = 0U; i < sizeof(mui_find_words) / sizeof(mui_find_words[0]); i++){
				if ((strcmp(mui_find_words[i].label, e->label) == 0) && (mui_find_word_at(mui_find_words[i].words, query, len) >= 0)){ r = 2; }
			}
			if (r < 0){
				if (mui_find_word_at(mui_window_desc(e->win)->title, query, len) >= 0){ r = 3; }
				else if (mui_find_word_at(e->tip, query, len) >= 0){ r = 4; }
				else { return -1; }
			}
		}
		if (r > rank){ rank = r; }
		query += len;
	}
	return rank;
}

/* ---- The window ---- */

static void mui_find_open(mu_Context* ctx)
{
	mui_find_build_index(ctx);
	mui_find_query[0] = 0;
	mui_find_focus = TRUE;
	mui_window_open(ctx, MUI_WIN_FIND_SETTING);
}

/* Opens the page an entry is on, scrolled to it and with it outlined. */
static void mui_find_go(mu_Context* ctx, mui_find_entry_t const* e)
{
	mui_window_close(ctx, MUI_WIN_FIND_SETTING);
	if (e->page >= 0){
		mui_input_cfg_tab = (e->page == 1) ? e->tab : mui_input_cfg_tab;
		if ((e->page == 1) && (e->tab == 2U)){ mui_vdev_page = e->sub; }
		mui_open_config_page(ctx, e->page);
	}else{
		if (e->win == MUI_WIN_SHORTCUTS){ mui_shortcuts_begin(); }
		if (e->win == MUI_WIN_CONTROLLER_MAPPING){ mui_padmap_begin(); }
		mui_window_open(ctx, e->win);
	}
	snprintf(mui_find_goal, sizeof(mui_find_goal), "%s", e->label);
	mui_find_goal_win = e->win;
	mui_find_goal_frames = MUI_FIND_SHOW_FRAMES;
}

static void mui_build_find_window(mu_Context* ctx)
{
	mui_find_entry_t const* go = NULL;
	mui_find_entry_t const* first = NULL;
	char* query = mui_find_query;
	auint total = 0U;
	auint shown = 0U;
	auint i;
	int   rank;
	int   res;
	if (mui_find_goal_frames > 0){ mui_find_goal_frames--; }
	if (!mui_window_begin(ctx, MUI_WIN_FIND_SETTING)){ return; }
	mu_layout_row(ctx, 1, (int[]){ -1 }, 24);
	if (mui_find_focus){ mu_set_focus(ctx, mu_get_id(ctx, &query, (int)sizeof(query))); mui_find_focus = FALSE; }
	res = mu_textbox(ctx, query, (int)sizeof(mui_find_query));
	for (rank = 0; rank <= 4; rank++){
		for (i = 0U; i < mui_find_count; i++){
			mui_find_entry_t const* e = &mui_find_index[i];
			char row[96];
			if (mui_find_rank(e, query) != rank){ continue; }
			total++;
			if (first == NULL){ first = e; }
			if (shown >= MUI_FIND_ROWS){ continue; }
			shown++;
			snprintf(row, sizeof(row), "%s > %s", mui_window_desc(e->win)->title, e->label);
			if (mui_get_text_width(row, -1) + ctx->style->padding * 2 > mu_get_current_container(ctx)->body.w - ctx->style->padding * 2){
				snprintf(row, sizeof(row), "%s", e->label);
			}
			mu_push_id(ctx, &i, (int)sizeof(i));
			if (mu_button_ex(ctx, row, 0, 0)){ go = e; }
			mu_tooltip(ctx, e->tip);
			mu_pop_id(ctx);
		}
	}
	mu_layout_row(ctx, 1, (int[]){ -1 }, 0);
	if (query[strspn(query, " ")] == 0){
		mu_label(ctx, "TYPE PART OF A NAME OR DESCRIPTION");
	}else if (total == 0U){
		mu_label(ctx, "NOTHING FOUND");
	}else if (total > shown){
		char more[64];
		snprintf(more, sizeof(more), "%u MORE: KEEP TYPING TO NARROW IT", (unsigned)(total - shown));
		mu_label(ctx, more);
	}else{
		mu_label(ctx, "ENTER OPENS THE FIRST ONE");
	}
	mui_window_end(ctx, MUI_WIN_FIND_SETTING);
	if ((res & MU_RES_SUBMIT) && (go == NULL)){ go = first; }
	if (go != NULL){ mui_find_go(ctx, go); }
}

/* ---- The top row of each settings page ---- */

static int mui_reset_page = -1;         /* page whose reset awaits a second click */
static int mui_reset_frame = 0;

static void mui_config_page_header(mu_Context* ctx)
{
	int  page = mui_cfg_page;
	int  find_w = mui_button_width("FIND...");
	int  reset_w = mui_button_width("RESET PAGE");
	/* INPUT's other tabs hold devices, not settings with a default. */
	boole can_reset = ((page != 1) || (mui_input_cfg_tab == 1U)) ? TRUE : FALSE;
	int  right = find_w + ctx->style->spacing + 1 + (can_reset ? (reset_w + ctx->style->spacing) : 0);
	mu_layout_row(ctx, can_reset ? 3 : 2, (int[]){ -right, find_w, reset_w }, 22);
	mu_label(ctx, mainui_get_config_dirty() ? "MODIFIED" : "SAVED");
	mu_tooltip(ctx, "Whether these settings match the config file.");
	if (mui_button_tip(ctx, "FIND...", "Searches every settings page by name or description. Ctrl+F opens it too.")){ mui_find_open(ctx); }
	if (can_reset){
		if ((mui_reset_page == page) && (ctx->frame - mui_reset_frame > 240)){ mui_reset_page = -1; }
		if (!mainui_config_page_changed((auint)page)){
			(void)mui_disabled_button(ctx, "RESET PAGE");
		}else if (mu_button(ctx, (mui_reset_page == page) ? "SURE?" : "RESET PAGE")){
			if (mui_reset_page == page){
				mainui_config_page_reset((auint)page);
				mui_sync_config_buffers();
				mui_reset_page = -1;
			}else{
				mui_reset_page = page;
				mui_reset_frame = ctx->frame;
			}
		}
		mu_tooltip(ctx, (page == 1) ? "Puts this tab's settings back to their defaults. Click twice. Ports and virtual devices are kept." :
			"Puts this page's settings back to their defaults. Click twice. A small square marks each setting that differs from its default.");
	}
	mu_layout_row(ctx, 1, (int[]){ -1 }, 0);
}

/* ---- Keyboard navigation ----
** Tab moves the menu's pointer from control to control, so hover help and
** clicks work just as with a mouse or a gamepad. */

static int   mui_nav_frames = 0;        /* frames left to follow the control */
static mu_Rect mui_nav_rect;            /* where the control was last seen */
static mu_Id   mui_nav_back = 0;        /* control that opened the popup */
static mu_Rect mui_nav_back_rect;
static mu_Container* mui_nav_root = NULL;

static void mui_nav_stop(void)
{
	mui_state.ctx->nav_id = 0;
	mui_nav_frames = 0;
}

/* The front window that has controls; the top bar only when alone. */
static mu_Container* mui_nav_front(mu_Context* ctx)
{
	mu_Container* bar = mui_find_container(ctx, "##topbar");
	mu_Container* best = NULL;
	int i;
	for (i = 0; i < ctx->nav_count; i++){
		mu_Container* root = ctx->nav_items[i].root;
		if (root == NULL){ continue; }
		if ((best == NULL) || (best == bar) || ((root != bar) && (root->zindex > best->zindex))){ best = root; }
	}
	return best;
}

/* The control in this frame's list, or -1. A button's id comes from its text,
** so one whose text just changed is known by its place instead. */
static int mui_nav_find(mu_Context* ctx, mu_Container* root, mu_Id id, mu_Rect rect)
{
	int i;
	if (id == 0){ return -1; }
	for (i = 0; i < ctx->nav_count; i++){
		if ((ctx->nav_items[i].id == id) && (ctx->nav_items[i].root == root)){ return i; }
	}
	for (i = 0; i < ctx->nav_count; i++){
		if ((ctx->nav_items[i].root == root) && (ctx->nav_items[i].rect.x == rect.x) && (ctx->nav_items[i].rect.y == rect.y)){ return i; }
	}
	return -1;
}

static void mui_nav_move(mu_Context* ctx, int dir)
{
	mu_Container* root = mui_nav_front(ctx);
	int at, i;
	if (root == NULL){ return; }
	if (root != mui_nav_root){
		mu_Id back = mui_nav_back;
		mu_Rect back_rect = mui_nav_back_rect;
		mui_nav_back = ctx->nav_id;
		mui_nav_back_rect = mui_nav_rect;
		mui_nav_root = root;
		at = mui_nav_find(ctx, root, back, back_rect);
		if (at >= 0){ dir = 0; }        /* a popup closed: back to what opened it */
	}else{
		at = mui_nav_find(ctx, root, ctx->nav_id, mui_nav_rect);
	}
	if (at < 0){ at = (dir > 0) ? -1 : ctx->nav_count; }
	for (i = 0; i <= ctx->nav_count; i++){
		at += dir;
		if (at >= ctx->nav_count){ at = 0; }
		if (at < 0){ at = ctx->nav_count - 1; }
		if ((ctx->nav_items[at].root == root) && (ctx->nav_items[at].id != 0)){ break; }
		if (dir == 0){ dir = 1; }
	}
	ctx->nav_id = ctx->nav_items[at].id;
	mui_nav_rect = ctx->nav_items[at].rect;
	mui_nav_frames = 4;
	mu_set_focus(ctx, 0);
}

/* After each frame: bring the control into view and put the pointer on it. */
static void mui_nav_follow(void)
{
	mu_Context* ctx = mui_state.ctx;
	mu_NavItem const* item;
	int at;
	if (ctx->nav_id == 0){ return; }
	at = mui_nav_find(ctx, mui_nav_root, ctx->nav_id, mui_nav_rect);
	if (at < 0){ return; }
	item = &ctx->nav_items[at];
	ctx->nav_id = item->id;
	mui_nav_rect = item->rect;
	if (mui_nav_frames == 0){ return; }
	mui_nav_frames--;
	mui_scroll_into_view(item->cnt, item->rect);
	mui_state.mouse_x = item->rect.x + mu_min(item->rect.w / 2, 24);
	mui_state.mouse_y = item->rect.y + item->rect.h / 2;
	mui_state.mouse_inside = TRUE;
	mu_input_mousemove(ctx, mui_state.mouse_x, mui_state.mouse_y);
}

/* Keys that act on the selected control instead of a text box. */
static boole mui_nav_key_event(SDL_Event const* ev)
{
	mu_Context* ctx = mui_state.ctx;
	SDL_Keycode key = ev->key.keysym.sym;
	auint mod = (auint)ev->key.keysym.mod;
	boole typing;
	if ((ev->type != SDL_KEYDOWN) || mui_shortcuts.active || mui_padmap.active){ return FALSE; }
	if ((key == SDLK_f) && ((mod & KMOD_CTRL) != 0U) && ((mod & KMOD_ALT) == 0U)){
		mui_find_open(ctx);
		return TRUE;
	}
	if ((mod & (KMOD_CTRL | KMOD_ALT | KMOD_GUI)) != 0U){ return FALSE; }
	if (key == SDLK_TAB){
		mui_nav_move(ctx, ((mod & KMOD_SHIFT) != 0U) ? -1 : 1);
		return TRUE;
	}
	typing = (ctx->focus != 0) ? TRUE : FALSE;
	if ((ctx->nav_id == 0) || typing){ return FALSE; }
	switch (key){
		case SDLK_UP:   mui_nav_move(ctx, -1); return TRUE;
		case SDLK_DOWN: mui_nav_move(ctx, 1);  return TRUE;
		case SDLK_SPACE:
		case SDLK_RETURN:
		case SDLK_KP_ENTER:
			if (ev->key.repeat != 0){ return TRUE; }
			mu_input_mousedown(ctx, mui_state.mouse_x, mui_state.mouse_y, MU_MOUSE_LEFT);
			mu_input_mouseup(ctx, mui_state.mouse_x, mui_state.mouse_y, MU_MOUSE_LEFT);
			return TRUE;
		default: return FALSE;
	}
}
