#include <SDL2/SDL.h>
#include "mui_data.h"
#include "mui_integration.h"
#include "../guicore.h"
#include "../cu_avr.h"
#include "../cu_spir.h"
//could we just use this??
//extern static void textgui_putchar(auint x, auint y, auint chr, textgui_rs_t const* rs)
/////^^^^^^^^^^^^^^^^^^^^^^^^^^^

extern SDL_Surface*  guicore_surface;
uint32 *rdst;
auint rptc;
//extern uint8           access_mem[4096U];

const char button_map[256] = {
  [ SDL_BUTTON_LEFT   & 0xff ] =  MU_MOUSE_LEFT,
  [ SDL_BUTTON_RIGHT  & 0xff ] =  MU_MOUSE_RIGHT,
  [ SDL_BUTTON_MIDDLE & 0xff ] =  MU_MOUSE_MIDDLE,
};

const char key_map[256] = {
  [ SDLK_LSHIFT       & 0xff ] = MU_KEY_SHIFT,
  [ SDLK_RSHIFT       & 0xff ] = MU_KEY_SHIFT,
  [ SDLK_LCTRL        & 0xff ] = MU_KEY_CTRL,
  [ SDLK_RCTRL        & 0xff ] = MU_KEY_CTRL,
  [ SDLK_LALT         & 0xff ] = MU_KEY_ALT,
  [ SDLK_RALT         & 0xff ] = MU_KEY_ALT,
  [ SDLK_RETURN       & 0xff ] = MU_KEY_RETURN,
  [ SDLK_BACKSPACE    & 0xff ] = MU_KEY_BACKSPACE,
};

static float   tex_buf[MUI_BUF_SIZE *  8];
static float  vert_buf[MUI_BUF_SIZE *  8];
static unsigned char color_buf[MUI_BUF_SIZE * 16];
static unsigned int  index_buf[MUI_BUF_SIZE *  6];

//static int width  = 620;
//static int height = 456;
//static int buf_idx;

mu_Context *muictx;
int mui_menus_active;


////uint32* pix; /* Target pixel buffer */
////auint ptc; /* Pixel buffer pitch */
////uint32 const* pal; /* Palette to use for graphics render */
mu_Container *main_win;

void mui_flush(void) {
 // if (buf_idx == 0) { return; }
/*
  glViewport(0, 0, width, height);
  glMatrixMode(GL_PROJECTION);
  glPushMatrix();
  glLoadIdentity();
  glOrtho(0.0f, width, height, 0.0f, -1.0f, +1.0f);
  glMatrixMode(GL_MODELVIEW);
  glPushMatrix();
  glLoadIdentity();

  glTexCoordPointer(2, GL_FLOAT, 0, tex_buf);
  glVertexPointer(2, GL_FLOAT, 0, vert_buf);
  glColorPointer(4, GL_UNSIGNED_BYTE, 0, color_buf);
  glDrawElements(GL_TRIANGLES, buf_idx * 6, GL_UNSIGNED_INT, index_buf);

  glMatrixMode(GL_MODELVIEW);
  glPopMatrix();
  glMatrixMode(GL_PROJECTION);
  glPopMatrix();
*/
//  buf_idx = 0;
}

#define TEXT_COLOR ((0x2U << 6) + (0x4U << 3) + 0x4U)

static void mui_push_quad(mu_Rect dst, mu_Rect src, mu_Color color) {

  auint dp = (dst.y * rptc) + (dst.x * 1U);//2U);
  auint sp = (src.y * ATLAS_WIDTH) + (src.x);
  uint32 tc;
  for(int y=0;y<src.h;y++) {
   for(int x=0;x<src.w;x++) {
	if(dp+x < 0 || dp+x >= (rptc*452))
		continue;
tc = atlas_texture[sp+x];
uint32 pc = ((color.r&tc)<<16)|((color.g&tc)<<8)|((color.b&tc)<<0);
     rdst[dp+x] = pc;
   }
   dp += rptc;
   sp += ATLAS_WIDTH;
  }



/*  if (buf_idx == MUI_BUF_SIZE) { mui_flush(); }

  int texvert_idx = buf_idx *  8;
  int   color_idx = buf_idx * 16;
  int element_idx = buf_idx *  4;
  int   index_idx = buf_idx *  6;
  buf_idx++;

  //update texture buffer
  float x = src.x / (float) ATLAS_WIDTH;
  float y = src.y / (float) ATLAS_HEIGHT;
  float w = src.w / (float) ATLAS_WIDTH;
  float h = src.h / (float) ATLAS_HEIGHT;
  tex_buf[texvert_idx + 0] = x;
  tex_buf[texvert_idx + 1] = y;
  tex_buf[texvert_idx + 2] = x + w;
  tex_buf[texvert_idx + 3] = y;
  tex_buf[texvert_idx + 4] = x;
  tex_buf[texvert_idx + 5] = y + h;
  tex_buf[texvert_idx + 6] = x + w;
  tex_buf[texvert_idx + 7] = y + h;

  //update vertex buffer
  vert_buf[texvert_idx + 0] = dst.x;
  vert_buf[texvert_idx + 1] = dst.y;
  vert_buf[texvert_idx + 2] = dst.x + dst.w;
  vert_buf[texvert_idx + 3] = dst.y;
  vert_buf[texvert_idx + 4] = dst.x;
  vert_buf[texvert_idx + 5] = dst.y + dst.h;
  vert_buf[texvert_idx + 6] = dst.x + dst.w;
  vert_buf[texvert_idx + 7] = dst.y + dst.h;

  //update color buffer
  memcpy(color_buf + color_idx +  0, &color, 4);
  memcpy(color_buf + color_idx +  4, &color, 4);
  memcpy(color_buf + color_idx +  8, &color, 4);
  memcpy(color_buf + color_idx + 12, &color, 4);

  //update index buffer
  index_buf[index_idx + 0] = element_idx + 0;
  index_buf[index_idx + 1] = element_idx + 1;
  index_buf[index_idx + 2] = element_idx + 2;
  index_buf[index_idx + 3] = element_idx + 2;
  index_buf[index_idx + 4] = element_idx + 3;
  index_buf[index_idx + 5] = element_idx + 1;
*/
}


void mui_draw_rect(mu_Rect rect, mu_Color color) {

  auint dp = (rect.y * rptc) + rect.x;//(rect.x * 2U);
  //auint sp = (68 * ATLAS_WIDTH) + 125;//ATLAS_WHITE first pixel
  uint32 tc = 255;//pal[((atlas_texture[sp] & 0x80U) >> 7) * TEXT_COLOR];
  for(int y=0;y<rect.h;y++) {
   for(int x=0;x<rect.w;x++) {
	if(dp+x < 0 || dp+x >= (rptc*452))
		continue;
uint32 pc = (color.r<<16)|(color.g<<8)|(color.b<<0);
    rdst[dp+x] = pc;
   }
   dp += rptc;
  }

}


void mui_draw_text(const char *text, mu_Vec2 pos, mu_Color color) {
 mu_Rect dst = { pos.x, pos.y, 0, 0 };
  for (const char *p = text; *p; p++) {
    if ((*p & 0xc0) == 0x80) { continue; }
    int chr = mu_min((unsigned char) *p, 127);
    mu_Rect src = atlas[ATLAS_FONT + chr];
    dst.w = src.w;
    dst.h = src.h;
    mui_push_quad(dst, src, color);
    dst.x += dst.w;
  }
}


void mui_draw_icon(int id, mu_Rect rect, mu_Color color) {
  mu_Rect src = atlas[id];
  int x = rect.x + (rect.w - src.w) / 2;
  int y = rect.y + (rect.h - src.h) / 2;
  mui_push_quad(mu_rect(x, y, src.w, src.h), src, color);
}


int mui_get_text_width(const char *text, int len) {
  int res = 0;
  for (const char *p = text; *p && len--; p++) {
    if ((*p & 0xc0) == 0x80) { continue; }
    int chr = mu_min((unsigned char) *p, 127);
    res += atlas[ATLAS_FONT + chr].w;
  }
  return res;
}


int mui_get_text_height(void) {
  return 18;
}


void mui_set_clip_rect(mu_Rect rect) {
  mui_flush();
  //glScissor(rect.x, height - (rect.y + rect.h), rect.w, rect.h);
}




















static  char logbuf[64000];
static   int logbuf_updated = 0;
static float bg[3] = { 90, 95, 100 };


static void write_log(const char *text) {
  if (logbuf[0]) { strcat(logbuf, "\n"); }
  strcat(logbuf, text);
  logbuf_updated = 1;
}


static void test_window(mu_Context *ctx) {

  if (mu_begin_window(ctx, "Demo Window", mu_rect(40, 40, 300, 450))) {

    mu_Container *win = mu_get_current_container(ctx);
    win->rect.w = mu_max(win->rect.w, 240);
    win->rect.h = mu_max(win->rect.h, 300);

    //window info
    if (mu_header(ctx, "Window Info")) {
      mu_Container *win = mu_get_current_container(ctx);


      char buf[64];
      mu_layout_row(ctx, 2, (int[]) { 54, -1 }, 0);
      mu_label(ctx,"Position:");
      sprintf(buf, "%d, %d", win->rect.x, win->rect.y); mu_label(ctx, buf);
      mu_label(ctx, "Size:");
      sprintf(buf, "%d, %d", win->rect.w, win->rect.h); mu_label(ctx, buf);
    }

    //labels + buttons
    if (mu_header_ex(ctx, "Test Buttons", MU_OPT_EXPANDED)) {
      mu_layout_row(ctx, 3, (int[]) { 86, -110, -1 }, 0);
      mu_label(ctx, "Test buttons 1:");
      if (mu_button(ctx, "Button 1")) { write_log("Pressed button 1"); }
      if (mu_button(ctx, "Button 2")) { write_log("Pressed button 2"); }
      mu_label(ctx, "Test buttons 2:");
      if (mu_button(ctx, "Button 3")) { write_log("Pressed button 3"); }
      if (mu_button(ctx, "Popup")) { mu_open_popup(ctx, "Test Popup"); }
      if (mu_begin_popup(ctx, "Test Popup")) {
        mu_button(ctx, "Hello");
        mu_button(ctx, "World");
        mu_end_popup(ctx);
      }
    }

    //tree
    if (mu_header_ex(ctx, "Tree and Text", MU_OPT_EXPANDED)) {
      mu_layout_row(ctx, 2, (int[]) { 140, -1 }, 0);
      mu_layout_begin_column(ctx);
      if (mu_begin_treenode(ctx, "Test 1")) {
        if (mu_begin_treenode(ctx, "Test 1a")) {
          mu_label(ctx, "Hello");
          mu_label(ctx, "world");
          mu_end_treenode(ctx);
        }
        if (mu_begin_treenode(ctx, "Test 1b")) {
          if (mu_button(ctx, "Button 1")) { write_log("Pressed button 1"); }
          if (mu_button(ctx, "Button 2")) { write_log("Pressed button 2"); }
          mu_end_treenode(ctx);
        }
        mu_end_treenode(ctx);
      }
      if (mu_begin_treenode(ctx, "Test 2")) {
        mu_layout_row(ctx, 2, (int[]) { 54, 54 }, 0);
        if (mu_button(ctx, "Button 3")) { write_log("Pressed button 3"); }
        if (mu_button(ctx, "Button 4")) { write_log("Pressed button 4"); }
        if (mu_button(ctx, "Button 5")) { write_log("Pressed button 5"); }
        if (mu_button(ctx, "Button 6")) { write_log("Pressed button 6"); }
        mu_end_treenode(ctx);
      }
      if (mu_begin_treenode(ctx, "Test 3")) {
        static int checks[3] = { 1, 0, 1 };
        mu_checkbox(ctx, "Checkbox 1", &checks[0]);
        mu_checkbox(ctx, "Checkbox 2", &checks[1]);
        mu_checkbox(ctx, "Checkbox 3", &checks[2]);
        mu_end_treenode(ctx);
      }
      mu_layout_end_column(ctx);

      mu_layout_begin_column(ctx);
      mu_layout_row(ctx, 1, (int[]) { -1 }, 0);
      mu_text(ctx, "Lorem ipsum dolor sit amet, consectetur adipiscing "
        "elit. Maecenas lacinia, sem eu lacinia molestie, mi risus faucibus "
        "ipsum, eu varius magna felis a nulla.");
      mu_layout_end_column(ctx);
    }

    //background color sliders
    if (mu_header_ex(ctx, "Background Color", MU_OPT_EXPANDED)) {
      mu_layout_row(ctx, 2, (int[]) { -78, -1 }, 74);
      //sliders
      mu_layout_begin_column(ctx);
      mu_layout_row(ctx, 2, (int[]) { 46, -1 }, 0);
      mu_label(ctx, "Red:");   mu_slider(ctx, &bg[0], 0, 255);
      mu_label(ctx, "Green:"); mu_slider(ctx, &bg[1], 0, 255);
      mu_label(ctx, "Blue:");  mu_slider(ctx, &bg[2], 0, 255);
      mu_layout_end_column(ctx);
      //color preview
      mu_Rect r = mu_layout_next(ctx);
      mu_draw_rect(ctx, r, mu_color(bg[0], bg[1], bg[2], 255));
      char buf[32];
      sprintf(buf, "#%02X%02X%02X", (int) bg[0], (int) bg[1], (int) bg[2]);
      mu_draw_control_text(ctx, buf, r, MU_COLOR_TEXT, MU_OPT_ALIGNCENTER);
    }

    mu_end_window(ctx);
  }
}



static void debug_window(mu_Context *ctx) {
cu_state_cpu_t* cpu = cu_avr_get_state();
cu_state_spir_t* spir = cu_spir_get_state();

  if (mu_begin_window(ctx, "Debug ", mu_rect(40, 40, 300, 450))) {

    mu_Container *win = mu_get_current_container(ctx);
main_win = win;//keep a handle so we can reopen it if needed
    win->rect.w = mu_max(win->rect.w, 240);
    win->rect.h = mu_max(win->rect.h, 200);
      if(win->rect.x < 20)
 	win->rect.x = 20;
      if(win->rect.x+win->rect.w > 599)
        win->rect.x = 599-win->rect.w;
      if(win->rect.y < 20)
 	win->rect.y = 20;
      if(win->rect.y+win->rect.h > 455)
        win->rect.y = 455-win->rect.h;

    //window info
    if (mu_header_ex(ctx, "CPU", 0)) {
      mu_Container *win = mu_get_current_container(ctx);

    }

    if (mu_header_ex(ctx, "RAM", 0)) {
      mu_Container *win = mu_get_current_container(ctx);

      char buf[256];
int rstart = 0;
int rwidth = 16;
int rheight = 4096/16;
	
	uint8_t *roff = cpu->sram+rstart;
      mu_layout_row(ctx, 1, (int[]) { 54, -1 }, 0);

	for(int y=0;y<rheight;y++){
uint8 *boff = buf;
      sprintf(boff, "%04X: ", roff-cpu->sram);
	boff += 6;
		for(int x=0;x<rwidth;x++){
			sprintf(boff, "%02X ", (unsigned char)(roff[0]&0xFF));
			boff += 3;
			roff++;
		}
	 mu_label(ctx, buf);//sprintf(boff, "\n");
	}

    }

    if (mu_header_ex(ctx, "SPI RAM", 0)) {
      mu_Container *win = mu_get_current_container(ctx);

      char buf[256];
int rstart = 0;
int rwidth = 16;
int rheight = (128*1024)/16;
	
	uint8_t *roff = spir->ram+rstart;
      mu_layout_row(ctx, 1, (int[]) { 54, -1 }, 0);

	for(int y=0;y<rheight;y++){
uint8 *boff = buf;
      sprintf(boff, "%04X: ", roff-spir->ram);
	boff += 6;
		for(int x=0;x<rwidth;x++){
			sprintf(boff, "%02X ", (unsigned char)(roff[0]&0xFF));
			boff += 3;
			roff++;
		}
	 mu_label(ctx, buf);//sprintf(boff, "\n");
	}

    }


    //labels + buttons
    if (mu_header_ex(ctx, "Test Buttons", MU_OPT_EXPANDED)) {
      mu_layout_row(ctx, 3, (int[]) { 86, -110, -1 }, 0);
      mu_label(ctx, "Test buttons 1:");
      if (mu_button(ctx, "Button 1")) { write_log("Pressed button 1"); }
      if (mu_button(ctx, "Button 2")) { write_log("Pressed button 2"); }
      mu_label(ctx, "Test buttons 2:");
      if (mu_button(ctx, "Button 3")) { write_log("Pressed button 3"); }
      if (mu_button(ctx, "Popup")) { mu_open_popup(ctx, "Test Popup"); }
      if (mu_begin_popup(ctx, "Test Popup")) {
        mu_button(ctx, "Hello");
        mu_button(ctx, "World");
        mu_end_popup(ctx);
      }
    }

    //tree
    if (mu_header_ex(ctx, "Tree and Text", MU_OPT_EXPANDED)) {
      mu_layout_row(ctx, 2, (int[]) { 140, -1 }, 0);
      mu_layout_begin_column(ctx);
      if (mu_begin_treenode(ctx, "Test 1")) {
        if (mu_begin_treenode(ctx, "Test 1a")) {
          mu_label(ctx, "Hello");
          mu_label(ctx, "world");
          mu_end_treenode(ctx);
        }
        if (mu_begin_treenode(ctx, "Test 1b")) {
          if (mu_button(ctx, "Button 1")) { write_log("Pressed button 1"); }
          if (mu_button(ctx, "Button 2")) { write_log("Pressed button 2"); }
          mu_end_treenode(ctx);
        }
        mu_end_treenode(ctx);
      }
      if (mu_begin_treenode(ctx, "Test 2")) {
        mu_layout_row(ctx, 2, (int[]) { 54, 54 }, 0);
        if (mu_button(ctx, "Button 3")) { write_log("Pressed button 3"); }
        if (mu_button(ctx, "Button 4")) { write_log("Pressed button 4"); }
        if (mu_button(ctx, "Button 5")) { write_log("Pressed button 5"); }
        if (mu_button(ctx, "Button 6")) { write_log("Pressed button 6"); }
        mu_end_treenode(ctx);
      }
      if (mu_begin_treenode(ctx, "Test 3")) {
        static int checks[3] = { 1, 0, 1 };
        mu_checkbox(ctx, "Checkbox 1", &checks[0]);
        mu_checkbox(ctx, "Checkbox 2", &checks[1]);
        mu_checkbox(ctx, "Checkbox 3", &checks[2]);
        mu_end_treenode(ctx);
      }
      mu_layout_end_column(ctx);

      mu_layout_begin_column(ctx);
      mu_layout_row(ctx, 1, (int[]) { -1 }, 0);
      mu_text(ctx, "Lorem ipsum dolor sit amet, consectetur adipiscing "
        "elit. Maecenas lacinia, sem eu lacinia molestie, mi risus faucibus "
        "ipsum, eu varius magna felis a nulla.");
      mu_layout_end_column(ctx);
    }

    //background color sliders
    if (mu_header_ex(ctx, "Background Color", MU_OPT_EXPANDED)) {
      mu_layout_row(ctx, 2, (int[]) { -78, -1 }, 74);
      //sliders
      mu_layout_begin_column(ctx);
      mu_layout_row(ctx, 2, (int[]) { 46, -1 }, 0);
      mu_label(ctx, "Red:");   mu_slider(ctx, &bg[0], 0, 255);
      mu_label(ctx, "Green:"); mu_slider(ctx, &bg[1], 0, 255);
      mu_label(ctx, "Blue:");  mu_slider(ctx, &bg[2], 0, 255);
      mu_layout_end_column(ctx);
      //color preview
      mu_Rect r = mu_layout_next(ctx);
      mu_draw_rect(ctx, r, mu_color(bg[0], bg[1], bg[2], 255));
      char buf[32];
      sprintf(buf, "#%02X%02X%02X", (int) bg[0], (int) bg[1], (int) bg[2]);
      mu_draw_control_text(ctx, buf, r, MU_COLOR_TEXT, MU_OPT_ALIGNCENTER);
    }

    mu_end_window(ctx);
  }
}


static void log_window(mu_Context *ctx) {
  if (mu_begin_window(ctx, "Log Window", mu_rect(50, 100, 300, 200))) {
    //output text panel
    mu_layout_row(ctx, 1, (int[]) { -1 }, -25);
    mu_begin_panel(ctx, "Log Output");
    mu_Container *panel = mu_get_current_container(ctx);
    mu_layout_row(ctx, 1, (int[]) { -1 }, -1);
    mu_text(ctx, logbuf);
    mu_end_panel(ctx);
    if (logbuf_updated) {
      panel->scroll.y = panel->content_size.y;
      logbuf_updated = 0;
    }

    //input textbox + submit button
    static char buf[128];
    int submitted = 0;
    mu_layout_row(ctx, 2, (int[]) { -70, -1 }, 0);
    if (mu_textbox(ctx, buf, sizeof(buf)) & MU_RES_SUBMIT) {
      mu_set_focus(ctx, ctx->last_id);
      submitted = 1;
    }
    if (mu_button(ctx, "Submit")) { submitted = 1; }
    if (submitted) {
      write_log(buf);
      buf[0] = '\0';
    }

    mu_end_window(ctx);
  }
}


static int uint8_slider(mu_Context *ctx, unsigned char *value, int low, int high) {
  static float tmp;
  mu_push_id(ctx, &value, sizeof(value));
  tmp = *value;
  int res = mu_slider_ex(ctx, &tmp, low, high, 0, "%.0f", MU_OPT_ALIGNCENTER);
  *value = tmp;
  mu_pop_id(ctx);
  return res;
}


static void style_window(mu_Context *ctx) {
  static struct { const char *label; int idx; } colors[] = {
    { "text:",         MU_COLOR_TEXT        },
    { "border:",       MU_COLOR_BORDER      },
    { "windowbg:",     MU_COLOR_WINDOWBG    },
    { "titlebg:",      MU_COLOR_TITLEBG     },
    { "titletext:",    MU_COLOR_TITLETEXT   },
    { "panelbg:",      MU_COLOR_PANELBG     },
    { "button:",       MU_COLOR_BUTTON      },
    { "buttonhover:",  MU_COLOR_BUTTONHOVER },
    { "buttonfocus:",  MU_COLOR_BUTTONFOCUS },
    { "base:",         MU_COLOR_BASE        },
    { "basehover:",    MU_COLOR_BASEHOVER   },
    { "basefocus:",    MU_COLOR_BASEFOCUS   },
    { "scrollbase:",   MU_COLOR_SCROLLBASE  },
    { "scrollthumb:",  MU_COLOR_SCROLLTHUMB },
    { NULL }
  };

  if (mu_begin_window(ctx, "Style Editor", mu_rect(300, 250, 300, 240))) {
    int sw = mu_get_current_container(ctx)->body.w * 0.14;
    mu_layout_row(ctx, 6, (int[]) { 80, sw, sw, sw, sw, -1 }, 0);
    for (int i = 0; colors[i].label; i++) {
      mu_label(ctx, colors[i].label);
      uint8_slider(ctx, &ctx->style->colors[i].r, 0, 255);
      uint8_slider(ctx, &ctx->style->colors[i].g, 0, 255);
      uint8_slider(ctx, &ctx->style->colors[i].b, 0, 255);
      uint8_slider(ctx, &ctx->style->colors[i].a, 0, 255);
      mu_draw_rect(ctx, mu_layout_next(ctx), ctx->style->colors[i]);
    }
    mu_end_window(ctx);
  }
}


void mui_process_frame(mu_Context *ctx) {
  if(ctx == NULL)
   return;
  mu_begin(ctx);
//style_window(ctx);
//  test_window(ctx);
//log_window(ctx);
debug_window(ctx);
  mu_end(ctx);
}



int text_width(mu_Font font, const char *text, int len) {
  if (len == -1) { len = strlen(text); }
  return mui_get_text_width(text, len);
}

int text_height(mu_Font font) {
  return 18;//mui_get_text_height();
}


int mui_init(void) {
  muictx = malloc(sizeof(mu_Context));
  if(muictx == NULL)
    return 0;
  mu_init(muictx);
  muictx->text_width = text_width;
  muictx->text_height = text_height;
//  pix = guicore_getpixbuf();
//  ptc = guicore_getpitch();
//  pal = guicore_getpalette();
  return 1;
}

int mui_sendevent(SDL_Event const* ev){
  if (!mui_menus_active) { /* not enabled, see if user clicked the enable "button" */
   if (ev->type != SDL_MOUSEBUTTONUP)
    return 0;
   if (ev->button.x < 172 || ev->button.x > 290 || ev->button.y > 10)
    return 0;
   mui_menus_active = MUI_MENU_MAIN;
//main_win->open = 1;
   return 1;
  }

  switch (ev->type) {
    case SDL_MOUSEMOTION:
      mu_input_mousemove(muictx, ev->motion.x, ev->motion.y);
      return 1;
      break;

    case SDL_MOUSEWHEEL:
      mu_input_scroll(muictx, 0, ev->wheel.y * -30);
      return 1;
      break;

    case SDL_TEXTINPUT:
      mu_input_text(muictx, ev->text.text);
      return 1;
      break;

    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP: {
      int b = button_map[ev->button.button & 0xff];
      if (b && ev->type == SDL_MOUSEBUTTONDOWN) { mu_input_mousedown(muictx, ev->button.x, ev->button.y, b); }
      if (b && ev->type ==   SDL_MOUSEBUTTONUP) { mu_input_mouseup(muictx, ev->button.x, ev->button.y, b);   }
      return 1;
      break;
    }

    case SDL_KEYDOWN:
    case SDL_KEYUP: {
      int c = key_map[ev->key.keysym.sym & 0xff];
      if (c && ev->type == SDL_KEYDOWN) { mu_input_keydown(muictx, c); }
      if (c && ev->type ==   SDL_KEYUP) { mu_input_keyup(muictx, c);   }
      return 1;
      break;
    }
  }

  return 0; /* signal this was not a GUI event(which we eat here), so it can be passed to controller emulation(USB joypad, etc) */
}

void mui_render(uint32* dest, auint dpitch) {
rdst = dest;
rptc = dpitch;
//for(int i=0;i<2000;i++)
//dest[i+800] = 0xFF;
//return;
  if (!mui_menus_active)
   return;
  //pix = guicore_getpixbuf();
  //ptc = guicore_getpitch();
  //pal = guicore_getpalette();
  auint sp, dp;
  uint32 tc;
  mui_process_frame(muictx);
  mui_flush();
  mu_Command *cmd = NULL;
  while (mu_next_command(muictx, &cmd)) {

    switch (cmd->type) {
      case MU_COMMAND_TEXT: mui_draw_text(cmd->text.str, cmd->text.pos, cmd->text.color); break;
      case MU_COMMAND_RECT: mui_draw_rect(cmd->rect.rect, cmd->rect.color); break;
      case MU_COMMAND_ICON: mui_draw_icon(cmd->icon.id, cmd->icon.rect, cmd->icon.color); break;
      case MU_COMMAND_CLIP: mui_set_clip_rect(cmd->clip.rect); break;
    }
  }
  mui_flush();
}