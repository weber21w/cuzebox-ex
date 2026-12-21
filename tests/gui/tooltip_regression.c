/* Hover help: checkbox explanations live in tooltips, not inline labels. */
#define SDL_MAIN_HANDLED
#undef main
#define main tooltip_emulator_main
#include "../../main.c"
#undef main
#include "../../microui/mui_integration.c"
#define CHECK(c, msg) do { if (!(c)) { fprintf(stderr,"FAIL: %s (%d)\n",msg,__LINE__); return 1; } } while(0)
#define CW 640U
#define CH 560U
static uint32 canvas[CW*CH];
static void draw(void)
{
	memset(canvas,0,sizeof(canvas));
	mui_render_overlay(canvas,CW,CW,CH);
}
/* The last frame's draw command that starts with text, or NULL. */
static mu_TextCommand* find_text(char const* text)
{
	mu_Command* cmd = NULL;
	mu_TextCommand* hit = NULL;
	while (mu_next_command(mui_state.ctx,&cmd)){
		if (cmd->type == MU_COMMAND_TEXT && strncmp(cmd->text.str,text,strlen(text)) == 0){ hit = &cmd->text; }
	}
	return hit;
}
static void hover(int x, int y, int frames)
{
	mu_input_mousemove(mui_state.ctx,x,y);
	while (frames-- > 0){ draw(); }
}
int main(void)
{
	mu_TextCommand* t;
	int x, y;
	appcfg_defaults(&main_cfg); main_headless = TRUE;
	main_cfgfile = "tooltip.cfg";
	CHECK(guicore_init(GUICORE_HEADLESS,"Tooltip test"),"offscreen canvas");
	mui_state.ctx = calloc(1U,sizeof(*mui_state.ctx)); CHECK(mui_state.ctx,"allocate GUI");
	mu_init(mui_state.ctx);
	mui_state.ctx->text_width = mui_text_width; mui_state.ctx->text_height = mui_text_height;
	mui_filedialog_init(&mui_rom_dialog); mui_filedialog_init(&mui_dir_dialog); mui_filedialog_init(&mui_cfg_file_dialog);
	mui_open_config_page(mui_state.ctx,2); mui_refresh_visibility();
	draw(); draw();

	CHECK(find_text("OFF: EXISTING SD FILES") == NULL,"SD explanation is no longer inline");
	CHECK(find_text("OFF: LOADS HUGE FOLDERS") == NULL,"subfolder explanation is no longer inline");
	mui_find_container(mui_state.ctx,"DEVICES")->scroll.y = 10000;  /* SD options sit at the bottom */
	draw(); draw();
	t = find_text("ALLOW NEW SD FILES"); CHECK(t,"checkbox drawn");
	x = t->pos.x + 4; y = t->pos.y + 4;

	hover(x,y,MU_TOOLTIP_DELAY - 2);
	CHECK(find_text("Needed to create") == NULL,"help waits for the hover delay");
	hover(x,y,4);
	t = find_text("Needed to create"); CHECK(t,"help shows after resting on the checkbox");
	CHECK(t->pos.x >= 0 && t->pos.x < (int)CW && t->pos.y >= 0 && t->pos.y < (int)CH,"help stays on the canvas");
	CHECK(find_text("Off: existing SD files") != NULL,"help wraps onto its second line");

	{
		SDL_Surface *surface = SDL_CreateRGBSurfaceFrom(canvas,CW,CH,32,CW*4,0x00ff0000,0x0000ff00,0x000000ff,0);
		CHECK(surface,"screenshot surface"); SDL_SaveBMP(surface,"tooltip.bmp"); SDL_FreeSurface(surface);
	}

	CHECK(t->pos.x + mui_get_text_width(t->str,-1) <= (int)CW,"help fits inside the right edge");

	hover(2,(int)CH - 2,2);
	CHECK(find_text("Needed to create") == NULL,"help hides when the pointer leaves");
	hover(x,y,MU_TOOLTIP_DELAY - 2);
	CHECK(find_text("Needed to create") == NULL,"returning restarts the delay");

	/* A labeled choice: help on both its label and its button. */
	mui_close_config_pages(mui_state.ctx);
	mainui_set_render_path(RENDER_PATH_POTATO);
	mui_open_config_page(mui_state.ctx,0); mui_refresh_visibility();
	hover(2,(int)CH - 2,2);
	CHECK(find_text("POTATO DISABLES") == NULL,"render path explanation is no longer inline");
	t = find_text("PATH"); CHECK(t,"PATH label drawn");
	x = t->pos.x + 2; y = t->pos.y + 2;
	hover(x,y,MU_TOOLTIP_DELAY + 2);
	CHECK(find_text("POTATO: fastest") != NULL,"help on the choice label");
	hover(2,(int)CH - 2,2);
	t = find_text("POTATO"); CHECK(t,"PATH button drawn");
	hover(t->pos.x + 2,t->pos.y + 2,MU_TOOLTIP_DELAY + 2);
	CHECK(find_text("STAGED: the full") != NULL,"help on the choice button");
	{
		SDL_Surface *surface = SDL_CreateRGBSurfaceFrom(canvas,CW,CH,32,CW*4,0x00ff0000,0x0000ff00,0x000000ff,0);
		CHECK(surface,"screenshot surface"); SDL_SaveBMP(surface,"tooltip-choice.bmp"); SDL_FreeSurface(surface);
	}

	/* The longest help, low in the window, still fits the screen whole. */
	hover(2,(int)CH - 2,2);
	t = find_text("INTERLACE"); CHECK(t,"INTERLACE label drawn");
	hover(t->pos.x + 2,t->pos.y + 2,MU_TOOLTIP_DELAY + 2);
	t = find_text("For games that draw"); CHECK(t && t->pos.y >= 0,"long help starts on screen");
	t = find_text(".UZE HINT: follows"); CHECK(t && t->pos.y + mui_text_height(NULL) <= (int)CH,"long help ends on screen");
	{
		SDL_Surface *surface = SDL_CreateRGBSurfaceFrom(canvas,CW,CH,32,CW*4,0x00ff0000,0x0000ff00,0x000000ff,0);
		CHECK(surface,"screenshot surface"); SDL_SaveBMP(surface,"tooltip-long.bmp"); SDL_FreeSurface(surface);
	}

	/* HOVER HELP off: the same rest on the same control shows nothing. */
	CHECK(mainui_get_gui_hover_help(),"hover help is on by default");
	hover(2,(int)CH - 2,2);
	t = find_text("HOVER HELP"); CHECK(t,"HOVER HELP checkbox drawn");
	x = t->pos.x + 4; y = t->pos.y + 4;
	hover(x,y,MU_TOOLTIP_DELAY + 2);
	CHECK(find_text("Shows help like this") != NULL,"HOVER HELP explains itself");
	{
		SDL_Surface *surface = SDL_CreateRGBSurfaceFrom(canvas,CW,CH,32,CW*4,0x00ff0000,0x0000ff00,0x000000ff,0);
		CHECK(surface,"screenshot surface"); SDL_SaveBMP(surface,"tooltip-switch.bmp"); SDL_FreeSurface(surface);
	}
	mu_input_mousedown(mui_state.ctx,x,y,MU_MOUSE_LEFT); draw();
	mu_input_mouseup(mui_state.ctx,x,y,MU_MOUSE_LEFT); draw();
	CHECK(!mainui_get_gui_hover_help(),"clicking the checkbox turns hover help off");
	hover(x,y,MU_TOOLTIP_DELAY * 2);
	CHECK(find_text("Shows help like this") == NULL,"no help while hover help is off");
	mainui_set_gui_hover_help(TRUE);
	hover(x,y,MU_TOOLTIP_DELAY + 2);
	CHECK(find_text("Shows help like this") != NULL,"help returns when turned back on");

	guicore_quit();
	puts("PASS: hover help replaces inline explanations, waits, wraps, stays on screen, hides and turns off");
	return 0;
}
