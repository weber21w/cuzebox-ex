/* SNES mouse and PS/2 keyboard devices as a ROM sees them on the controller
 * port wires, dropdown popups extending past their window, SD card options. */
#define SDL_MAIN_HANDLED
#undef main
#define main device_input_emulator_main
#include "../../main.c"
#undef main
#include "../../microui/mui_integration.c"

#define CHECK(c, msg) do { if (!(c)) { fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); return 1; } } while (0)

static uint32 canvas[640U * 560U];
static unsigned line = 8U;

/* One PORTA write, returns PINA as the AVR core computes it */
static unsigned wire(unsigned next)
{
 unsigned r = cu_hap_process(line, next);
 r |= cu_ctr_process(line, next);
 r |= cu_kbd_process(line, next);
 line = next;
 return r;
}

/* Kernel style controller read: idle clock is high, data is sampled while low */
static uint32 read_pad(unsigned port)
{
 uint32 v = 0U; unsigned i;
 wire(8U); wire(12U); wire(8U);
 for (i = 0U; i < 32U; i++){
  if (!(wire(0U) & (1U << port))){ v |= (uint32)1U << i; }
  wire(8U);
 }
 return v;
}

static unsigned kbd_byte(unsigned port, unsigned cmd)
{
 unsigned i, r = 0U;
 for (i = 0U; i < 8U; i++){
  unsigned l = (cmd & (0x80U >> i)) ? 4U : 0U;
  wire(8U | l);
  r = (r << 1) | ((wire(l) >> port) & 1U);
  wire(l | 0x10U); wire(l); /* Unrelated SPI RAM select */
  wire(8U | l);
 }
 return r;
}
static void kbd_start(void){ wire(0U); wire(4U); wire(0U); wire(8U); }

/* Full session: read keys until there are none, then end it */
static unsigned kbd_session(unsigned port, unsigned char* out, unsigned cap)
{
 unsigned n = 0U, c;
 kbd_start();
 while ((c = kbd_byte(port, KBD_SEND_KEY)) != 0U && n < cap){ out[n++] = (unsigned char)c; }
 (void)kbd_byte(port, KBD_SEND_END);
 wire(8U);
 return n;
}

static void key(int sym, int down)
{
 SDL_Event e = {0};
 e.type = down ? SDL_KEYDOWN : SDL_KEYUP; e.key.keysym.sym = sym;
 ginput_sendevent(&e);
 cu_kbd_frame_boundary();
}
static void motion(int dx, int dy, unsigned state)
{
 SDL_Event e = {0};
 e.type = SDL_MOUSEMOTION; e.motion.xrel = dx; e.motion.yrel = dy; e.motion.state = state;
 ginput_sendevent(&e);
}

static int test_mouse_reports(void)
{
 uint32 v;
 (void)read_pad(0U);
 v = read_pad(0U);
 CHECK((v & 0x8000U) && !(v & 0x7FFFU), "idle mouse has its signature and no buttons");
 CHECK(!(v & 0xFEFE0000U), "idle mouse does not move");
 motion(5, -3, 0U);
 v = read_pad(0U);
 /* Bits arrive sign first, then magnitude from its highest bit: Y, then X */
 CHECK(((v >> 16) & 0xFFU) == (1U | 0x40U | 0x80U), "up 3");
 CHECK(((v >> 24) & 0xFFU) == (0x20U | 0x80U), "right 5");
 motion(0, 0, SDL_BUTTON_LMASK);
 CHECK((read_pad(0U) & 0xFFFFU) == 0x8200U, "left button");
 motion(0, 0, SDL_BUTTON_RMASK);
 CHECK((read_pad(0U) & 0xFFFFU) == 0x8100U, "right button");
 motion(0, 0, 0U);
 return 0;
}

static int test_mouse(void)
{
 int i;
 uint32 v;
 cu_ctr_reset();
 mui_input_layout_apply_mode(0U, 1U);
 CHECK(test_mouse_reports() == 0, "virtual mouse");
 cu_ctr_reset();
 cu_mouse_set_enabled(1U); cu_mouse_set_scale(0U);
 CHECK(test_mouse_reports() == 0, "legacy mouse on P1");
 /* Sensitivity must neither drift nor drop slow motion */
 cu_mouse_set_scale(2U);
 for (i = 0; i < 8; i++){ motion(1, 0, 0U); motion(0, -1, 0U); }
 v = read_pad(0U);
 CHECK(((v >> 24) & 0xFFU) == 0x40U && ((v >> 16) & 0xFFU) == (1U | 0x40U), "scaled motion is symmetric");
 cu_mouse_set_enabled(0U); cu_mouse_set_scale(0U);
 return 0;
}


/* Kernel SetMouseSensitivity: latch high, one clock pulse, latch low. */
static void speed_pulse(void){ wire(12U); wire(4U); wire(12U); wire(8U); }

/* Sign-and-magnitude byte as read_pad assembles it: sign in bit 0, then the
 * magnitude from its highest bit. Returns the signed value. */
static int decode_axis(unsigned b)
{
 int mag = 0; unsigned k;
 for (k = 1U; k < 8U; k++){ if (b & (1U << k)){ mag |= 1 << (7U - k); } }
 return (b & 1U) ? -mag : mag;
}

static int test_mouse_speed_reports(void)
{
 static const int expect5[3] = { 5, 10, 20 };  /* x=5 at low, medium, high */
 uint32 v;
 unsigned speed, i;
 cu_mouse_set_model(CU_MOUSE_MODEL_HYPERKIN);
 (void)read_pad(0U);
 speed_pulse();
 v = read_pad(0U);
 CHECK(((v >> 10) & 3U) == 0U, "Hyperkin mouse ignores speed cycling");
 motion(5, 0, 0U);
 CHECK(decode_axis((read_pad(0U) >> 24) & 0xFFU) == 5, "Hyperkin motion stays linear");
 cu_mouse_set_model(CU_MOUSE_MODEL_NINTENDO);
 for (speed = 1U; speed <= 3U; speed++){
  speed_pulse();
  v = read_pad(0U);
  CHECK(((v >> 10) & 3U) == (speed % 3U), "Nintendo mouse steps low, medium, high, low");
  CHECK((v & 0x8000U) != 0U, "speed bits keep the mouse signature");
  motion(5, 0, 0U);
  CHECK(decode_axis((read_pad(0U) >> 24) & 0xFFU) == expect5[speed % 3U], "speed remaps motion");
  motion(0, -3, 0U);
  CHECK(decode_axis((read_pad(0U) >> 16) & 0xFFU) == ((speed % 3U == 0U) ? -3 : (speed % 3U == 1U) ? -3 : -9), "remap keeps the direction");
 }
 /* Kernel sends 31 pulses per attempt, a net step of one. */
 for (i = 0U; i < 31U; i++){ speed_pulse(); }
 CHECK(((read_pad(0U) >> 10) & 3U) == 1U, "31 pulses step the speed once");
 speed_pulse();
 motion(40, 0, 0U);
 CHECK(decode_axis((read_pad(0U) >> 24) & 0xFFU) == 28, "high speed clamps large motion");
 cu_mouse_set_model(CU_MOUSE_MODEL_HYPERKIN);
 CHECK(((read_pad(0U) >> 10) & 3U) == 0U, "switching to Hyperkin reports low speed");
 motion(5, 0, 0U);
 CHECK(decode_axis((read_pad(0U) >> 24) & 0xFFU) == 5, "switching to Hyperkin restores linear motion");
 motion(0, 0, 0U);
 return 0;
}

static int test_mouse_speed(void)
{
 cu_ctr_reset();
 mui_input_layout_apply_mode(0U, 1U);
 CHECK(test_mouse_speed_reports() == 0, "virtual mouse speed");
 cu_ctr_reset();
 cu_mouse_set_enabled(1U); cu_mouse_set_scale(0U);
 CHECK(test_mouse_speed_reports() == 0, "legacy mouse speed");
 cu_mouse_set_model(CU_MOUSE_MODEL_NINTENDO);
 cu_mouse_set_speed(0U);
 speed_pulse();
 CHECK(cu_mouse_get_speed() == 1U, "legacy speed advanced");
 cu_ctr_reset();
 CHECK(cu_mouse_get_speed() == 0U, "reset returns the mouse to low speed");
 cu_mouse_set_model(CU_MOUSE_MODEL_HYPERKIN);
 cu_mouse_set_enabled(0U);
 return 0;
}

static int expect_keys(unsigned port, char const* what, unsigned char const* want, unsigned count)
{
 unsigned char got[64];
 unsigned n = kbd_session(port, got, sizeof(got));
 if (n != count || memcmp(got, want, count) != 0){
  unsigned i;
  fprintf(stderr, "%s: got", what); for (i = 0U; i < n; i++){ fprintf(stderr, " %02X", got[i]); } fputc('\n', stderr);
  return 1;
 }
 return 0;
}
#define KEYS(what, ...) do { unsigned char w[] = { __VA_ARGS__ }; CHECK(expect_keys(port, what, w, sizeof(w)) == 0, what); } while (0)

static int test_keyboard(unsigned port, boole vdev)
{
 static const struct { int sym; unsigned char ext, code; } keys[] = {
  {SDLK_ESCAPE,0,0x76},{SDLK_F1,0,0x05},{SDLK_F2,0,0x06},{SDLK_F3,0,0x04},{SDLK_F4,0,0x0C},{SDLK_F5,0,0x03},
  {SDLK_F6,0,0x0B},{SDLK_F7,0,0x83},{SDLK_F8,0,0x0A},{SDLK_F9,0,0x01},{SDLK_F10,0,0x09},{SDLK_F11,0,0x78},
  {SDLK_F12,0,0x07},{SDLK_CAPSLOCK,0,0x58},{SDLK_RCTRL,1,0x14},{SDLK_RALT,1,0x11},{SDLK_LGUI,1,0x1F},
  {SDLK_RGUI,1,0x27},{SDLK_APPLICATION,1,0x2F},{SDLK_KP_DIVIDE,1,0x4A},{SDLK_KP_ENTER,1,0x5A},
  {SDLK_HOME,1,0x6C},{SDLK_LEFT,1,0x6B},{SDLK_UP,1,0x75},{SDLK_a,0,0x1C}};
 unsigned i;
 unsigned char none[1];
 cu_ctr_reset(); cu_kbd_set_enabled(0U); cu_kbd_bypassed = 0U;
 if (vdev){ mui_input_layout_apply_mode(port, 3U); }
 (void)read_pad(port);
 CHECK((read_pad(port) & 0xFFFFU) == 0U, "keyboard not yet in use holds no buttons");
 CHECK(!cu_kbd_capture_active(), "controller reads do not capture the keyboard");
 CHECK(kbd_session(port, none, 1U) == 0U, "no keys yet");
 CHECK(cu_kbd_capture_active(), "polling captures the keyboard");
 for (i = 0U; i < sizeof(keys) / sizeof(keys[0]); i++){
  key(keys[i].sym, 1);
  key(keys[i].sym, 0);
  if (keys[i].ext){ KEYS("extended key", 0xE0, keys[i].code, 0xE0, 0xF0, keys[i].code); }
  else { KEYS("key", keys[i].code, 0xF0, keys[i].code); }
 }
 key(SDLK_AC_BACK, 1); key(SDLK_AC_BACK, 0); key(SDLK_b, 1);
 KEYS("unknown key leaves no stray bytes", 0x32);
 kbd_start();
 (void)kbd_byte(port, KBD_SEND_DEVICE_ID);
 CHECK(kbd_byte(port, KBD_SEND_END) == 0xCCU, "device ID");
 wire(8U);
 key(SDLK_LCTRL, 1); key(SDLK_F1, 1);
 CHECK(!cu_kbd_capture_active(), "left ctrl + F1 releases the keyboard");
 (void)kbd_session(port, none, 1U);
 CHECK(!cu_kbd_capture_active(), "and it stays released");
 cu_kbd_bypassed = 0U; cu_kbd_held_lctrl = 0U;
 (void)kbd_session(port, none, 1U);
 CHECK(cu_kbd_capture_active(), "captured again");
 if (vdev){
  mui_input_layout_apply_mode(port, 0U); cu_kbd_frame_boundary(); wire(8U);
  CHECK(!cu_kbd_capture_active(), "unplugging releases the keyboard");
 }
 cu_kbd_set_enabled(0U);
 return 0;
}

static void draw(unsigned h){ memset(canvas, 0, sizeof(canvas)); mui_render_overlay(canvas, 640U, 640U, h); }
static int find_text(char const* text, int* x, int* y)
{
 mu_Command* cmd = NULL;
 while (mu_next_command(mui_state.ctx, &cmd)){
  if (cmd->type == MU_COMMAND_TEXT && !strcmp(cmd->text.str, text)){ *x = cmd->text.pos.x; *y = cmd->text.pos.y; return 1; }
 }
 return 0;
}
static void click(int x, int y, unsigned h)
{
 mui_state.mouse_x = x; mui_state.mouse_y = y;
 mu_input_mousemove(mui_state.ctx, x, y); draw(h); draw(h);
 /* As mui_handle_event() does for a press */
 if (!mui_point_in_any_ui(x, y)){ mui_close_all_windows(); mui_refresh_visibility(); return; }
 mu_input_mousedown(mui_state.ctx, x, y, MU_MOUSE_LEFT); draw(h);
 mu_input_mouseup(mui_state.ctx, x, y, MU_MOUSE_LEFT); draw(h);
}
static mu_Container* top_container(void)
{
 mu_Container* best = NULL; int i;
 for (i = 0; i < mui_state.ctx->root_list.idx; i++){
  mu_Container* c = mui_state.ctx->root_list.items[i];
  if (c->open && (!best || c->zindex > best->zindex)){ best = c; }
 }
 return best;
}

static int test_popup(unsigned h, int all_visible)
{
 mu_Container *win, *pop; int x, y;
 mui_open_config_page(mui_state.ctx, 2); mui_refresh_visibility();
 draw(h); draw(h); draw(h);
 win = mui_find_container(mui_state.ctx, "DEVICES");
 CHECK(win && win->open, "devices window opens");
 CHECK(find_text("SPI RAM", &x, &y), "SPI RAM setting");
 /* Short canvases have to scroll the window to get at it */
 if (y > win->body.y + win->body.h - 40){ win->scroll.y += y - (win->body.y + win->body.h / 2); draw(h); draw(h); (void)find_text("SPI RAM", &x, &y); }
 click(x + 132 + 200, y + 6, h); draw(h); draw(h);
 pop = top_container();
 CHECK(pop && pop != win && pop->rect.w > 200, "SPI RAM dropdown opens");
 CHECK(pop->rect.x + pop->rect.w > win->rect.x + win->rect.w, "fixture: dropdown extends past the window");
 CHECK(pop->rect.x >= 0 && pop->rect.y >= 0 && pop->rect.x + pop->rect.w <= 640 && pop->rect.y + pop->rect.h <= (int)h, "dropdown is on the canvas");
 if (all_visible){
  CHECK(find_text("128 PAGES (8M)", &x, &y) && y < pop->rect.y + pop->rect.h - 8, "all sizes are visible");
  click(pop->rect.x + pop->rect.w - 20, y + 4, h);
  CHECK(win->open && mainui_get_spiram_pages_mode() == 9U, "last size can be selected");
 }else{
  x = pop->rect.x + pop->rect.w - mui_state.ctx->style->padding - mui_state.ctx->style->scrollbar_size / 2;
  click(x, pop->rect.y + pop->rect.h / 2, h);
  CHECK(pop->open && win->open, "clicking the scrollbar keeps the dropdown open");
 }
 CHECK(!mui_point_in_any_ui(632, (int)h - 2) || !all_visible, "outside is still outside");
 mui_close_all_windows(); mui_refresh_visibility();
 draw(h);
 return 0;
}

static int test_sd_subfolders(void)
{
 app_config_t loaded;
 CHECK(main_mkdirs("sd-fixture/inner"), "SD fixture");
 filesys_setpath("sd-fixture/", NULL, 0U);
 mainui_set_sd_subfolders(FALSE);
 cu_vfat_reset();
 CHECK(cu_vfat_subfolders_hidden(), "subfolders are left off the card");
 CHECK(appcfg_save(&main_cfg, "sd-test.cfg") && appcfg_load_or_create(&loaded, "sd-test.cfg") && !loaded.sd_subfolders, "option persists");
 mainui_set_sd_allow_new_files(TRUE);
 CHECK(!cu_vfat_subfolders_hidden(), "allowing new files brings them back at once");
 cu_vfat_reset();
 CHECK(!cu_vfat_subfolders_hidden(), "and keeps them");
 mainui_set_sd_allow_new_files(FALSE);
 cu_vfat_reset();
 CHECK(cu_vfat_subfolders_hidden(), "the option applies again");
 mainui_set_sd_subfolders(TRUE);
 return 0;
}

int main(void)
{
 appcfg_defaults(&main_cfg); main_headless = TRUE;
 SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
 CHECK(guicore_init(GUICORE_HEADLESS, "Device input test"), "offscreen canvas");
 cu_avr_reset(); cu_spir_set_size(2U);
 CHECK(test_mouse() == 0, "mouse");
 CHECK(test_mouse_speed() == 0, "mouse speed cycling");
 CHECK(test_keyboard(1U, FALSE) == 0, "legacy P2 keyboard");
 CHECK(test_keyboard(0U, TRUE) == 0, "P1 keyboard device");
 CHECK(test_keyboard(1U, TRUE) == 0, "P2 keyboard device");
 CHECK(test_sd_subfolders() == 0, "SD subfolders");
 mui_state.ctx = calloc(1U, sizeof(*mui_state.ctx)); CHECK(mui_state.ctx, "GUI allocate");
 mu_init(mui_state.ctx);
 mui_state.ctx->text_width = mui_text_width;
 mui_state.ctx->text_height = mui_text_height;
 mui_filedialog_init(&mui_rom_dialog); mui_filedialog_init(&mui_dir_dialog);
 mui_filedialog_init(&mui_cfg_file_dialog);
 CHECK(test_popup(560U, 1) == 0, "dropdown on a full canvas");
 CHECK(test_popup(300U, 0) == 0, "dropdown on a short canvas");
 guicore_quit();
 puts("PASS: SNES mouse packets, Nintendo speed cycling and remap vs Hyperkin, PS/2 keyboard sessions on both ports, SD subfolder option, dropdown hit testing");
 return 0;
}
