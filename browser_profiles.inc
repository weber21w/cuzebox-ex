/* Browser-only config isolation, selected by the cartridge release identity. */
static boole main_web_radio_profile = FALSE;

#include <emscripten.h>
/* A browser connection is provisioned after the listener clicks Connect.
 * Restart the loaded Radio application, without entering the SD bootloader. */
EMSCRIPTEN_KEEPALIVE int main_web_restart_radio(void)
{
 if (!main_web_radio_profile){ return 0; }
 cu_avr_autofuse(FALSE);
 cu_spir_reset(0U);
 main_avr_reset();
 main_netplay_runtime_reset();
 main_t5_cc = cu_avr_getcycle();
 audio_reset();
 textgui_reset();
 main_ispause = FALSE;
 main_isadvfr = FALSE;
 return 1;
}

static boole main_web_select_rom_profile(uint8 const* rom, auint size)
{
 static const char identity[] = "UZROMID1UZRADIO1";
 boole radio = FALSE;
 app_config_t next;
 const char* next_path;
 FILE* existing;
 for (auint i = 0U; i + sizeof(identity) - 1U <= size; ++i){
  if (memcmp(rom + i, identity, sizeof(identity) - 1U) == 0){ radio = TRUE; break; }
 }
 if (radio == main_web_radio_profile){ return TRUE; }
 main_cfg_capture_runtime();
 if (!appcfg_save(&main_cfg, main_cfgfile)){ return FALSE; }
 next_path = radio ? "/user/radio.cfg" : "/user/config.cfg";
 existing = fopen(next_path, "rb");
 if (existing){
  fclose(existing);
  if (!appcfg_load_or_create(&next, next_path)){ return FALSE; }
 }else{
  next = main_cfg;
  if (radio){ next.render_path = 2U; } /* Classic 2X */
  if (!appcfg_save(&next, next_path)){ return FALSE; }
 }
 main_cfgfile = next_path;
 main_web_radio_profile = radio;
 main_cfg = next;
 main_cfg_apply_runtime();
 main_cfg_dirty = FALSE;
 return TRUE;
}
