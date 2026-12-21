#include <ctype.h>
/* Layout audit: open every GUI window on a 640x560 canvas, scroll through it,
** and fail on text cut off at a side or content wider than its window. */
#define SDL_MAIN_HANDLED
#undef main
#define main audit_emulator_main
#include "../../main.c"
#undef main
#include "../../microui/mui_integration.c"
#define CW 640U
#define CH 560U
static uint32 canvas[CW*CH];
static int failures;
static char reported[256][112];
static int nreported;

static void draw(void)
{
	memset(canvas,0,sizeof(canvas));
	mui_render_overlay(canvas,CW,CW,CH);
}

static void report(char const* window, char const* what)
{
	char key[112];
	int i;
	snprintf(key,sizeof(key),"%s|%s",window,what);
	for (i = 0; i < nreported; i++){ if (strcmp(reported[i],key) == 0){ return; } }
	if (nreported < 256){ strcpy(reported[nreported++],key); }
	fprintf(stderr,"FAIL: %s: %s\n",window,what);
	failures++;
}

/* Text drawn partly outside its clip rect, left or right, while fully
** inside it vertically (rows scrolled half out are not a layout fault). */
static void audit_text(char const* window)
{
	mu_Command* cmd = NULL;
	mu_Rect clip = mu_rect(0,0,0x1000000,0x1000000);
	char what[96];
	while (mu_next_command(mui_state.ctx,&cmd)){
		if (cmd->type == MU_COMMAND_CLIP){ clip = cmd->clip.rect; continue; }
		if (cmd->type != MU_COMMAND_TEXT || clip.w >= 0x100000){ continue; }
		{
			int x = cmd->text.pos.x, y = cmd->text.pos.y;
			int w = mui_get_text_width(cmd->text.str,-1), h = mui_get_text_height();
			if (y < clip.y || y + h > clip.y + clip.h){ continue; }
			if (x >= clip.x - 1 && x + w <= clip.x + clip.w + 1){ continue; }
			snprintf(what,sizeof(what),"\"%.60s\" cut off (needs %d px, has %d)",cmd->text.str,w,clip.w);
			report(window,what);
		}
	}
}

static void audit_window(char const* title)
{
	mu_Container* cnt;
	int y, extra;
	char what[96];
	for (y = 0; y < 8; y++){ draw(); }   /* fitted sizes and scrollbars settle over a few frames */
	cnt = mui_find_container(mui_state.ctx,title);
	if ((cnt == NULL) || !cnt->open){ return; }
	/* microui scrolls sideways once content plus padding passes the body */
	if (cnt->content_size.x + mui_state.ctx->style->padding * 2 > cnt->body.w){
		snprintf(what,sizeof(what),"content %d px wider than window %d px",cnt->content_size.x + mui_state.ctx->style->padding * 2,cnt->body.w);
		report(title,what);
	}
	if ((cnt->rect.x < 0) || (cnt->rect.y < 0) || (cnt->rect.x + cnt->rect.w > CW) || (cnt->rect.y + cnt->rect.h > CH)){
		snprintf(what,sizeof(what),"window %d,%d %dx%d goes off the screen",cnt->rect.x,cnt->rect.y,cnt->rect.w,cnt->rect.h);
		report(title,what);
	}
	{   /* sizes must settle: scrollbars that come and go make a window flicker */
		mu_Rect body = cnt->body;
		int k;
		for (k = 0; k < 3; k++){
			draw();
			if ((cnt->body.w != body.w) || (cnt->body.h != body.h)){
				snprintf(what,sizeof(what),"size keeps changing (%dx%d, then %dx%d)",body.w,body.h,cnt->body.w,cnt->body.h);
				report(title,what);
				break;
			}
		}
	}
	extra = cnt->content_size.y - cnt->body.h;
	for (y = 0; ; y += (cnt->body.h > 40) ? cnt->body.h / 2 : 20){
		cnt->scroll.y = y;
		draw(); draw();
		audit_text(title);
		if (y >= extra){ break; }
	}
	cnt->scroll.y = 0;
	if (getenv("AUDIT_SHOTS") != NULL){   /* AUDIT_SHOTS=dir saves each window as a BMP */
		char path[256];
		SDL_Surface* surface;
		char const* c;
		int n = snprintf(path,sizeof(path),"%s/",getenv("AUDIT_SHOTS"));
		for (c = title; *c != 0 && n < (int)sizeof(path) - 8; c++){ path[n++] = isalnum((unsigned char)*c) ? *c : '_'; }
		snprintf(path + n,sizeof(path) - (size_t)n,"%s.bmp",(mui_input_cfg_tab != 0U && strcmp(title,"INPUT") == 0) ? (mui_input_cfg_tab == 1U ? "-sdl" : "-vdev") : "");
		draw(); draw();
		surface = SDL_CreateRGBSurfaceFrom(canvas,CW,CH,32,CW*4,0x00ff0000,0x0000ff00,0x000000ff,0);
		if (surface != NULL){ SDL_SaveBMP(surface,path); SDL_FreeSurface(surface); }
	}
}

int main(void)
{
	static int const pages[] = { 0, 1, 2, 3, 4, 5 };
	int id, p;
	appcfg_defaults(&main_cfg); main_headless = TRUE;
	main_cfgfile = "audit.cfg";
	if (!guicore_init(GUICORE_HEADLESS,"Layout audit")){ fprintf(stderr,"FAIL: offscreen canvas\n"); return 1; }
	mui_state.ctx = calloc(1U,sizeof(*mui_state.ctx));
	mu_init(mui_state.ctx);
	mui_state.ctx->text_width = mui_text_width; mui_state.ctx->text_height = mui_text_height;
	mui_filedialog_init(&mui_rom_dialog); mui_filedialog_init(&mui_dir_dialog); mui_filedialog_init(&mui_cfg_file_dialog);

	for (p = 0; p < 6; p++){
		mui_close_all_windows();
		mui_open_config_page(mui_state.ctx,pages[p]); mui_refresh_visibility();
		audit_window(mui_window_desc(mui_cfg_page_to_window_id(pages[p]))->title);
	}
	for (p = 0; p < 3; p++){   /* each Input tab */
		mui_close_all_windows();
		mui_input_cfg_tab = (auint)p;
		mui_open_config_page(mui_state.ctx,1); mui_refresh_visibility();
		audit_window("INPUT");
	}
	mui_input_cfg_tab = 0U;
	for (id = 0; id < (int)MUI_WIN_COUNT; id++){
		mui_window_desc_t const* desc = mui_window_desc((mui_window_id_t)id);
		if (desc == NULL){ continue; }
		for (p = 0; p < 6 && mui_cfg_page_to_window_id(pages[p]) != (mui_window_id_t)id; p++){}
		if (p < 6){ continue; }   /* config pages were audited above, each with its page selected */
		mui_close_all_windows();
		mui_window_open(mui_state.ctx,(mui_window_id_t)id); mui_refresh_visibility();
		audit_window(desc->title);
	}
	guicore_quit();
	if (failures){ fprintf(stderr,"FAIL: %d layout problems\n",failures); return 1; }
	puts("PASS: every window fits its text and its width at 640x560");
	return 0;
}
