#ifndef MAINUI_H
#define MAINUI_H

#define MAINUI_ESP_SOFTAP_MODE_HINT    0U
#define MAINUI_ESP_SOFTAP_MODE_DISABLE 1U
#define MAINUI_ESP_SOFTAP_MODE_ENABLE  2U

#define MAINUI_MIC_MODE_HINT    0U
#define MAINUI_MIC_MODE_DISABLE 1U
#define MAINUI_MIC_MODE_ENABLE  2U

#include "types.h"
#include "shortcuts.h"
#include "cheats.h"
#include "renderpath.h"
#include "cu_spisd.h"

#define MAINUI_RECENT_ROMS 10U


typedef struct{
	auint pc;
	auint cycle;
	auint sp;
	auint row_pulse;
	uint8 sreg;
	uint8 regs[32];
} mainui_debug_cpu_t;

typedef struct{
	auint file_index;
	auint line;
	auint column;
	auint word_addr;
	auint end_word_addr;
} mainui_debug_source_t;

typedef struct{
	boole	active;
	boole	predicted_any;
	boole	stalled;
	boole	resim_applied;
	auint	frame;
	auint	local_player;
	auint	remote_player;
	uint32	local_player_mask;
	uint32	remote_player_mask;
	auint	rollback_window;
	auint	input_delay;
	auint	resim_from_frame;
	auint	resim_to_frame;
} mainui_netplay_runtime_t;

#define MAINUI_DBG_MEM_SRAM    0U
#define MAINUI_DBG_MEM_SPIRAM  1U
#define MAINUI_DBG_MEM_EEPROM  2U
#define MAINUI_DBG_MEM_FLASH   3U

#define MAINUI_DBG_SYMBOL_PROG  0U
#define MAINUI_DBG_SYMBOL_DATA  1U

#define MAINUI_DBG_WATCH_REGION_SRAM  0U
#define MAINUI_DBG_WATCH_REGION_IO    1U
#define MAINUI_DBG_WATCH_READ         0x01U
#define MAINUI_DBG_WATCH_WRITE        0x02U
#define MAINUI_DBG_WATCH_SLOTS        8U
#define MAINUI_DBG_VALUE_WATCHES      8U

boole mainui_get_display_gameonly(void);
boole mainui_get_display_fullscreen(void);
boole mainui_get_system_messages(void);
auint mainui_get_log_verbosity(void);
boole mainui_get_gui_gamepad_enable(void);
auint mainui_get_gui_gamepad_speed_pct(void);
boole mainui_get_gui_pause_while_open(void);
boole mainui_get_gui_hover_help(void);
boole mainui_get_gui_virtual_keyboard(void);
boole mainui_get_frame_rate_limiter(void);
auint mainui_get_emulation_speed_pct(void);
auint mainui_get_effective_emulation_speed_pct(void);
void mainui_set_emulation_speed_pct(auint percent);
boole mainui_get_frame_merge(void);
boole mainui_get_area_weighted(void);
auint mainui_get_area_weighted_mode(void);
void mainui_set_area_weighted(boole enabled);
void mainui_set_area_weighted_mode(auint mode);
auint mainui_get_interlace_mode(void);
auint mainui_get_interlace_presentation(void);
void mainui_set_interlace_mode(auint mode);
void mainui_set_interlace_presentation(auint mode);
boole mainui_get_tv_sync_pll(void);
auint mainui_get_tv_sync_recovery(void);
auint mainui_get_tv_sync_strength(void);
boole mainui_get_input_kbuzem(void);
boole mainui_get_input_player2alloc(void);
boole mainui_get_audio_freqscale(void);
boole mainui_get_audio_s16(void);
auint mainui_get_audio_output_rate(void);
auint mainui_get_audio_latency(void);
auint mainui_get_audio_resampler(void);
boole mainui_get_audio_dcblock(void);
auint mainui_get_audio_lowpass(void);
auint mainui_get_audio_lowpass_quality(void);
auint mainui_get_audio_monitor_mode(void);
auint mainui_get_audio_monitor_width(void);
auint mainui_get_audio_reverb(void);
auint mainui_get_audio_master_volume(void);
auint mainui_get_audio_freq_hz(void);
auint mainui_get_audio_source_freq_hz(void);
auint mainui_get_audio_output_format(void);
auint mainui_get_audio_output_channels(void);
auint mainui_get_audio_output_samples(void);
boole mainui_get_mouse_enable(void);
auint mainui_get_mouse_scale(void);
boole mainui_get_mouse_hide_cursor(void);
boole mainui_get_mouse_trap_cursor(void);
auint mainui_get_render_path(void);
auint mainui_get_filter_pre_mode(void);
auint mainui_get_filter_scale_mode(void);
auint mainui_get_filter_crt_mode(void);
auint mainui_get_spiram_pages_mode(void);
boole mainui_get_sd_allow_new_files(void);
boole mainui_get_sd_subfolders(void);
auint mainui_get_sd_timing_preset(void);
void mainui_get_sd_timing_model(cu_spisd_model_t* out);
auint mainui_get_esp_softap_mode(void);
auint mainui_get_mic_mode(void);
boole mainui_get_mic_rom_hint(void);
boole mainui_get_mic_effective_attached(void);
boole mainui_get_mic_muted(void);
boole mainui_mic_ask_take(char* rom_name, auint rom_name_size, char* dev_name, auint dev_name_size, boole* out_has_network, boole* out_can_remember);
void  mainui_mic_consent_decide(boole allow, boole always_allow);
boole mainui_mic_is_rom_always_allowed(void);
auint mainui_mic_get_always_allowed_count(void);
void  mainui_mic_revoke_current_rom_allow(void);
void  mainui_mic_clear_all_always_allowed(void);
auint mainui_get_serial_route(void);
auint mainui_get_serial_route_selection(void);
boole mainui_serial_profile_save(void);
boole mainui_serial_profile_clear(void);
boole mainui_serial_profile_active(void);
auint mainui_get_serial_esp_model(void);
auint mainui_get_esp_at_firmware_profile(void);
auint mainui_get_uart_profile(void);
char const* mainui_get_host_serial_device_name(void);
char const* mainui_get_host_midi_port_name(void);
auint mainui_get_virtual_midi_mode(void);
char const* mainui_get_virtual_midi_port_name(void);
char const* mainui_get_tcp_serial_host(void);
auint mainui_get_tcp_serial_port(void);
boole mainui_get_tcp_serial_auto_reconnect(void);
auint mainui_get_tcp_serial_mode(void);
auint mainui_get_tcp_serial_state(void);
sint32 mainui_get_tcp_serial_last_error(void);
boole mainui_get_host_midi_supported(void);
boole mainui_get_virtual_midi_supported(void);
void mainui_refresh_host_midi_ports(void);
auint mainui_get_host_midi_port_count(void);
char const* mainui_get_host_midi_port_name_at(auint idx);
char const* mainui_get_host_midi_port_label_at(auint idx);
char const* mainui_get_rom_path(void);
char const* mainui_get_rom_browse_path(void);
char const* mainui_get_screenshot_path(void);
boole mainui_get_screenshot_include_gui(void);
boole mainui_get_screenshot_bypass_filters(void);
auint mainui_get_screenshot_x_width(void);
auint mainui_get_screenshot_y_scale(void);
auint mainui_get_screenshot_sampling(void);
boole mainui_set_screenshot_scale(auint x_width,auint y_scale,auint sampling);
boole mainui_screenshot_settings(char const* args,char* json,auint capacity);
void mainui_screenshot_metadata(char* json,auint capacity,auint width,auint height,boole legacy,boole gui);
void mainui_set_screenshot_bypass_filters(boole enable);
void mainui_set_screenshot_include_gui(boole enable);
boole mainui_save_screenshot_gui(uint32 const* pixels, auint pitch, auint width, auint height, char* out_path, auint out_size);
char const* mainui_get_save_path(void);
char const* mainui_get_controllerdb_path(void);
boole mainui_get_resident_bootloader_enable(void);
auint mainui_get_resident_bootloader_version(void);
boole mainui_get_api_server_enable(void);
void mainui_set_api_server_enable(boole enable);
boole mainui_get_fast_flash(void);
char const* mainui_get_resident_bootloader_file(void);
char const* mainui_get_remote_roms_host(void);
char const* mainui_get_gui_theme_name(void);
char const* mainui_get_gui_theme_file(void);
char const* mainui_get_current_rom_name(void);
char const* mainui_get_current_rom_author(void);
auint mainui_get_current_rom_year(void);
boole mainui_get_current_rom_is_uze(void);
uint32 mainui_get_current_rom_crc32(void);
uint32 mainui_get_input_topology_hash(void);
boole mainui_get_input_trace_enabled(void);
void mainui_set_input_trace_enabled(boole enable);
void mainui_clear_input_trace(void);
auint mainui_get_input_trace_line_count(void);
auint mainui_get_input_trace_capacity(void);
void mainui_format_input_trace_line(auint idx, char* out, auint out_size);
uint8 const* mainui_get_current_rom_icon(void);
uint32 mainui_get_frame_counter(void);
char const* mainui_get_loaded_rom_path(void);
boole mainui_get_recent_rom_path(auint idx, char* out, auint out_size);
boole mainui_load_recent_rom(auint idx);
void mainui_clear_recent_roms(void);
boole mainui_get_recent_roms_frozen(void);
void mainui_set_recent_roms_frozen(boole frozen);
void mainui_reset_rom(void);
/* Reset the emulated hardware without reloading the on-disk ROM image. */
void mainui_reset_mcu(boole application_first);
void mainui_request_quit(void);
boole mainui_get_video_dump_active(void);
char const* mainui_get_video_dump_file(void);
char const* mainui_get_video_dump_active_file(void);
char const* mainui_get_video_dump_status(void);
boole mainui_get_video_dump_autoinc(void);
boole mainui_get_video_dump_reset_first(void);
boole mainui_get_video_dump_omit_messages(void);
void mainui_set_video_dump_active(boole active);
void mainui_set_video_dump_file(char const* name);
void mainui_set_video_dump_autoinc(boole enable);
void mainui_set_video_dump_reset_first(boole enable);
void mainui_set_video_dump_omit_messages(boole enable);
boole mainui_get_input_capture_active(void);
boole mainui_input_movie_restore(unsigned slot, boole seek, uint64_t frame);
void mainui_set_input_capture_active(boole active);
char const* mainui_get_input_capture_file(void);
char const* mainui_get_input_capture_status(void);
boole mainui_get_input_replaying(void);
boole mainui_get_input_movie_compact(void);
void mainui_set_input_movie_compact(boole compact);
boole mainui_start_input_record(char const* file, boole reset_first);
boole mainui_start_input_replay(char const* file, boole reset_first, boole record_video);

boole mainui_save_screenshot_auto(char* out_path, auint out_size);
boole mainui_save_screenshot_file(char const* path);
/* Capture the current CUzeboxEX display as a complete 24-bit BMP in memory.
** The caller owns *out_data and must free() it. */
boole mainui_capture_screenshot_bmp(uint8** out_data, auint* out_size, auint* out_width, auint* out_height);
/* 624 x 225 BMP of the game picture alone (no HUD, messages or filters),
** from the latest completed field. Used by FRAMEBUFFER_CAPTURE. */
boole mainui_capture_framebuffer_bmp(uint8** out_data, auint* out_size, auint* out_width, auint* out_height);
/* Default game-only PNG, using the saved bypass-filters policy. Caller frees. */
boole mainui_capture_screenshot_png(uint8** out_data, auint* out_size, auint* out_width, auint* out_height);
void mainui_get_netplay_runtime(mainui_netplay_runtime_t* out);
auint mainui_get_netplay_rollback_window(void);
void mainui_set_netplay_rollback_window(auint frames);
auint mainui_get_netplay_input_delay(void);
void mainui_set_netplay_input_delay(auint frames);

boole mainui_get_config_dirty(void);

auint mainui_get_cheat_count(void);
boole mainui_get_cheat_entry(auint idx, cheat_entry_t* out);
char const* mainui_get_cheat_path(void);
boole mainui_get_cheat_dirty(void);
boole mainui_get_cheats_enabled(void);
boole mainui_get_cheats_autoloadsave(void);

void mainui_set_display_gameonly(boole enable);
void mainui_set_display_fullscreen(boole enable);
void mainui_set_system_messages(boole enable);
void mainui_set_log_verbosity(auint level);
void mainui_set_gui_gamepad_enable(boole enable);
void mainui_set_gui_gamepad_speed_pct(auint percent);
void mainui_set_gui_pause_while_open(boole enable);
void mainui_set_gui_hover_help(boole enable);
void mainui_set_gui_virtual_keyboard(boole enable);
void mainui_set_frame_rate_limiter(boole enable);
void mainui_set_frame_merge(boole enable);
void mainui_set_tv_sync_pll(boole enable);
void mainui_set_tv_sync_recovery(auint percent);
void mainui_set_tv_sync_strength(auint percent);
void mainui_set_input_kbuzem(boole enable);
void mainui_set_input_player2alloc(boole enable);
void mainui_set_audio_freqscale(boole enable);
void mainui_set_audio_s16(boole enable);
void mainui_set_audio_output_rate(auint mode);
void mainui_set_audio_latency(auint mode);
void mainui_set_audio_resampler(auint mode);
void mainui_set_audio_dcblock(boole enable);
void mainui_set_audio_lowpass(auint mode);
void mainui_set_audio_lowpass_quality(auint mode);
void mainui_set_audio_monitor_mode(auint mode);
void mainui_set_audio_monitor_width(auint percent);
void mainui_set_audio_reverb(auint mode);
void mainui_set_audio_master_volume(auint percent);
void mainui_set_mouse_enable(boole enable);
void mainui_set_mouse_scale(auint scale);
void mainui_set_mouse_hide_cursor(boole enable);
void mainui_set_mouse_trap_cursor(boole enable);
void mainui_set_render_path(auint mode);
void mainui_set_filter_pre_mode(auint mode);
void mainui_set_filter_scale_mode(auint mode);
void mainui_set_filter_crt_mode(auint mode);
void mainui_set_spiram_pages_mode(auint mode);
void mainui_set_sd_allow_new_files(boole enable);
/* TRUE once, when a game's new SD file was refused and the player should be
** asked whether to allow new files; name gets the file's card path. */
boole mainui_sd_ask_take(char* name, auint name_size);
boole mainui_get_check_for_updates(void);
void mainui_set_check_for_updates(boole enable);
/* Match replays (.cmr): netplay matches saved to replays/, played back. */
boole mainui_get_save_match_replays(void);
void mainui_set_save_match_replays(boole enable);
boole mainui_match_replay_play(char const* path);
/* TRUE while a replay plays or a live match is being watched. */
boole mainui_match_replay_active(void);
/* The last result (0x87 hint) of the netplay match being played: 1 = player 1
** won, 2 = player 2, 3 = draw, 0 = none yet. */
auint mainui_match_result(auint *frame);
void  mainui_match_result_hint(auint result); /* as the game's hint, for testing */
void mainui_match_replay_stop(void);
/* Watching a lobby match live (its host streams it through the lobby server). */
boole mainui_match_spectate(char const* lobby_server, char const* room_code);
#define MAINUI_SPECTATE_NONE        0
#define MAINUI_SPECTATE_CONNECTING  1
#define MAINUI_SPECTATE_WAITING     2
#define MAINUI_SPECTATE_CATCHING_UP 3
#define MAINUI_SPECTATE_WATCHING    4
int mainui_match_spectate_state(void);
char const* mainui_match_spectate_code(void);
/* Lets others watch the public lobby matches this emulator hosts. */
boole mainui_get_allow_spectators(void);
void mainui_set_allow_spectators(boole enable);
char const* mainui_match_replay_status(void);
void mainui_match_replay_progress(auint* frame, auint* frames);
char const* mainui_match_replay_dir(void); /* made if missing */
void mainui_set_sd_subfolders(boole enable);
void mainui_set_sd_timing_preset(auint preset);
void mainui_set_sd_timing_custom(cu_spisd_model_t const* model);
void mainui_reset_sd_card(void);
void mainui_set_esp_softap_mode(auint mode);
void mainui_set_mic_mode(auint mode);
void mainui_set_mic_muted(boole muted);
void mainui_set_serial_route(auint route);
void mainui_set_serial_esp_model(auint model);
void mainui_set_esp_at_firmware_profile(auint profile);
const char *mainui_get_config_path(void);
const char *mainui_apply_esp_identity(auint slot, const char *cert, const char *key, const char *ca);
void mainui_set_uart_profile(auint profile);
void mainui_set_host_serial_device_name(char const* name);
void mainui_set_host_midi_port_name(char const* name);
void mainui_set_virtual_midi_mode(auint mode);
void mainui_set_virtual_midi_port_name(char const* name);
void mainui_set_tcp_serial_host(char const* host);
void mainui_set_tcp_serial_port(auint port);
void mainui_set_tcp_serial_auto_reconnect(boole enable);
void mainui_set_tcp_serial_mode(auint mode);
void mainui_set_rom_path(char const* path);
void mainui_set_screenshot_path(char const* path);
void mainui_set_save_path(char const* path);
void mainui_set_controllerdb_path(char const* path);
boole mainui_reload_controllerdb_now(void);
void mainui_set_resident_bootloader_enable(boole enable);
void mainui_set_resident_bootloader_version(auint version);
void mainui_set_fast_flash(boole enable);
void mainui_set_resident_bootloader_file(char const* path);
void mainui_set_remote_roms_host(char const* host);
void mainui_set_gui_theme_file(char const* path);
void mainui_apply_gui_theme_preset(char const* name);
boole mainui_load_gui_theme_file(char const* path);
boole mainui_save_gui_theme_file(char const* path);
boole mainui_load_rom_file(char const* path);

void mainui_system_message(char const* fmt, ...);
boole mainui_open_web_tool(char const* section);
boole mainui_open_url(char const* url);

boole mainui_add_cheat_entry(auint* out_idx);
boole mainui_set_cheat_entry(auint idx, cheat_entry_t const* in);
void  mainui_remove_cheat_entry(auint idx);
void  mainui_clear_cheats(void);
void  mainui_cheats_save_now(void);
void  mainui_cheats_reload_now(void);
void  mainui_set_cheats_enabled(boole enable);
void  mainui_set_cheats_autoloadsave(boole enable);

void mainui_config_save_now(void);
void mainui_config_reload_now(void);
void mainui_config_defaults_now(void);
void mainui_touch_gui_config(void);
void mainui_touch_config(void);
/* Settings pages, numbered as the GUI's: 0 VIDEO, 1 INPUT, 2 DEVICES, 3 AUDIO,
** 4 PATHS, 5 GUI. Settings are named by their label there. */
boole mainui_config_label_changed(auint page, char const* label);
boole mainui_config_page_changed(auint page);
void  mainui_config_page_reset(auint page);
void mainui_get_shortcuts(shortcut_binding_t out[SHORTCUT_COUNT]);
boole mainui_set_shortcuts(shortcut_binding_t const bindings[SHORTCUT_COUNT]);
boole mainui_multitap_select_slot(auint port, auint slot);
boole mainui_multitap_probe_next_read(auint port);


boole mainui_debug_is_paused(void);
void mainui_debug_set_paused(boole paused);
void mainui_debug_step_frame(void);
void mainui_debug_step_instruction(void);
boole mainui_debug_step_over(void);
boole mainui_debug_step_source(auint mode, auint instruction_limit);
boole mainui_debug_step_out(void);
boole mainui_debug_run_to_word(auint word_addr);
boole mainui_debug_get_run_target(auint* out_word_addr);
char const* mainui_debug_get_run_control_status(void);
void mainui_debug_get_cpu(mainui_debug_cpu_t* out);
auint mainui_debug_get_sram_byte(auint addr);
auint mainui_debug_get_io_byte(auint addr);
auint mainui_debug_get_prog_word(auint word_addr);
boole mainui_debug_get_disasm(auint word_addr, char* out, auint out_size, auint* out_words);
char const* mainui_debug_get_symbols_file(void);
char const* mainui_debug_get_symbols_status(void);
auint mainui_debug_get_symbol_count(void);
void mainui_debug_set_symbols_file(char const* path);
boole mainui_debug_load_symbols_file(char const* path);
void mainui_debug_clear_symbols(void);
auint mainui_debug_get_mem_region_size(auint region);
auint mainui_debug_get_mem_region_byte(auint region, auint addr);
void mainui_debug_set_reg_byte(auint reg, auint value);
void mainui_debug_set_sram_byte(auint addr, auint value);
void mainui_debug_set_io_byte(auint addr, auint value);
void mainui_debug_set_mem_region_byte(auint region, auint addr, auint value);
boole mainui_debug_get_breakpoint(auint word_addr);
void mainui_debug_set_breakpoint(auint word_addr, boole enable);
void mainui_debug_clear_breakpoints(void);
boole mainui_debug_next_breakpoint(auint start_word_addr, auint* out_word_addr);
boole mainui_debug_get_last_break_hit(auint* out_word_addr);
void mainui_debug_clear_last_break_hit(void);
void mainui_debug_watchpoint_set(auint slot, boole enable, auint region, auint flags, auint start_addr, auint end_addr);
boole mainui_debug_watchpoint_get(auint slot, boole* out_enable, auint* out_region, auint* out_flags, auint* out_start_addr, auint* out_end_addr);
boole mainui_debug_watchpoint_next(auint start_slot, auint* out_slot);
void mainui_debug_clear_watchpoints(void);
boole mainui_debug_get_last_watch_hit(auint* out_slot, auint* out_region, auint* out_flags, auint* out_addr, auint* out_value, auint* out_pc);
char const* mainui_debug_get_data_label(auint addr);
boole mainui_debug_find_symbol(char const* name, auint* out_kind, auint* out_addr);
char const* mainui_debug_get_source_status(void);
auint mainui_debug_get_source_file_count(void);
auint mainui_debug_get_source_row_count(void);
char const* mainui_debug_get_source_file(auint index);
boole mainui_debug_source_lookup(auint word_addr, mainui_debug_source_t* out);
boole mainui_debug_source_resolve_line(auint file_index, auint line, mainui_debug_source_t* out);
char const* mainui_input_profile_get_dir(void);
char const* mainui_input_profile_get_status(void);
void mainui_input_profile_mark_dirty(void);
boole mainui_input_profile_save_now(void);
boole mainui_input_profile_reload(void);

char const* mainui_debug_get_profile_dir(void);
char const* mainui_debug_get_profile_status(void);
void mainui_debug_profile_mark_dirty(void);
boole mainui_debug_profile_save_now(void);
boole mainui_debug_profile_reload(void);
boole mainui_debug_profile_ensure_loaded(void);

#endif
