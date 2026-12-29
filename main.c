/*
 *  Main
 *
 *  Copyright (C) 2016 - 2017
 *    Sandor Zsuga (Jubatian)
 *  Uzem (the base of CUzeBox) is copyright (C)
 *    David Etherton,
 *    Eric Anderton,
 *    Alec Bourque (Uze),
 *    Filipe Rinaldi,
 *    Sandor Zsuga (Jubatian),
 *    Matt Pandina (Artcfox)
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/


#include <time.h>
#include "types.h"
#include "configfile.h"
#include "diagnostics.h"
#ifdef ENABLE_DEBUGGER
#include "logical_test.h"
#endif
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#ifdef TARGET_RGB30
#include <signal.h>
#endif
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
#include <direct.h>
#define MAIN_MKDIR(path) _mkdir(path)
#else
#include <sys/stat.h>
#include <sys/types.h>
#define MAIN_MKDIR(path) mkdir(path, 0777)
#endif
#include "cu_ufile.h"
#include "cu_haptic.h"
#include "cu_mic.h"
#include "cu_hfile.h"
#include "cu_avr.h"
#ifdef TARGET_EMSCRIPTEN
#include "packaging/uzenet/bootloader_builtin.h"
#else
#include "bootloader_builtin.h"
#endif
#include "cu_avrc.h"
#include "cu_ctr.h"
#include "cu_spir.h"
#include "cu_spisd.h"
#include "cu_kbd.h"
#include "cu_mouse.h"
#include "cu_gun.h"
#include "cu_multitap.h"
#include "cu_esp.h"
#include "cu_esp_uzenet.h"
#include "midi.h"
#include "filesys.h"
#include "guicore.h"
#include "audio.h"
#include "ginput.h"
#include "frame.h"
#include "screenshot_png.h"
#include "screenshot_options.h"
#include "netplay.h"
#include "netplay_quick.h"
#include "update_check.h"
#include "update_install.h"
#include "netplay_host.h"
#include "eepdump.h"
#include "romdump.h"
#include "textgui.h"
#include "cu_sdb.h" /* Reduces to the virtual FAT16 volume without CU_VFAT2 */
#include "cu_gdb.h" /* The GDB stub: compiles away to nothing without CU_GDB */
#include "cu_gdbmon.h" /* Likewise; for "monitor speed" and the screenshots' name */
#include "configcfg.h"
#include "cu_vfat.h"
#include "runtime_paths.h"
#include "mainui.h"
#include "renderpath.h"
#include "cheats.h"
#include "savestate.h"
#include "match_replay.h"
#include "rollback.h"
#include "remote_roms.h"
#include "api_server.h"
#include "web_server.h"
#include "debug_source.h"
#include "debug_dwarf.h"
#ifdef ENABLE_VCAP
#include "avconv.h"
#endif
#ifdef ENABLE_ICAP
#include "capture.h"
#endif
#ifdef ENABLE_MICROUI
#include "microui/mui_integration.h"
#endif


/* Initial title */
static const char main_title[] = "CUzeboxEX";

#ifdef TARGET_EMSCRIPTEN
static const char* main_cfgfile = "/user/config.cfg";
#else
static const char* main_cfgfile = "config.cfg";
#endif
static boole main_cfg_explicit = FALSE;
static app_config_t main_cfg;
static boole        main_cfg_dirty = FALSE;
static boole        main_runtime_apply_pending = FALSE;
static char         main_gui_theme_name[32] = "BOOTLOADER";
static char         main_gui_theme_file[APPCFG_PATH_MAX] = "themes/bootloader.cfg";

static boole main_load_rom_file_internal(char const* path);
static char const* main_path_basename(char const* path);
static void main_copy_str(char* dst, auint cap, char const* src);
static void main_join_path(char* dst, auint cap, char const* a, char const* b);
static boole main_mkdirs(char const* path);
static auint main_resolve_spiram_banks(boole is_uze, auint hint_banks);
static void main_apply_spiram_policy(boole is_uze, auint hint_banks);
static void main_hex_hint(auint command, auint value);
static uint8 main_hex_video;
static auint main_hex_spiram;
static boole main_hex_spiram_set;
static boole main_hex_esp8266;
static boole main_hex_esp8266_ap;
static boole main_hex_uzelink;
static auint main_hex_sd_timing;
static void main_mic_apply_policy(void);
static void main_mic_reset_for_rom(void);
static void main_mic_consent_requested(void);
static uint32 main_mic_current_rom_crc(void);
static boole main_mic_crc_is_allowed(uint32 crc);
static void main_mic_crc_add_allowed(uint32 crc);
static void main_mic_crc_remove_allowed(uint32 crc);

static void main_apply_rom_peripheral_policy(boole is_uze, cu_ufile_header_t const* ufhead);
static void main_seed_builtin_bootloader(uint8* crom);
static boole main_try_external_bootloader_override(uint8* crom);
static boole main_resident_bootloader_boot_priority(uint8 const* crom);
static void main_cfg_capture_virtual_runtime(void);
static void main_shortcut_reset(void);
static void main_cfg_apply_virtual_runtime(void);
static void main_gui_pause_tick(void);
static boole mainui_input_profile_save_current(void);
static void main_serial_profile_load(void);
static boole mainui_input_profile_load_current(void);
static void main_system_message(char const* fmt, ...);
/* A message the player must see: shown at verbosity Errors too, as on handhelds. */
static void main_system_alert(char const* fmt, ...);
static void main_system_error(char const* fmt, ...);
static boole main_cheat_entry_equal(cheat_entry_t const* a, cheat_entry_t const* b);
static char const* main_cheat_entry_title(cheat_entry_t const* ent, char* buf, auint size);
static char const* main_watchpoint_region_name(auint region);
static char const* main_watchpoint_mode_name(auint flags);
static auint main_watchpoint_digits(auint region);

/* Exit request */
static boole main_exit = FALSE;

/* 60Hz main loop timing to coarsely maintain 60Hz output */
static auint main_tdrift = 0U;

/* Previous millisecond tick */
static auint main_ptick;

/* 1/3 counter to get the 16.6667ms average frame time */
static auint main_tfrac = 0U;

/* Frame counter for frame dropping and limiting */
static auint main_frc = 0U;

/* Frame dropping tendency; if nonzero, it drops frames */
static auint main_fdrop = 0U;

/* 500 millisecond counter to generate FPS info */
static auint main_t500 = 0U;

/* Current frame counter during the 500ms tick */
static auint main_t5_frc = 0U;

/* Previous frame count for the 500ms tick */
static auint main_t5_frp = 30U;

/* Previous cycle counter value for the 500ms tick */
static auint main_t5_cc;

/* Request for discarding frame limitation */
static boole main_nolimit = FALSE;
static auint main_speed_phase = 0U;
static boole main_headless = FALSE;
#ifdef TARGET_RGB30
static volatile sig_atomic_t main_handheld_quit = 0;
static void main_handheld_signal(int signal_number)
{
 (void)signal_number;
 main_handheld_quit = 1;
}
#endif
static boole main_unthrottled = FALSE;
static auint main_cli_api_port = 0U;
/* --fuse and --spm-boot-only: this process only, never saved (-2 / -1: not given) */
static int main_cli_fuse[4] = {-2, -2, -2, -2};
static int main_cli_spm_boot_only = -1;
static int main_cli_bootloader_version = 0; /* 0=config, 5=v5, 6=v6 */
static boole main_cli_mic_p2 = FALSE;
static int   main_cli_mic_source = -1;
static char const* main_cli_mic_wav = NULL;
static char const* main_cli_mic_device = NULL;
static int   main_cli_mic_ptt = -1;

static auint main_active_bootloader_version(void)
{
	auint ver = (main_cli_bootloader_version == (int)CU_BOOTLOADER_VERSION_V5 ||
	             main_cli_bootloader_version == (int)CU_BOOTLOADER_VERSION_V6)
	                ? (auint)main_cli_bootloader_version
	                : main_cfg.resident_bootloader_version;
	return (ver == CU_BOOTLOADER_VERSION_V5) ? CU_BOOTLOADER_VERSION_V5 : CU_BOOTLOADER_VERSION_V6;
}
static boole main_acceleration_active = FALSE;
static auint main_acceleration_present_tick;
/* Window caption for the GDB stub's status (cu_gdbovl.c): the title plus the
** loaded game's file name, so several emulator windows can be told apart. */
char main_caption[160] = "CUzeBox";

/* Audio frequency scaling state */
static boole main_audio_freqscale = TRUE;

/* Request frame merging (flicker reduction) */
#ifdef FLAG_DISPLAY_FRAMEMERGE
static boole main_fmerge = TRUE;
#else
static boole main_fmerge = FALSE;
#endif

/* Previous state of EEPROM changes to save only after a write burst was completed */
static boole main_peepch = FALSE;

/* Previous state of Code ROM changes to save only after a write burst was completed */
static boole main_promch = FALSE;

/* Pause / single-frame-advance state */
static boole main_ispause = FALSE;
static boole main_isadvfr = FALSE;
static char              main_input_profile_dir[APPCFG_PATH_MAX] = "";
static char              main_input_profile_status[160] = "Input profile idle.";
static boole             main_input_profile_dirty = FALSE;

#ifdef ENABLE_DEBUGGER
static boole main_dbg_break_hit = FALSE;
static auint main_dbg_break_addr = 0U;
#define MAIN_DBG_SYMBOL_CAP 4096U
#define MAIN_DBG_SYMBOL_NAME_CAP 64U
#define MAIN_DBG_SYMBOL_KIND_PROG 0U
#define MAIN_DBG_SYMBOL_KIND_DATA 1U
typedef struct{
	uint8 kind;
	uint16 addr;
	char name[MAIN_DBG_SYMBOL_NAME_CAP];
} main_dbg_symbol_t;
static main_dbg_symbol_t main_dbg_symbols[MAIN_DBG_SYMBOL_CAP];
static auint             main_dbg_symbol_count = 0U;
static char              main_dbg_symbol_file[APPCFG_PATH_MAX] = "";
static char              main_dbg_symbol_status[128] = "No symbols loaded.";
static char              main_dbg_label_temp[MAIN_DBG_SYMBOL_NAME_CAP];
static char              main_dbg_profile_dir[APPCFG_PATH_MAX] = "";
static char              main_dbg_profile_status[160] = "Debugger profile idle.";
static boole             main_dbg_profile_dirty = FALSE;
static boole             main_dbg_profile_loaded = FALSE;
static char              main_dbg_run_status[96] = "Idle.";
static void              mainui_debug_run_status_set(char const* text);
static void              mainui_debug_nav_clear(void);
static char const*       mainui_debug_io_name(auint addr);
static void              mainui_debug_report_break(auint addr);
#endif

static char        main_cheatfile[CHEAT_PATH_MAX] = "";
static char              main_controllerdb_loaded[APPCFG_PATH_MAX] = "";
static char        main_loaded_rom_path[APPCFG_PATH_MAX] = "";

#ifdef ENABLE_VCAP
static boole main_isvcap = FALSE;

#ifdef ENABLE_VCAP
/* Frames until a stopped video dump is encoded. Encoding blocks, so a few
** frames are let through first to get the notice about it on the screen. */
#define MAIN_VCAP_FINISH_FRAMES 4U
#define MAIN_VCAP_FINISH_TEXT   "ENCODING VIDEO - PLEASE WAIT"
static auint main_vcap_finish = 0U;
#endif
#endif
static boole main_input_private_storage = FALSE;
#ifdef ENABLE_ICAP
static boole main_input_capture_active = FALSE;
static boole main_input_replay_video = FALSE;
static char const* main_input_start_error = "";
#endif

/* Current UzeRom metadata for host-side netplay ROM sync */
static cu_ufile_header_t main_rom_head;
static boole             main_rom_is_uze = FALSE;
static boole             main_rom_mouse_auto = FALSE;
static boole             main_rom_mouse_user_override = FALSE;
static boole             main_rom_mic_hint = FALSE;
static boole             main_rom_mic_default = FALSE;
static boole             main_mic_ask_pending = FALSE;
static char              main_rom_name[64] = "";
static uint32            main_frame_counter = 0U;

#define MAIN_INPUT_TRACE_CAP       512U
#define MAIN_INPUT_TRACE_LINE_CAP  320U

static boole             main_input_trace_enabled = FALSE;
static auint             main_input_trace_head = 0U;
static auint             main_input_trace_count = 0U;
static char              main_input_trace_lines[MAIN_INPUT_TRACE_CAP][MAIN_INPUT_TRACE_LINE_CAP];
static boole             main_input_trace_ctx_valid = FALSE;
static auint             main_input_trace_ctx_frame = 0U;
static char const*       main_input_trace_ctx_phase = "LIVE";
static boole             main_suppress_rom_load_system_message = FALSE;
static boole             main_suppress_watchpoint_system_messages = FALSE;
static boole             main_gui_pause_owned = FALSE;

/* Runtime netplay gameplay sync state */
static boole             main_np_session_active = FALSE;
static boole             main_np_last_predicted = FALSE;
static boole             main_np_last_stalled = FALSE;
static boole             main_np_quiet_shown = FALSE;   /* "WAITING FOR" is up */
static auint             main_np_quiet_last_s = 0U;
static boole             main_np_last_resim = FALSE;
static auint             main_np_frame = 0U;

/* Desync check: once a second both players fingerprint the machine at the
** start of a frame whose inputs are all known, and compare fingerprints. */
#define MAIN_NP_HASH_EVERY 60U
#define MAIN_NP_HASH_SLOTS 8U
typedef struct{
	boole	valid;
	boole	final;  /* Inputs before the frame are all known: the hash is the real one */
	auint	frame;
	uint32	hash;
} main_np_hash_t;
static main_np_hash_t main_np_hash_local[MAIN_NP_HASH_SLOTS];
static main_np_hash_t main_np_hash_peer[MAIN_NP_HASH_SLOTS];
static boole          main_np_desync_reported = FALSE;

/* Desync repair: the guest replaces its machine state at a frame with the
** host's and replays from there. A match tries it at most this often. */
#define MAIN_NP_REPAIR_MAX 3U
static auint          main_np_repairs = 0U;
static boole          main_np_repair_pending = FALSE;
static auint          main_np_repair_frame = 0U;
static uint8         *main_np_repair_data = NULL;
static auint          main_np_repair_size = 0U;
static auint          main_np_hash_ignore_before = 0U; /* Host: the guest's hashes before its repair */
static boole          main_np_is_host = FALSE;

/* Match replays (match_replay.h): recording the match being played, and
** playing a recorded one back. */
static void main_rec_hash(auint frame, uint32 hash);
static void main_rec_repair(auint frame, uint8 const *data, auint size);
static void main_rec_close(void);
static void main_rec_open(netplay_status_t const *st);
static void main_rec_tick(void);
static void main_res_hint(auint value);
static void main_res_begin(netplay_status_t const *st);
static void main_res_rollback(auint frame);
static void main_res_tick(void);
static auint main_np_run_frame = 0U; /* the netplay frame being emulated, for match results */
static void main_rpl_stop(char const *why);
static boole main_rpl_active(void);
static uint8 main_np_rec_start[NETPLAY_START_STATE_SIZE];  /* this match's start state */
static uint8 main_np_rec_reply[NETPLAY_START_REPLY_SIZE];  /* and its SD card files */
static boole main_np_rec_start_valid = FALSE;

static uint32 main_np_hash_bytes(uint32 h, uint8 const *p, auint n)
{
	while (n != 0U){
		h = (h ^ (*p)) * 16777619UL;
		p++;
		n--;
	}
	return h;
}

static void main_np_hash_reset(void)
{
	memset(main_np_hash_local, 0, sizeof(main_np_hash_local));
	memset(main_np_hash_peer, 0, sizeof(main_np_hash_peer));
	main_np_desync_reported = FALSE;
	main_np_repairs = 0U;
	main_np_repair_pending = FALSE;
	free(main_np_repair_data);
	main_np_repair_data = NULL;
	main_np_hash_ignore_before = 0U;
}

/* The machine's fingerprint: what players (and replays) compare. */
static uint32 main_np_state_hash(void)
{
	cu_state_cpu_t const *st = cu_avr_get_state();
	uint8 regs[8];
	uint32 h;
	h = main_np_hash_bytes(2166136261UL, st->sram, sizeof(st->sram));
	h = main_np_hash_bytes(h, st->eepr, sizeof(st->eepr));
	h = main_np_hash_bytes(h, st->iors, sizeof(st->iors));
	regs[0] = (uint8)(st->pc);    regs[1] = (uint8)(st->pc >> 8);
	regs[2] = (uint8)(st->pc >> 16); regs[3] = (uint8)(st->pc >> 24);
	regs[4] = (uint8)(st->cycle); regs[5] = (uint8)(st->cycle >> 8);
	regs[6] = (uint8)(st->cycle >> 16); regs[7] = (uint8)(st->cycle >> 24);
	return main_np_hash_bytes(h, regs, sizeof(regs));
}

/* Fingerprints the machine at the start of this frame, every second. */
static void main_np_hash_capture(auint frame)
{
	main_np_hash_t *e;

	if ((frame == 0U) || ((frame % MAIN_NP_HASH_EVERY) != 0U)){ return; }
	e = &main_np_hash_local[(frame / MAIN_NP_HASH_EVERY) % MAIN_NP_HASH_SLOTS];
	if (e->valid && e->final && (e->frame == frame)){ return; } /* Replaying known inputs */
	e->valid = TRUE;
	e->final = FALSE;
	e->frame = frame;
	e->hash = main_np_state_hash();
}

/* A rewind to this frame replays everything after it: those hashes are stale. */
static void main_np_hash_forget_from(auint frame)
{
	auint i;
	for (i = 0U; i < MAIN_NP_HASH_SLOTS; i++){
		if (main_np_hash_local[i].valid && (!main_np_hash_local[i].final) && (main_np_hash_local[i].frame >= frame)){
			main_np_hash_local[i].valid = FALSE;
		}
	}
}

static void main_np_hash_compare(auint slot)
{
	main_np_hash_t const *l = &main_np_hash_local[slot];
	main_np_hash_t *p = &main_np_hash_peer[slot];
	auint secs;

	if ((!l->valid) || (!l->final) || (!p->valid) || (l->frame != p->frame)){ return; }
	p->valid = FALSE;
	if ((l->hash == p->hash) || main_np_desync_reported || (l->frame < main_np_hash_ignore_before)){ return; }
	main_np_desync_reported = TRUE;
	secs = l->frame / 60U;
	print_info("Netplay: the players' games differ at frame %u (%08X here, %08X there)\n",
			(unsigned)l->frame, (unsigned)l->hash, (unsigned)p->hash);
	if (main_np_repairs < MAIN_NP_REPAIR_MAX){
		main_system_alert("NETPLAY OUT OF SYNC AT %u:%02u, REPAIRING", (unsigned)(secs / 60U), (unsigned)(secs % 60U));
		netplay_repair_request(); /* The guest asks; the host answers */
	}else{
		main_system_alert("NETPLAY OUT OF SYNC AT %u:%02u, RESTART THE MATCH", (unsigned)(secs / 60U), (unsigned)(secs % 60U));
	}
}

/* Sends each fingerprint once its frame's inputs are all known. */
static void main_np_hash_send_final(void)
{
	auint i;
	for (i = 0U; i < MAIN_NP_HASH_SLOTS; i++){
		main_np_hash_t *e = &main_np_hash_local[i];
		if (e->valid && (!e->final) && rollback_inputs_final_before(e->frame)){
			e->final = TRUE;
			if (main_np_is_host){ main_rec_hash(e->frame, e->hash); } /* Replays keep the host's */
			(void)netplay_send_state_hash(e->frame, e->hash);
			main_np_hash_compare(i);
		}
	}
}

/* After a repair, hashes from the old state no longer mean anything. */
static void main_np_hash_forget_all(void)
{
	memset(main_np_hash_local, 0, sizeof(main_np_hash_local));
	memset(main_np_hash_peer, 0, sizeof(main_np_hash_peer));
	main_np_desync_reported = FALSE;
}

/* Guest: the host's state is in the checkpoint for this frame. */
static void main_np_repair_done(auint frame)
{
	main_np_repairs++;
	main_np_repair_pending = FALSE;
	free(main_np_repair_data);
	main_np_repair_data = NULL;
	main_np_hash_forget_all();
	print_info("Netplay: repaired from the host's state at frame %u\n", (unsigned)frame);
	main_system_alert("NETPLAY REPAIRED");
	netplay_repair_finished(TRUE, main_np_frame);
}

static void main_np_repair_failed(void)
{
	main_np_repair_pending = FALSE;
	free(main_np_repair_data);
	main_np_repair_data = NULL;
	main_system_alert("NETPLAY REPAIR FAILED, RESTART THE MATCH");
	netplay_repair_finished(FALSE, main_np_frame);
}

boole main_netplay_repair_build(uint8 **data, auint *size, auint *frame)
{
	auint back;
	if (!main_np_session_active){ return FALSE; }
	/* The newest checkpoint whose inputs are all known on this side. */
	for (back = 0U; (back < SAVESTATE_DEFAULT_CHECKPOINTS) && (back <= main_np_frame); back++){
		auint f = main_np_frame - back;
		if (rollback_inputs_final_before(f) && savestate_checkpoint_sync_extract(f, data, size)){
			*frame = f;
			return TRUE;
		}
	}
	return FALSE;
}

auint main_netplay_repair_apply(auint frame, uint8 const *data, auint size)
{
	auint r;
	if (!main_np_session_active){ return 2U; }
	if (frame >= main_np_frame){
		/* Not played yet here: apply it when this side gets there. */
		free(main_np_repair_data);
		main_np_repair_data = (uint8*)malloc(size);
		if (main_np_repair_data == NULL){ return 2U; }
		memcpy(main_np_repair_data, data, size);
		main_np_repair_size = size;
		main_np_repair_frame = frame;
		main_np_repair_pending = TRUE;
		return 0U;
	}
	/* A correction before that frame would replay over the repaired state. */
	if (rollback_has_pending_correction() && (rollback_get_pending_correction_frame() < frame)){ return 1U; }
	r = savestate_checkpoint_sync_patch(frame, data, size);
	if (r == 1U){ return 1U; }
	if (r != 0U){ main_np_repair_failed(); return 0U; }
	main_rec_repair(frame, data, size);
	rollback_force_correction(frame);
	main_np_repair_done(frame);
	return 0U;
}

void main_netplay_repair_event(auint event, auint frame)
{
	if (event == NETPLAY_REPAIR_EVENT_DONE){
		/* Host: the guest replays from the repair; its earlier hashes were of the old state. */
		main_np_repairs++;
		main_np_hash_forget_all();
		main_np_hash_ignore_before = frame;
		main_system_alert("NETPLAY REPAIRED");
	}else if (main_np_repair_pending || (event == NETPLAY_REPAIR_EVENT_FAILED)){
		main_np_repair_pending = FALSE;
		main_system_alert("NETPLAY REPAIR FAILED, RESTART THE MATCH");
	}
}

void main_netplay_peer_state_hash(auint frame, uint32 hash)
{
	auint slot;
	if ((!main_np_session_active) || (frame == 0U) || ((frame % MAIN_NP_HASH_EVERY) != 0U)){ return; }
	slot = (frame / MAIN_NP_HASH_EVERY) % MAIN_NP_HASH_SLOTS;
	if (!main_np_is_host){ main_rec_hash(frame, hash); }
	main_np_hash_peer[slot].valid = TRUE;
	main_np_hash_peer[slot].final = TRUE;
	main_np_hash_peer[slot].frame = frame;
	main_np_hash_peer[slot].hash = hash;
	main_np_hash_compare(slot);
}

static void main_netplay_map_logical_player(auint logical_player, auint *port, auint *slot);

static void main_input_trace_pushf(char const* fmt, ...)
{
	va_list ap;
	char* dst;
	if (!main_input_trace_enabled){
		return;
	}
	dst = main_input_trace_lines[(main_input_trace_head + main_input_trace_count) % MAIN_INPUT_TRACE_CAP];
	va_start(ap, fmt);
	(void)vsnprintf(dst, MAIN_INPUT_TRACE_LINE_CAP, fmt, ap);
	va_end(ap);
	if (main_input_trace_count < MAIN_INPUT_TRACE_CAP){
		main_input_trace_count++;
	}else{
		main_input_trace_head = (main_input_trace_head + 1U) % MAIN_INPUT_TRACE_CAP;
	}
}

static void main_input_trace_log_frame_summary(auint frame, char const* phase)
{
	char line[MAIN_INPUT_TRACE_LINE_CAP];
	int pos;
	auint port;
	if (!main_input_trace_enabled){
		return;
	}
	pos = snprintf(line, sizeof(line), "F%u %s P1[S%u%s] P2[S%u%s]",
		(unsigned)frame,
		(phase != NULL) ? phase : "LIVE",
		(unsigned)(cu_multitap_get_active_slot(0U) & 0x03U),
		cu_multitap_get_probe_pending(0U) ? "/PROBE" : "",
		(unsigned)(cu_multitap_get_active_slot(1U) & 0x03U),
		cu_multitap_get_probe_pending(1U) ? "/PROBE" : "");
	for (port = 0U; port < ROLLBACK_MAX_PLAYERS; ++port){
		auint p;
		auint s;
		auint packet = 0U;
		auint bits = 16U;
		main_netplay_map_logical_player(port, &p, &s);
		(void)cu_ctr_getslot_packet_state(p, s, &packet, &bits);
		pos += snprintf(line + ((pos < (int)sizeof(line)) ? pos : (int)sizeof(line)),
			(pos < (int)sizeof(line)) ? (sizeof(line) - (size_t)pos) : 0U,
			" P%uS%u=%0*X/%u",
			(unsigned)(p + 1U),
			(unsigned)s,
			(bits > 16U) ? 8 : 4,
			(unsigned)packet,
			(unsigned)bits);
	}
	main_input_trace_pushf("%s", line);
}

static void main_input_trace_log_device_event(auint frame, rollback_device_event_t const* ev, char const* phase)
{
	char payload[64];
	char const* name = "UNKNOWN";
	auint i;
	int pos = 0;
	if ((!main_input_trace_enabled) || (ev == NULL)){
		return;
	}
	payload[0] = 0;
	for (i = 0U; (i < ev->len) && (i < ROLLBACK_DEVICE_EVENT_DATA_MAX); ++i){
		pos += snprintf(payload + ((pos < (int)sizeof(payload)) ? pos : (int)sizeof(payload)),
			(pos < (int)sizeof(payload)) ? (sizeof(payload) - (size_t)pos) : 0U,
			(i == 0U) ? "%02X" : " %02X",
			(unsigned)ev->data[i]);
	}
	switch (ev->type){
		case ROLLBACK_DEV_EVT_TAP_SELECT: name = "TAP_SELECT"; break;
		case ROLLBACK_DEV_EVT_TAP_PROBE:  name = "TAP_PROBE";  break;
		case ROLLBACK_DEV_EVT_KBD_BYTES:  name = "KBD_BYTES";  break;
		default: break;
	}
	main_input_trace_pushf("F%u %s EVT %s P%u S%u seq=%u%s%s",
		(unsigned)frame,
		(phase != NULL) ? phase : "LIVE",
		name,
		(unsigned)(ev->port + 1U),
		(unsigned)(ev->slot & 0x03U),
		(unsigned)ev->seq,
		(payload[0] != 0) ? " data=" : "",
		payload);
}

static void main_input_trace_kbd_visible_byte(auint port, uint8 value)
{
	auint frame = main_input_trace_ctx_valid ? main_input_trace_ctx_frame : (main_np_session_active ? main_np_frame : (auint)main_frame_counter);
	char const* phase = main_input_trace_ctx_valid ? main_input_trace_ctx_phase : "LIVE";
	main_input_trace_pushf("F%u %s KBD_VISIBLE P%u %02X",
		(unsigned)frame,
		phase,
		(unsigned)(port + 1U),
		(unsigned)value);
}

#ifdef ENABLE_MICROUI
static void main_cfg_capture_gui_runtime(void)
{
	mu_Style style;
	auint    i;
	main_copy_str(main_cfg.gui_theme_name, sizeof(main_cfg.gui_theme_name), main_gui_theme_name);
	main_copy_str(main_cfg.gui_theme_file, sizeof(main_cfg.gui_theme_file), main_gui_theme_file);
	if (!mui_get_style_snapshot(&style)){ return; }
	for (i = 0U; i < APPCFG_GUI_COLOR_COUNT; i++){
		main_cfg.gui_colors[i][0] = style.colors[i].r;
		main_cfg.gui_colors[i][1] = style.colors[i].g;
		main_cfg.gui_colors[i][2] = style.colors[i].b;
		main_cfg.gui_colors[i][3] = style.colors[i].a;
	}
}

static void main_cfg_apply_gui_runtime(void)
{
	mu_Style style;
	auint    i;
	if (!mui_get_style_snapshot(&style)){ return; }
	style.padding = (int)APPCFG_GUI_PADDING;
	style.spacing = (int)APPCFG_GUI_SPACING;
	style.title_height = (int)APPCFG_GUI_TITLE_HEIGHT;
	style.scrollbar_size = (int)APPCFG_GUI_SCROLLBAR_SIZE;
	style.thumb_size = (int)APPCFG_GUI_THUMB_SIZE;
	for (i = 0U; i < APPCFG_GUI_COLOR_COUNT; i++){
		style.colors[i].r = main_cfg.gui_colors[i][0];
		style.colors[i].g = main_cfg.gui_colors[i][1];
		style.colors[i].b = main_cfg.gui_colors[i][2];
		style.colors[i].a = main_cfg.gui_colors[i][3];
	}
	mui_apply_style_snapshot(&style);
}
static boole main_gui_theme_name_eq(char const* a, char const* b)
{
	if ((a == NULL) || (b == NULL)){ return FALSE; }
	while ((*a != 0) && (*b != 0)){
		char ca = *a;
		char cb = *b;
		if ((ca >= 'a') && (ca <= 'z')){ ca = (char)(ca - ('a' - 'A')); }
		if ((cb >= 'a') && (cb <= 'z')){ cb = (char)(cb - ('a' - 'A')); }
		if (ca != cb){ return FALSE; }
		a++;
		b++;
	}
	return ((*a == 0) && (*b == 0));
}

static void main_gui_theme_apply_neutral(void)
{
	main_cfg.gui_colors[0][0] = 230U; main_cfg.gui_colors[0][1] = 230U; main_cfg.gui_colors[0][2] = 230U; main_cfg.gui_colors[0][3] = 255U;
	main_cfg.gui_colors[1][0] = 25U;  main_cfg.gui_colors[1][1] = 25U;  main_cfg.gui_colors[1][2] = 25U;  main_cfg.gui_colors[1][3] = 255U;
	main_cfg.gui_colors[2][0] = 50U;  main_cfg.gui_colors[2][1] = 50U;  main_cfg.gui_colors[2][2] = 50U;  main_cfg.gui_colors[2][3] = 255U;
	main_cfg.gui_colors[3][0] = 25U;  main_cfg.gui_colors[3][1] = 25U;  main_cfg.gui_colors[3][2] = 25U;  main_cfg.gui_colors[3][3] = 255U;
	main_cfg.gui_colors[4][0] = 240U; main_cfg.gui_colors[4][1] = 240U; main_cfg.gui_colors[4][2] = 240U; main_cfg.gui_colors[4][3] = 255U;
	main_cfg.gui_colors[5][0] = 0U;   main_cfg.gui_colors[5][1] = 0U;   main_cfg.gui_colors[5][2] = 0U;   main_cfg.gui_colors[5][3] = 0U;
	main_cfg.gui_colors[6][0] = 75U;  main_cfg.gui_colors[6][1] = 75U;  main_cfg.gui_colors[6][2] = 75U;  main_cfg.gui_colors[6][3] = 255U;
	main_cfg.gui_colors[7][0] = 95U;  main_cfg.gui_colors[7][1] = 95U;  main_cfg.gui_colors[7][2] = 95U;  main_cfg.gui_colors[7][3] = 255U;
	main_cfg.gui_colors[8][0] = 115U; main_cfg.gui_colors[8][1] = 115U; main_cfg.gui_colors[8][2] = 115U; main_cfg.gui_colors[8][3] = 255U;
	main_cfg.gui_colors[9][0] = 30U;  main_cfg.gui_colors[9][1] = 30U;  main_cfg.gui_colors[9][2] = 30U;  main_cfg.gui_colors[9][3] = 255U;
	main_cfg.gui_colors[10][0] = 35U; main_cfg.gui_colors[10][1] = 35U; main_cfg.gui_colors[10][2] = 35U; main_cfg.gui_colors[10][3] = 255U;
	main_cfg.gui_colors[11][0] = 40U; main_cfg.gui_colors[11][1] = 40U; main_cfg.gui_colors[11][2] = 40U; main_cfg.gui_colors[11][3] = 255U;
	main_cfg.gui_colors[12][0] = 43U; main_cfg.gui_colors[12][1] = 43U; main_cfg.gui_colors[12][2] = 43U; main_cfg.gui_colors[12][3] = 255U;
	main_cfg.gui_colors[13][0] = 30U; main_cfg.gui_colors[13][1] = 30U; main_cfg.gui_colors[13][2] = 30U; main_cfg.gui_colors[13][3] = 255U;
}

static void main_gui_theme_apply_bootloader(void)
{
	main_cfg.gui_colors[0][0] = 255U; main_cfg.gui_colors[0][1] = 232U; main_cfg.gui_colors[0][2] = 196U; main_cfg.gui_colors[0][3] = 255U;
	main_cfg.gui_colors[1][0] = 52U;  main_cfg.gui_colors[1][1] = 24U;  main_cfg.gui_colors[1][2] = 0U;   main_cfg.gui_colors[1][3] = 255U;
	main_cfg.gui_colors[2][0] = 86U;  main_cfg.gui_colors[2][1] = 44U;  main_cfg.gui_colors[2][2] = 8U;   main_cfg.gui_colors[2][3] = 255U;
	main_cfg.gui_colors[3][0] = 68U;  main_cfg.gui_colors[3][1] = 28U;  main_cfg.gui_colors[3][2] = 0U;   main_cfg.gui_colors[3][3] = 255U;
	main_cfg.gui_colors[4][0] = 255U; main_cfg.gui_colors[4][1] = 244U; main_cfg.gui_colors[4][2] = 220U; main_cfg.gui_colors[4][3] = 255U;
	main_cfg.gui_colors[5][0] = 0U;   main_cfg.gui_colors[5][1] = 0U;   main_cfg.gui_colors[5][2] = 0U;   main_cfg.gui_colors[5][3] = 0U;
	main_cfg.gui_colors[6][0] = 132U; main_cfg.gui_colors[6][1] = 72U;  main_cfg.gui_colors[6][2] = 16U;  main_cfg.gui_colors[6][3] = 255U;
	main_cfg.gui_colors[7][0] = 160U; main_cfg.gui_colors[7][1] = 96U;  main_cfg.gui_colors[7][2] = 28U;  main_cfg.gui_colors[7][3] = 255U;
	main_cfg.gui_colors[8][0] = 188U; main_cfg.gui_colors[8][1] = 124U; main_cfg.gui_colors[8][2] = 48U;  main_cfg.gui_colors[8][3] = 255U;
	main_cfg.gui_colors[9][0] = 58U;  main_cfg.gui_colors[9][1] = 32U;  main_cfg.gui_colors[9][2] = 6U;   main_cfg.gui_colors[9][3] = 255U;
	main_cfg.gui_colors[10][0] = 70U; main_cfg.gui_colors[10][1] = 38U; main_cfg.gui_colors[10][2] = 10U;  main_cfg.gui_colors[10][3] = 255U;
	main_cfg.gui_colors[11][0] = 84U; main_cfg.gui_colors[11][1] = 46U; main_cfg.gui_colors[11][2] = 16U;  main_cfg.gui_colors[11][3] = 255U;
	main_cfg.gui_colors[12][0] = 98U; main_cfg.gui_colors[12][1] = 58U; main_cfg.gui_colors[12][2] = 18U;  main_cfg.gui_colors[12][3] = 255U;
	main_cfg.gui_colors[13][0] = 70U; main_cfg.gui_colors[13][1] = 38U; main_cfg.gui_colors[13][2] = 10U;  main_cfg.gui_colors[13][3] = 255U;
}

static void main_gui_theme_apply_chill(void)
{
	main_cfg.gui_colors[0][0] = 220U; main_cfg.gui_colors[0][1] = 236U; main_cfg.gui_colors[0][2] = 255U; main_cfg.gui_colors[0][3] = 255U;
	main_cfg.gui_colors[1][0] = 20U;  main_cfg.gui_colors[1][1] = 34U;  main_cfg.gui_colors[1][2] = 52U;  main_cfg.gui_colors[1][3] = 255U;
	main_cfg.gui_colors[2][0] = 26U;  main_cfg.gui_colors[2][1] = 54U;  main_cfg.gui_colors[2][2] = 80U;  main_cfg.gui_colors[2][3] = 255U;
	main_cfg.gui_colors[3][0] = 22U;  main_cfg.gui_colors[3][1] = 44U;  main_cfg.gui_colors[3][2] = 68U;  main_cfg.gui_colors[3][3] = 255U;
	main_cfg.gui_colors[4][0] = 238U; main_cfg.gui_colors[4][1] = 248U; main_cfg.gui_colors[4][2] = 255U; main_cfg.gui_colors[4][3] = 255U;
	main_cfg.gui_colors[5][0] = 0U;   main_cfg.gui_colors[5][1] = 0U;   main_cfg.gui_colors[5][2] = 0U;   main_cfg.gui_colors[5][3] = 0U;
	main_cfg.gui_colors[6][0] = 40U;  main_cfg.gui_colors[6][1] = 94U;  main_cfg.gui_colors[6][2] = 132U; main_cfg.gui_colors[6][3] = 255U;
	main_cfg.gui_colors[7][0] = 50U;  main_cfg.gui_colors[7][1] = 116U; main_cfg.gui_colors[7][2] = 160U; main_cfg.gui_colors[7][3] = 255U;
	main_cfg.gui_colors[8][0] = 64U;  main_cfg.gui_colors[8][1] = 138U; main_cfg.gui_colors[8][2] = 188U; main_cfg.gui_colors[8][3] = 255U;
	main_cfg.gui_colors[9][0] = 18U;  main_cfg.gui_colors[9][1] = 42U;  main_cfg.gui_colors[9][2] = 62U;  main_cfg.gui_colors[9][3] = 255U;
	main_cfg.gui_colors[10][0] = 22U; main_cfg.gui_colors[10][1] = 50U; main_cfg.gui_colors[10][2] = 74U;  main_cfg.gui_colors[10][3] = 255U;
	main_cfg.gui_colors[11][0] = 26U; main_cfg.gui_colors[11][1] = 58U; main_cfg.gui_colors[11][2] = 84U;  main_cfg.gui_colors[11][3] = 255U;
	main_cfg.gui_colors[12][0] = 28U; main_cfg.gui_colors[12][1] = 68U; main_cfg.gui_colors[12][2] = 96U;  main_cfg.gui_colors[12][3] = 255U;
	main_cfg.gui_colors[13][0] = 22U; main_cfg.gui_colors[13][1] = 50U; main_cfg.gui_colors[13][2] = 74U;  main_cfg.gui_colors[13][3] = 255U;
}

static void main_gui_theme_apply_rave(void)
{
	main_cfg.gui_colors[0][0] = 255U; main_cfg.gui_colors[0][1] = 240U; main_cfg.gui_colors[0][2] = 255U; main_cfg.gui_colors[0][3] = 255U;
	main_cfg.gui_colors[1][0] = 32U;  main_cfg.gui_colors[1][1] = 0U;   main_cfg.gui_colors[1][2] = 40U;  main_cfg.gui_colors[1][3] = 255U;
	main_cfg.gui_colors[2][0] = 50U;  main_cfg.gui_colors[2][1] = 0U;   main_cfg.gui_colors[2][2] = 74U;  main_cfg.gui_colors[2][3] = 255U;
	main_cfg.gui_colors[3][0] = 26U;  main_cfg.gui_colors[3][1] = 0U;   main_cfg.gui_colors[3][2] = 54U;  main_cfg.gui_colors[3][3] = 255U;
	main_cfg.gui_colors[4][0] = 255U; main_cfg.gui_colors[4][1] = 242U; main_cfg.gui_colors[4][2] = 255U; main_cfg.gui_colors[4][3] = 255U;
	main_cfg.gui_colors[5][0] = 0U;   main_cfg.gui_colors[5][1] = 0U;   main_cfg.gui_colors[5][2] = 0U;   main_cfg.gui_colors[5][3] = 0U;
	main_cfg.gui_colors[6][0] = 100U; main_cfg.gui_colors[6][1] = 0U;   main_cfg.gui_colors[6][2] = 170U; main_cfg.gui_colors[6][3] = 255U;
	main_cfg.gui_colors[7][0] = 140U; main_cfg.gui_colors[7][1] = 0U;   main_cfg.gui_colors[7][2] = 220U; main_cfg.gui_colors[7][3] = 255U;
	main_cfg.gui_colors[8][0] = 180U; main_cfg.gui_colors[8][1] = 32U;  main_cfg.gui_colors[8][2] = 255U; main_cfg.gui_colors[8][3] = 255U;
	main_cfg.gui_colors[9][0] = 24U;  main_cfg.gui_colors[9][1] = 0U;   main_cfg.gui_colors[9][2] = 48U;  main_cfg.gui_colors[9][3] = 255U;
	main_cfg.gui_colors[10][0] = 32U; main_cfg.gui_colors[10][1] = 0U;  main_cfg.gui_colors[10][2] = 64U;  main_cfg.gui_colors[10][3] = 255U;
	main_cfg.gui_colors[11][0] = 40U; main_cfg.gui_colors[11][1] = 0U;  main_cfg.gui_colors[11][2] = 78U;  main_cfg.gui_colors[11][3] = 255U;
	main_cfg.gui_colors[12][0] = 56U; main_cfg.gui_colors[12][1] = 0U;  main_cfg.gui_colors[12][2] = 88U;  main_cfg.gui_colors[12][3] = 255U;
	main_cfg.gui_colors[13][0] = 32U; main_cfg.gui_colors[13][1] = 0U;  main_cfg.gui_colors[13][2] = 64U;  main_cfg.gui_colors[13][3] = 255U;
}

static void main_gui_theme_apply_snow(void)
{
	main_cfg.gui_colors[0][0] = 28U;  main_cfg.gui_colors[0][1] = 40U;  main_cfg.gui_colors[0][2] = 56U;  main_cfg.gui_colors[0][3] = 255U;
	main_cfg.gui_colors[1][0] = 150U; main_cfg.gui_colors[1][1] = 166U; main_cfg.gui_colors[1][2] = 188U; main_cfg.gui_colors[1][3] = 255U;
	main_cfg.gui_colors[2][0] = 232U; main_cfg.gui_colors[2][1] = 238U; main_cfg.gui_colors[2][2] = 246U; main_cfg.gui_colors[2][3] = 255U;
	main_cfg.gui_colors[3][0] = 206U; main_cfg.gui_colors[3][1] = 220U; main_cfg.gui_colors[3][2] = 236U; main_cfg.gui_colors[3][3] = 255U;
	main_cfg.gui_colors[4][0] = 18U;  main_cfg.gui_colors[4][1] = 30U;  main_cfg.gui_colors[4][2] = 44U;  main_cfg.gui_colors[4][3] = 255U;
	main_cfg.gui_colors[5][0] = 0U;   main_cfg.gui_colors[5][1] = 0U;   main_cfg.gui_colors[5][2] = 0U;   main_cfg.gui_colors[5][3] = 0U;
	main_cfg.gui_colors[6][0] = 196U; main_cfg.gui_colors[6][1] = 210U; main_cfg.gui_colors[6][2] = 228U; main_cfg.gui_colors[6][3] = 255U;
	main_cfg.gui_colors[7][0] = 214U; main_cfg.gui_colors[7][1] = 226U; main_cfg.gui_colors[7][2] = 240U; main_cfg.gui_colors[7][3] = 255U;
	main_cfg.gui_colors[8][0] = 228U; main_cfg.gui_colors[8][1] = 236U; main_cfg.gui_colors[8][2] = 248U; main_cfg.gui_colors[8][3] = 255U;
	main_cfg.gui_colors[9][0] = 242U; main_cfg.gui_colors[9][1] = 246U; main_cfg.gui_colors[9][2] = 252U; main_cfg.gui_colors[9][3] = 255U;
	main_cfg.gui_colors[10][0] = 248U; main_cfg.gui_colors[10][1] = 250U; main_cfg.gui_colors[10][2] = 254U; main_cfg.gui_colors[10][3] = 255U;
	main_cfg.gui_colors[11][0] = 255U; main_cfg.gui_colors[11][1] = 255U; main_cfg.gui_colors[11][2] = 255U; main_cfg.gui_colors[11][3] = 255U;
	main_cfg.gui_colors[12][0] = 222U; main_cfg.gui_colors[12][1] = 230U; main_cfg.gui_colors[12][2] = 240U; main_cfg.gui_colors[12][3] = 255U;
	main_cfg.gui_colors[13][0] = 188U; main_cfg.gui_colors[13][1] = 198U; main_cfg.gui_colors[13][2] = 214U; main_cfg.gui_colors[13][3] = 255U;
}

static void main_gui_theme_apply_d3thadd3r(void)
{
	main_cfg.gui_colors[0][0] = 255U; main_cfg.gui_colors[0][1] = 255U; main_cfg.gui_colors[0][2] = 255U; main_cfg.gui_colors[0][3] = 255U;
	main_cfg.gui_colors[1][0] = 64U;  main_cfg.gui_colors[1][1] = 0U;   main_cfg.gui_colors[1][2] = 0U;   main_cfg.gui_colors[1][3] = 255U;
	main_cfg.gui_colors[2][0] = 0U;   main_cfg.gui_colors[2][1] = 0U;   main_cfg.gui_colors[2][2] = 0U;   main_cfg.gui_colors[2][3] = 255U;
	main_cfg.gui_colors[3][0] = 96U;  main_cfg.gui_colors[3][1] = 0U;   main_cfg.gui_colors[3][2] = 0U;   main_cfg.gui_colors[3][3] = 255U;
	main_cfg.gui_colors[4][0] = 255U; main_cfg.gui_colors[4][1] = 255U; main_cfg.gui_colors[4][2] = 255U; main_cfg.gui_colors[4][3] = 255U;
	main_cfg.gui_colors[5][0] = 0U;   main_cfg.gui_colors[5][1] = 0U;   main_cfg.gui_colors[5][2] = 0U;   main_cfg.gui_colors[5][3] = 0U;
	main_cfg.gui_colors[6][0] = 96U;  main_cfg.gui_colors[6][1] = 0U;   main_cfg.gui_colors[6][2] = 0U;   main_cfg.gui_colors[6][3] = 255U;
	main_cfg.gui_colors[7][0] = 144U; main_cfg.gui_colors[7][1] = 0U;   main_cfg.gui_colors[7][2] = 0U;   main_cfg.gui_colors[7][3] = 255U;
	main_cfg.gui_colors[8][0] = 192U; main_cfg.gui_colors[8][1] = 0U;   main_cfg.gui_colors[8][2] = 0U;   main_cfg.gui_colors[8][3] = 255U;
	main_cfg.gui_colors[9][0] = 0U;   main_cfg.gui_colors[9][1] = 0U;   main_cfg.gui_colors[9][2] = 0U;   main_cfg.gui_colors[9][3] = 255U;
	main_cfg.gui_colors[10][0] = 12U; main_cfg.gui_colors[10][1] = 0U;  main_cfg.gui_colors[10][2] = 0U;   main_cfg.gui_colors[10][3] = 255U;
	main_cfg.gui_colors[11][0] = 36U; main_cfg.gui_colors[11][1] = 0U;  main_cfg.gui_colors[11][2] = 0U;   main_cfg.gui_colors[11][3] = 255U;
	main_cfg.gui_colors[12][0] = 72U; main_cfg.gui_colors[12][1] = 0U;  main_cfg.gui_colors[12][2] = 0U;   main_cfg.gui_colors[12][3] = 255U;
	main_cfg.gui_colors[13][0] = 20U; main_cfg.gui_colors[13][1] = 20U; main_cfg.gui_colors[13][2] = 20U; main_cfg.gui_colors[13][3] = 255U;
}

static void main_gui_theme_apply_crt_amber(void)
{
	main_cfg.gui_colors[0][0] = 255U; main_cfg.gui_colors[0][1] = 212U; main_cfg.gui_colors[0][2] = 128U; main_cfg.gui_colors[0][3] = 255U;
	main_cfg.gui_colors[1][0] = 24U;  main_cfg.gui_colors[1][1] = 14U;  main_cfg.gui_colors[1][2] = 0U;   main_cfg.gui_colors[1][3] = 255U;
	main_cfg.gui_colors[2][0] = 38U;  main_cfg.gui_colors[2][1] = 22U;  main_cfg.gui_colors[2][2] = 0U;   main_cfg.gui_colors[2][3] = 255U;
	main_cfg.gui_colors[3][0] = 30U;  main_cfg.gui_colors[3][1] = 18U;  main_cfg.gui_colors[3][2] = 0U;   main_cfg.gui_colors[3][3] = 255U;
	main_cfg.gui_colors[4][0] = 255U; main_cfg.gui_colors[4][1] = 236U; main_cfg.gui_colors[4][2] = 192U; main_cfg.gui_colors[4][3] = 255U;
	main_cfg.gui_colors[5][0] = 0U;   main_cfg.gui_colors[5][1] = 0U;   main_cfg.gui_colors[5][2] = 0U;   main_cfg.gui_colors[5][3] = 0U;
	main_cfg.gui_colors[6][0] = 108U; main_cfg.gui_colors[6][1] = 64U;  main_cfg.gui_colors[6][2] = 8U;   main_cfg.gui_colors[6][3] = 255U;
	main_cfg.gui_colors[7][0] = 132U; main_cfg.gui_colors[7][1] = 82U;  main_cfg.gui_colors[7][2] = 18U;  main_cfg.gui_colors[7][3] = 255U;
	main_cfg.gui_colors[8][0] = 160U; main_cfg.gui_colors[8][1] = 108U; main_cfg.gui_colors[8][2] = 32U;  main_cfg.gui_colors[8][3] = 255U;
	main_cfg.gui_colors[9][0] = 26U;  main_cfg.gui_colors[9][1] = 16U;  main_cfg.gui_colors[9][2] = 0U;   main_cfg.gui_colors[9][3] = 255U;
	main_cfg.gui_colors[10][0] = 32U; main_cfg.gui_colors[10][1] = 20U; main_cfg.gui_colors[10][2] = 0U;   main_cfg.gui_colors[10][3] = 255U;
	main_cfg.gui_colors[11][0] = 42U; main_cfg.gui_colors[11][1] = 28U; main_cfg.gui_colors[11][2] = 4U;   main_cfg.gui_colors[11][3] = 255U;
	main_cfg.gui_colors[12][0] = 52U; main_cfg.gui_colors[12][1] = 34U; main_cfg.gui_colors[12][2] = 6U;   main_cfg.gui_colors[12][3] = 255U;
	main_cfg.gui_colors[13][0] = 34U; main_cfg.gui_colors[13][1] = 20U; main_cfg.gui_colors[13][2] = 2U;   main_cfg.gui_colors[13][3] = 255U;
}

static void main_gui_theme_apply_terminal_green(void)
{
	main_cfg.gui_colors[0][0] = 180U; main_cfg.gui_colors[0][1] = 255U; main_cfg.gui_colors[0][2] = 180U; main_cfg.gui_colors[0][3] = 255U;
	main_cfg.gui_colors[1][0] = 0U;   main_cfg.gui_colors[1][1] = 20U;  main_cfg.gui_colors[1][2] = 0U;   main_cfg.gui_colors[1][3] = 255U;
	main_cfg.gui_colors[2][0] = 4U;   main_cfg.gui_colors[2][1] = 34U;  main_cfg.gui_colors[2][2] = 4U;   main_cfg.gui_colors[2][3] = 255U;
	main_cfg.gui_colors[3][0] = 0U;   main_cfg.gui_colors[3][1] = 24U;  main_cfg.gui_colors[3][2] = 0U;   main_cfg.gui_colors[3][3] = 255U;
	main_cfg.gui_colors[4][0] = 220U; main_cfg.gui_colors[4][1] = 255U; main_cfg.gui_colors[4][2] = 220U; main_cfg.gui_colors[4][3] = 255U;
	main_cfg.gui_colors[5][0] = 0U;   main_cfg.gui_colors[5][1] = 0U;   main_cfg.gui_colors[5][2] = 0U;   main_cfg.gui_colors[5][3] = 0U;
	main_cfg.gui_colors[6][0] = 10U;  main_cfg.gui_colors[6][1] = 70U;  main_cfg.gui_colors[6][2] = 10U;  main_cfg.gui_colors[6][3] = 255U;
	main_cfg.gui_colors[7][0] = 14U;  main_cfg.gui_colors[7][1] = 92U;  main_cfg.gui_colors[7][2] = 14U;  main_cfg.gui_colors[7][3] = 255U;
	main_cfg.gui_colors[8][0] = 20U;  main_cfg.gui_colors[8][1] = 116U; main_cfg.gui_colors[8][2] = 20U;  main_cfg.gui_colors[8][3] = 255U;
	main_cfg.gui_colors[9][0] = 0U;   main_cfg.gui_colors[9][1] = 18U;  main_cfg.gui_colors[9][2] = 0U;   main_cfg.gui_colors[9][3] = 255U;
	main_cfg.gui_colors[10][0] = 0U;  main_cfg.gui_colors[10][1] = 24U; main_cfg.gui_colors[10][2] = 0U;   main_cfg.gui_colors[10][3] = 255U;
	main_cfg.gui_colors[11][0] = 0U;  main_cfg.gui_colors[11][1] = 30U; main_cfg.gui_colors[11][2] = 0U;   main_cfg.gui_colors[11][3] = 255U;
	main_cfg.gui_colors[12][0] = 8U;  main_cfg.gui_colors[12][1] = 40U; main_cfg.gui_colors[12][2] = 8U;   main_cfg.gui_colors[12][3] = 255U;
	main_cfg.gui_colors[13][0] = 0U;  main_cfg.gui_colors[13][1] = 26U; main_cfg.gui_colors[13][2] = 0U;   main_cfg.gui_colors[13][3] = 255U;
}

static void main_gui_theme_apply_uzebox_classic(void)
{
	main_cfg.gui_colors[0][0] = 255U; main_cfg.gui_colors[0][1] = 255U; main_cfg.gui_colors[0][2] = 255U; main_cfg.gui_colors[0][3] = 255U;
	main_cfg.gui_colors[1][0] = 46U;  main_cfg.gui_colors[1][1] = 0U;   main_cfg.gui_colors[1][2] = 0U;   main_cfg.gui_colors[1][3] = 255U;
	main_cfg.gui_colors[2][0] = 78U;  main_cfg.gui_colors[2][1] = 0U;   main_cfg.gui_colors[2][2] = 0U;   main_cfg.gui_colors[2][3] = 255U;
	main_cfg.gui_colors[3][0] = 62U;  main_cfg.gui_colors[3][1] = 0U;   main_cfg.gui_colors[3][2] = 0U;   main_cfg.gui_colors[3][3] = 255U;
	main_cfg.gui_colors[4][0] = 255U; main_cfg.gui_colors[4][1] = 246U; main_cfg.gui_colors[4][2] = 246U; main_cfg.gui_colors[4][3] = 255U;
	main_cfg.gui_colors[5][0] = 0U;   main_cfg.gui_colors[5][1] = 0U;   main_cfg.gui_colors[5][2] = 0U;   main_cfg.gui_colors[5][3] = 0U;
	main_cfg.gui_colors[6][0] = 168U; main_cfg.gui_colors[6][1] = 0U;   main_cfg.gui_colors[6][2] = 0U;   main_cfg.gui_colors[6][3] = 255U;
	main_cfg.gui_colors[7][0] = 204U; main_cfg.gui_colors[7][1] = 0U;   main_cfg.gui_colors[7][2] = 0U;   main_cfg.gui_colors[7][3] = 255U;
	main_cfg.gui_colors[8][0] = 232U; main_cfg.gui_colors[8][1] = 30U;  main_cfg.gui_colors[8][2] = 30U;  main_cfg.gui_colors[8][3] = 255U;
	main_cfg.gui_colors[9][0] = 34U;  main_cfg.gui_colors[9][1] = 0U;   main_cfg.gui_colors[9][2] = 0U;   main_cfg.gui_colors[9][3] = 255U;
	main_cfg.gui_colors[10][0] = 44U; main_cfg.gui_colors[10][1] = 0U;  main_cfg.gui_colors[10][2] = 0U;   main_cfg.gui_colors[10][3] = 255U;
	main_cfg.gui_colors[11][0] = 54U; main_cfg.gui_colors[11][1] = 0U;  main_cfg.gui_colors[11][2] = 0U;   main_cfg.gui_colors[11][3] = 255U;
	main_cfg.gui_colors[12][0] = 74U; main_cfg.gui_colors[12][1] = 0U;  main_cfg.gui_colors[12][2] = 0U;   main_cfg.gui_colors[12][3] = 255U;
	main_cfg.gui_colors[13][0] = 48U; main_cfg.gui_colors[13][1] = 0U;  main_cfg.gui_colors[13][2] = 0U;   main_cfg.gui_colors[13][3] = 255U;
}

static void main_gui_theme_apply_preset(char const* name)
{
	if (main_gui_theme_name_eq(name, "CUSTOM")){
		strncpy(main_gui_theme_name, "CUSTOM", sizeof(main_gui_theme_name) - 1U);
	}else if (main_gui_theme_name_eq(name, "BOOTLOADER")){
		main_gui_theme_apply_bootloader();
		strncpy(main_gui_theme_name, "BOOTLOADER", sizeof(main_gui_theme_name) - 1U);
	}else if (main_gui_theme_name_eq(name, "CHILL")){
		main_gui_theme_apply_chill();
		strncpy(main_gui_theme_name, "CHILL", sizeof(main_gui_theme_name) - 1U);
	}else if (main_gui_theme_name_eq(name, "RAVE")){
		main_gui_theme_apply_rave();
		strncpy(main_gui_theme_name, "RAVE", sizeof(main_gui_theme_name) - 1U);
	}else if (main_gui_theme_name_eq(name, "SNOW")){
		main_gui_theme_apply_snow();
		strncpy(main_gui_theme_name, "SNOW", sizeof(main_gui_theme_name) - 1U);
	}else if (main_gui_theme_name_eq(name, "D3THADD3R")){
		main_gui_theme_apply_d3thadd3r();
		strncpy(main_gui_theme_name, "D3THADD3R", sizeof(main_gui_theme_name) - 1U);
	}else if (main_gui_theme_name_eq(name, "CRT AMBER")){
		main_gui_theme_apply_crt_amber();
		strncpy(main_gui_theme_name, "CRT AMBER", sizeof(main_gui_theme_name) - 1U);
	}else if (main_gui_theme_name_eq(name, "TERMINAL") ||
	          main_gui_theme_name_eq(name, "TERM GREEN") ||
	          main_gui_theme_name_eq(name, "TERMINAL GREEN")){
		main_gui_theme_apply_terminal_green();
		strncpy(main_gui_theme_name, "TERMINAL", sizeof(main_gui_theme_name) - 1U);
	}else if (main_gui_theme_name_eq(name, "UZEBOX")){
		main_gui_theme_apply_uzebox_classic();
		strncpy(main_gui_theme_name, "UZEBOX", sizeof(main_gui_theme_name) - 1U);
	}else{
		main_gui_theme_apply_neutral();
		strncpy(main_gui_theme_name, "NEUTRAL", sizeof(main_gui_theme_name) - 1U);
	}
	main_gui_theme_name[sizeof(main_gui_theme_name) - 1U] = 0;
}

static void main_gui_theme_parse_keyval(char* key, char* val)
{
	auint i;
	if ((key == NULL) || (val == NULL)){ return; }
	if (strcmp(key, "GuiTheme") == 0){
		strncpy(main_gui_theme_name, val, sizeof(main_gui_theme_name) - 1U);
		main_gui_theme_name[sizeof(main_gui_theme_name) - 1U] = 0;
	}else if (strncmp(key, "GuiColor", 8) == 0){
		static const char* names[APPCFG_GUI_COLOR_COUNT] = { "Text", "Border", "WindowBg", "TitleBg", "TitleText", "PanelBg", "Button", "ButtonHover", "ButtonFocus", "Base", "BaseHover", "BaseFocus", "ScrollBase", "ScrollThumb" };
		for (i = 0U; i < APPCFG_GUI_COLOR_COUNT; i++){
			char expect[64];
			unsigned int r, g, b, a;
			snprintf(expect, sizeof(expect), "GuiColor%s", names[i]);
			if (strcmp(key, expect) != 0){ continue; }
			if (sscanf(val, "%u,%u,%u,%u", &r, &g, &b, &a) == 4){
				main_cfg.gui_colors[i][0] = (uint8)(r & 0xFFU);
				main_cfg.gui_colors[i][1] = (uint8)(g & 0xFFU);
				main_cfg.gui_colors[i][2] = (uint8)(b & 0xFFU);
				main_cfg.gui_colors[i][3] = (uint8)(a & 0xFFU);
			}
			break;
		}
	}
}

#endif
static auint             main_np_local_player = 0U;
static auint             main_np_remote_player = 1U;
static uint32            main_np_local_mask = 0x00000001UL;
static uint32            main_np_remote_mask = 0x00000002UL;
static uint32            main_np_active_mask = 0x00000003UL;
static auint             main_np_local_pad_map[ROLLBACK_MAX_PLAYERS] = { 0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U };
static auint             main_np_physical_buttons[ROLLBACK_MAX_PLAYERS] = { 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U };
static auint             main_np_input_delay = 1U;
static uint16            main_np_dev_event_seq = 1U;
static auint             main_np_local_next[ROLLBACK_MAX_PLAYERS]; /* First frame without a sent local input */
static boole             main_np_start_valid = FALSE;
static uint8             main_np_start_state[NETPLAY_START_STATE_SIZE];
static auint             main_np_resim_from = 0U;
static auint             main_np_resim_to = 0U;

static void main_apply_netplay_config_runtime(void)
{
	netplay_config_t npcfg;
	netplay_get_config(&npcfg);
	npcfg.max_players = main_cfg.netplay_max_players;
	npcfg.local_player_mask = main_cfg.netplay_local_player_mask;
	npcfg.rom_send_enabled = main_cfg.netplay_rom_send;
	npcfg.rom_receive_enabled = main_cfg.netplay_rom_receive;
	npcfg.rom_sync_mode = (netplay_rom_sync_mode_t)main_cfg.netplay_rom_sync_mode;
	npcfg.rom_tcp_port = main_cfg.netplay_rom_tcp_port;
	npcfg.rom_max_size = main_cfg.netplay_rom_max_size;
	main_copy_str(npcfg.local_name, sizeof(npcfg.local_name), main_cfg.netplay_name);
	memcpy(npcfg.local_pad_labels, main_cfg.netplay_pad_labels, sizeof(npcfg.local_pad_labels));
	npcfg.relay_server_port = main_cfg.netplay_relay_port ? main_cfg.netplay_relay_port : 43810U;
	strncpy(npcfg.relay_server_host, main_cfg.netplay_relay_host[0] ? main_cfg.netplay_relay_host : "uzenet.us", sizeof(npcfg.relay_server_host) - 1U);
	npcfg.relay_server_host[sizeof(npcfg.relay_server_host) - 1U] = 0;
	strncpy(npcfg.network_interface, main_cfg.netplay_network_interface, sizeof(npcfg.network_interface) - 1U);
	npcfg.network_interface[sizeof(npcfg.network_interface) - 1U] = 0;
	main_copy_str(npcfg.lobby_server, sizeof(npcfg.lobby_server), main_cfg.netplay_lobby_server[0] ? main_cfg.netplay_lobby_server : NETPLAY_LOBBY_SERVER_DEFAULT);
	/* CZ_NETPLAY_NO_DIRECT=1: relay only, as a browser plays (for tests). */
	npcfg.relay_allow_direct = (getenv("CZ_NETPLAY_NO_DIRECT") == NULL) ? TRUE : FALSE;
	npcfg.relay_allow_relay = TRUE;
	netplay_set_config(&npcfg);
}

static auint main_cfg_get_effective_render_path(void)
{
	auint mode = main_cfg.render_path;
	if (mode > RENDER_PATH_STAGED){
		mode = RENDER_PATH_STAGED;
	}
	return mode;
}

static boole main_cfg_is_classic_1x(void)
{
	return (main_cfg_get_effective_render_path() == RENDER_PATH_CLASSIC_1X);
}

static boole main_cfg_render_allows_frame_merge(void)
{
	return RENDER_PATH_IS_CLASSIC(main_cfg_get_effective_render_path());
}


static void main_cfg_capture_virtual_runtime(void)
{
#ifdef ENABLE_ICAP
 if (capture_is_replaying()){ return; }
#endif
	auint port;
	auint slot;
	auint id;
	for (port = 0U; port < CU_MULTITAP_MAX_PORTS; port++){
		main_cfg.tap_present[port] = (cu_multitap_get_tap_present(port) != 0U);
		main_cfg.tap_active_slot[port] = cu_multitap_get_active_slot(port);
		for (slot = 0U; slot < CU_MULTITAP_MAX_SLOTS; slot++){
			main_cfg.tap_slot_vdev[port][slot] = cu_multitap_get_slot_vdev(port, slot);
		}
	}
	for (id = 0U; id < CU_VDEV_MAX; id++){
		appcfg_vdev_t* dst = &main_cfg.vdev[id];
		cu_vdev_t const* src = cu_vdev_get(id);
		auint b;
		memset(dst, 0, sizeof(*dst));
		dst->haptic_accept_any = TRUE;
		dst->haptic_binding = CU_VDEV_INVALID;
		for (b = 0U; b < CU_VDEV_MAX_BINDINGS; b++){
			dst->binding[b].type = CU_VDEV_HOST_NONE;
		}
		if (src == NULL){
			continue;
		}
		dst->used = src->used;
		main_copy_str(dst->name, sizeof(dst->name), src->name);
		dst->type = src->type;
		dst->options = src->options;
		dst->haptic_enabled = src->haptic_enabled;
		dst->haptic_accept_any = src->haptic_accept_any;
		dst->haptic_binding = src->haptic_binding;
		dst->haptic_id = src->haptic_id;
		dst->mic_enabled = src->mic_enabled;
		dst->low16 = src->low16;
		dst->high16 = src->high16;
		dst->sm_scale_x_pct = src->sm_scale_x_pct;
		dst->sm_scale_y_pct = src->sm_scale_y_pct;
		dst->sm_deadzone = src->sm_deadzone;
		dst->sm_invert_x = src->sm_invert_x;
		dst->sm_invert_y = src->sm_invert_y;
		for (b = 0U; b < CU_VDEV_MAX_BINDINGS; b++){
			auint m;
			dst->binding[b].type = src->binding[b].type;
			dst->binding[b].host_index = src->binding[b].host_index;
			dst->binding[b].flags = src->binding[b].flags;
			for (m = 0U; m < CU_VDEV_REMAP_SLOTS; m++){
				dst->binding[b].map_low16[m] = src->binding[b].map_low16[m] & 0xFFFFU;
			}
		}
	}
}

static void main_cfg_copy_input_profile_fields(app_config_t* dst, app_config_t const* src)
{
	if ((dst == NULL) || (src == NULL)){ return; }
	dst->input_kbuzem = src->input_kbuzem;
	dst->input_player2alloc = src->input_player2alloc;
	dst->mouse_enable = src->mouse_enable;
	dst->mouse_scale = src->mouse_scale;
	memcpy(dst->tap_present, src->tap_present, sizeof(dst->tap_present));
	memcpy(dst->tap_active_slot, src->tap_active_slot, sizeof(dst->tap_active_slot));
	memcpy(dst->tap_slot_vdev, src->tap_slot_vdev, sizeof(dst->tap_slot_vdev));
	memcpy(dst->vdev, src->vdev, sizeof(dst->vdev));
}

static void main_cfg_apply_virtual_runtime(void)
{
	auint port;
	auint slot;
	auint id;
	cu_multitap_reset();
	cu_vdev_reset();
	for (id = 0U; id < CU_VDEV_MAX; id++){
		cu_vdev_t vtmp;
		auint b;
		memset(&vtmp, 0, sizeof(vtmp));
		vtmp.used = main_cfg.vdev[id].used;
		main_copy_str(vtmp.name, sizeof(vtmp.name), main_cfg.vdev[id].name);
		vtmp.type = (cu_vdev_type_t)main_cfg.vdev[id].type;
		vtmp.options = main_cfg.vdev[id].options;
		vtmp.haptic_enabled = main_cfg.vdev[id].haptic_enabled;
		vtmp.haptic_accept_any = main_cfg.vdev[id].haptic_accept_any;
		vtmp.haptic_binding = main_cfg.vdev[id].haptic_binding;
		vtmp.haptic_id = main_cfg.vdev[id].haptic_id;
		vtmp.mic_enabled = main_cfg.vdev[id].mic_enabled;
		vtmp.low16 = main_cfg.vdev[id].low16 & 0xFFFFU;
		vtmp.high16 = main_cfg.vdev[id].high16 & 0xFFFFU;
		vtmp.sm_scale_x_pct = main_cfg.vdev[id].sm_scale_x_pct;
		vtmp.sm_scale_y_pct = main_cfg.vdev[id].sm_scale_y_pct;
		vtmp.sm_deadzone = main_cfg.vdev[id].sm_deadzone;
		vtmp.sm_invert_x = main_cfg.vdev[id].sm_invert_x;
		vtmp.sm_invert_y = main_cfg.vdev[id].sm_invert_y;
		for (b = 0U; b < CU_VDEV_MAX_BINDINGS; b++){
			auint m;
			vtmp.binding[b].type = (cu_vdev_host_type_t)main_cfg.vdev[id].binding[b].type;
			vtmp.binding[b].host_index = main_cfg.vdev[id].binding[b].host_index;
			vtmp.binding[b].flags = main_cfg.vdev[id].binding[b].flags;
			for (m = 0U; m < CU_VDEV_REMAP_SLOTS; m++){
				vtmp.binding[b].map_low16[m] = main_cfg.vdev[id].binding[b].map_low16[m] & 0xFFFFU;
			}
		}
		(void)cu_vdev_restore(id, &vtmp);
	}
	for (port = 0U; port < CU_MULTITAP_MAX_PORTS; port++){
		cu_multitap_set_tap_present(port, main_cfg.tap_present[port] ? 1U : 0U);
		cu_multitap_set_active_slot(port, main_cfg.tap_active_slot[port]);
		for (slot = 0U; slot < CU_MULTITAP_MAX_SLOTS; slot++){
			cu_multitap_set_slot_vdev(port, slot, main_cfg.tap_slot_vdev[port][slot]);
		}
	}
	if (main_cli_mic_p2){
		auint mic_id = cu_vdev_create(CU_VDEV_TYPE_MIC, "P2 MIC");
		if (mic_id != CU_VDEV_INVALID){
			cu_multitap_set_tap_present(1U, 0U);
			cu_multitap_set_active_slot(1U, 0U);
			cu_multitap_set_slot_vdev(1U, 0U, mic_id);
		}
	}
}

static void main_avr_reset(void)
{
 cu_avr_set_hex_hint_hook(main_hex_hint);
 cu_avr_reset();
 frame_setnew(); /* A frame halted before the reset is not gone on with */
 frame_capture_reset();
 /* A CPU reset clears bus state; the configured controllers stay connected. */
 main_cfg_apply_virtual_runtime();
}

/* Config fuses, then --fuse overrides. ROM loads apply them (autofuse). */
static void main_apply_fuse_settings(void)
{
 auint i;
 for (i = 0U; i < 4U; i++){
  cu_avr_fuse_set_user(i, (main_cli_fuse[i] != -2) ? main_cli_fuse[i] : main_cfg.fuse[i]);
 }
 cu_avr_set_spm_boot_only((main_cli_spm_boot_only >= 0) ? (boole)main_cli_spm_boot_only : main_cfg.spm_boot_only);
}

static void main_cfg_capture_runtime(void)
{
	auint flags = guicore_getflags();
	/* A GUI edit may still be waiting for the renderer to unlock. Keep the
	** requested display values when saving or capturing another edit. */
	if (!main_runtime_apply_pending){
		main_cfg.display_gameonly = ((flags & GUICORE_GAMEONLY) != 0U);
		main_cfg.display_fullscreen = ((flags & GUICORE_FULLSCREEN) != 0U);
	}
	main_cfg.frame_merge = main_cfg.frame_merge ? TRUE : FALSE;
	for (auint i = 0U; i < GINPUT_MAX_CONTROLLERS; ++i){
		main_copy_str(main_cfg.controller_identity[i], GINPUT_IDENTITY_CAP, ginput_get_controller_identity(i));
		main_cfg.controller_options[i] = ginput_get_controller_options(i);
	}
	main_cfg.input_kbuzem = ginput_iskbuzem();
	main_cfg.input_player2alloc = ginput_is2palloc();
	/* main_audio_freqscale is the effective value with the limiter applied;
	** main_cfg.audio_freqscale remains the user's preference. */
	main_cfg.audio_s16 = audio_output_s16_get();
	main_cfg.audio_output_rate = audio_output_rate_get();
	main_cfg.audio_latency = audio_latency_get();
	main_cfg.audio_resampler = audio_resampler_get();
	main_cfg.audio_dcblock = audio_dcblock_get();
	main_cfg.audio_lowpass = audio_lowpass_get();
	main_cfg.audio_lowpass_quality = audio_lowpass_quality_get();
	main_cfg.audio_monitor_mode = audio_monitor_mode_get();
	main_cfg.audio_monitor_width = audio_monitor_width_get();
	main_cfg.audio_reverb = audio_reverb_get();
	main_cfg.audio_master_volume = audio_master_volume_get();
	if (!mainui_get_input_replaying() && !main_rom_mouse_auto){
		main_cfg.mouse_enable = (cu_mouse_get_enabled() != 0U);
		main_cfg.mouse_scale = cu_mouse_get_scale();
	}
	main_cfg.mouse_hide_cursor = cu_mouse_get_hide_host_cursor();
	main_cfg.mouse_trap_cursor = cu_mouse_get_trap_host_cursor();
	main_cfg.snes_mouse_model = cu_mouse_get_model();
	main_cfg.filter_pre_mode = guicore_get_filter_pre_mode();
	main_cfg.filter_scale_mode = guicore_get_filter_scale_mode();
	main_cfg.filter_crt_mode = guicore_get_filter_crt_mode();
	if (main_cfg.spiram_pages_mode > 9U){ main_cfg.spiram_pages_mode = 0U; }
	main_cfg.netplay_rollback_window = rollback_get_window();
	main_cfg.netplay_input_delay = main_np_input_delay;
	{
		netplay_config_t npcfg;
		netplay_get_config(&npcfg);
		main_cfg.netplay_max_players = npcfg.max_players;
		main_cfg.netplay_local_player_mask = npcfg.local_player_mask;
		main_cfg.netplay_rom_send = npcfg.rom_send_enabled;
		main_cfg.netplay_rom_receive = npcfg.rom_receive_enabled;
		main_cfg.netplay_rom_sync_mode = npcfg.rom_sync_mode;
		main_cfg.netplay_rom_tcp_port = npcfg.rom_tcp_port;
		main_cfg.netplay_rom_max_size = npcfg.rom_max_size;
		main_copy_str(main_cfg.netplay_name, sizeof(main_cfg.netplay_name), npcfg.local_name);
		memcpy(main_cfg.netplay_pad_labels, npcfg.local_pad_labels, sizeof(main_cfg.netplay_pad_labels));
		main_cfg.netplay_relay_port = npcfg.relay_server_port ? npcfg.relay_server_port : 43810U;
		strncpy(main_cfg.netplay_relay_host, npcfg.relay_server_host[0] ? npcfg.relay_server_host : "uzenet.us", APPCFG_PATH_MAX - 1U);
		main_cfg.netplay_relay_host[APPCFG_PATH_MAX - 1U] = 0;
		strncpy(main_cfg.netplay_network_interface, npcfg.network_interface, APPCFG_PATH_MAX - 1U);
		main_cfg.netplay_network_interface[APPCFG_PATH_MAX - 1U] = 0;
		main_copy_str(main_cfg.netplay_lobby_server, sizeof(main_cfg.netplay_lobby_server), npcfg.lobby_server[0] ? npcfg.lobby_server : NETPLAY_LOBBY_SERVER_DEFAULT);
	}
	strncpy(main_cfg.remote_roms_host, remote_roms_get_host(), APPCFG_PATH_MAX - 1U);
	main_cfg.remote_roms_host[APPCFG_PATH_MAX - 1U] = 0;
#ifdef ENABLE_API_SERVER /* Other builds keep the saved choice. */
	if (!main_headless && !main_cli_api_port){
		main_cfg.api_server = api_server_is_enabled();
		main_cfg.api_server_port = api_server_get_port();
	}
#endif
#ifdef ENABLE_VCAP
	strncpy(main_cfg.video_dump_file, avconv_get_filename(), APPCFG_PATH_MAX - 1U);
	main_cfg.video_dump_file[APPCFG_PATH_MAX - 1U] = 0;
	main_cfg.video_dump_autoinc = avconv_get_autoinc();
	main_cfg.video_dump_omit_messages = avconv_get_omit_messages();
#endif
#ifdef ENABLE_MICROUI
	if (!main_headless){ main_cfg_capture_gui_runtime(); }
#endif
	main_cfg_capture_virtual_runtime();
	main_cfg.version = APPCFG_VERSION;
	main_cfg.cheats_enabled = cheats_get_master_enabled();
	main_cfg.cheats_autoloadsave = cheats_get_autoloadsave();
	if (main_cli_mic_source < 0){ main_cfg.mic_source = (auint)cu_mic_get_source(); }
	if (main_cli_mic_device == NULL){ main_copy_str(main_cfg.mic_device, sizeof(main_cfg.mic_device), cu_mic_get_host_device()); }
	if (main_cli_mic_wav == NULL){ main_copy_str(main_cfg.mic_wav_path, sizeof(main_cfg.mic_wav_path), cu_mic_get_wav_path()); }
	if (main_cli_mic_ptt < 0){ main_cfg.mic_ptt_only = cu_mic_get_ptt_only(); }
	main_cfg.mic_vad_enabled = cu_mic_get_vad_enabled();
	main_cfg.mic_gain_pct = cu_mic_get_gain_pct();
}

static void main_cfg_mark_dirty(void)
{
	main_cfg_capture_runtime();
	main_cfg_dirty = TRUE;
}

static void main_cfg_save_immediate(void)
{
	main_cfg_capture_runtime();
	main_cfg_dirty = TRUE;
	if (appcfg_save(&main_cfg, main_cfgfile)){
#ifdef ENABLE_ESP
		cu_esp_save_config();
#endif
		main_cfg_dirty = FALSE;
	}
}

static void main_sd_apply_policy(void);
static auint main_video_hint(void) { return main_rom_is_uze ? main_rom_head.video : main_hex_video; }

boole mainui_get_area_weighted(void)
{
 return main_cfg.area_weighted_mode == 2U ||
  (main_cfg.area_weighted_mode == 0U && (main_video_hint() & VIDEO_AREA_WEIGHTED));
}
/* The hi-res selection: area sampling, and display filters that keep the full
** width of each line, so a 3-cycle dot is neither unevenly sized nor dropped. */
static void main_apply_area_weighted(void)
{
 boole hires = mainui_get_area_weighted();
 frame_set_area_weighted(hires);
 guicore_set_full_width(hires);
}
auint mainui_get_area_weighted_mode(void) { return main_cfg.area_weighted_mode; }
void mainui_set_area_weighted_mode(auint mode)
{
 if (mode > 2U || main_cfg.area_weighted_mode == mode) return;
 main_cfg.area_weighted_mode = mode;
 main_apply_area_weighted();
 main_cfg_mark_dirty();
}
void mainui_set_area_weighted(boole enabled)
{
 mainui_set_area_weighted_mode(enabled ? 2U : 1U);
}

static void main_interlace_apply_policy(void)
{
 boole enabled = main_cfg.interlace_mode >= 2U ||
  (main_cfg.interlace_mode == 0U && (main_video_hint() & 1U));
 main_apply_area_weighted();
 cu_avr_set_interlace(enabled);
 guicore_set_field_presentation(main_cfg.interlace_presentation == 2U ||
  (main_cfg.interlace_presentation == 0U && (main_video_hint() & 3U) == 3U));
 frame_invalidate_merge();
}

static void main_cfg_apply_runtime_later(void)
{
	main_runtime_apply_pending = TRUE;
	main_cfg_dirty = TRUE;
}

static void main_sd_model_from_cfg(cu_spisd_model_t* m)
{
	if (m == NULL){ return; }
	m->preset = main_cfg.sd_timing_preset;
	m->init_ms = main_cfg.sd_init_ms;
	m->cmd_wait_bytes = main_cfg.sd_cmd_wait_bytes;
	m->read_wait_bytes = main_cfg.sd_read_wait_bytes;
	m->write_busy_ms = main_cfg.sd_write_busy_ms;
	m->cs_high_ms = main_cfg.sd_cs_high_ms;
	m->init_min_byte_cycles = main_cfg.sd_init_min_byte_cycles;
	m->init_max_byte_cycles = main_cfg.sd_init_max_byte_cycles;
}

static void main_sd_model_to_cfg(cu_spisd_model_t const* m)
{
	if (m == NULL){ return; }
	main_cfg.sd_timing_preset = m->preset;
	main_cfg.sd_init_ms = m->init_ms;
	main_cfg.sd_cmd_wait_bytes = m->cmd_wait_bytes;
	main_cfg.sd_read_wait_bytes = m->read_wait_bytes;
	main_cfg.sd_write_busy_ms = m->write_busy_ms;
	main_cfg.sd_cs_high_ms = m->cs_high_ms;
	main_cfg.sd_init_min_byte_cycles = m->init_min_byte_cycles;
	main_cfg.sd_init_max_byte_cycles = m->init_max_byte_cycles;
}

static void main_sd_apply_policy(void)
{
 cu_spisd_model_t m;
 auint selection = main_cfg.sd_timing_preset;
 if (selection == CU_SPISD_PRESET_UZE_HINT){
  auint hint = main_rom_is_uze ? main_rom_head.sd_timing : main_hex_sd_timing;
  if (hint < CU_SPISD_PRESET_SLOW || hint > CU_SPISD_PRESET_FAST){ hint = CU_SPISD_PRESET_NORMAL; }
  cu_spisd_model_preset(hint, &m);
 }else if (selection >= CU_SPISD_PRESET_SLOW && selection <= CU_SPISD_PRESET_FAST){
  cu_spisd_model_preset(selection, &m);
  main_sd_model_to_cfg(&m);
 }else{
  main_cfg.sd_timing_preset = CU_SPISD_PRESET_CUSTOM;
  main_sd_model_from_cfg(&m);
 }
 cu_spisd_model_set(&m);
}

/* Subfolders may be kept off the card only while the guest cannot create files:
** it could otherwise recreate a folder it does not see, then overwrite what is
** inside. So enabling file creation remounts a card which lacks any. */
/* The first file refused gets the player asked (GUI builds, not in a netplay
** session, where the other player's card must stay the same): asked once per
** run, NOT NOW leaves it at the alerts. */
static char main_sd_ask_name[64];
static boole main_sd_ask_pending;
static boole main_sd_ask_done;

static void main_sd_refused(char const* path, char const* msg)
{
	main_system_alert("%s", msg);
	if (main_sd_ask_done || main_sd_ask_pending || main_headless || netplay_is_connected()){ return; }
	snprintf(main_sd_ask_name, sizeof(main_sd_ask_name), "%s", (path != NULL) ? path : "");
	main_sd_ask_pending = TRUE;
}

boole mainui_sd_ask_take(char* name, auint name_size)
{
	if (!main_sd_ask_pending){ return FALSE; }
	main_sd_ask_pending = FALSE;
	main_sd_ask_done = TRUE;
	if ((name != NULL) && (name_size != 0U)){ snprintf(name, name_size, "%s", main_sd_ask_name); }
	return main_cfg.sd_allow_new_files ? FALSE : TRUE;
}

static void main_sd_apply_access(void)
{
	cu_vfat_set_notice_hook(main_sd_refused);
	filesys_set_sd_allow_new_files(main_cfg.sd_allow_new_files);
	cu_vfat_set_subfolders(main_cfg.sd_subfolders || main_cfg.sd_allow_new_files);
	if (main_cfg.sd_allow_new_files && cu_vfat_subfolders_hidden()){
		cu_spisd_reset(cu_avr_getcycle());
	}
}

static void main_cfg_apply_runtime(void)
{
	auint flags;
	auint curflags;
	boole need_reinit;
	boole need_fullscreen;
	boole want_fullscreen;
	main_shortcut_reset();

	for (auint i = 0; i < GINPUT_MAX_CONTROLLERS; ++i){ ginput_set_controller_options(i, main_cfg.controller_options[i]); }
	curflags = guicore_getflags();
	flags = curflags;
	flags &= ~(GUICORE_SMALL | GUICORE_GAMEONLY | GUICORE_FULLSCREEN | GUICORE_NOVSYNC);
	if (main_cfg_is_classic_1x()){
		flags |= GUICORE_SMALL;
	}
	if (main_cfg.display_gameonly){
		flags |= GUICORE_GAMEONLY;
	}
	if (main_cfg.display_fullscreen){
		flags |= GUICORE_FULLSCREEN;
	}
	if (!main_cfg.frame_rate_limiter){
		flags |= GUICORE_NOVSYNC;
	}
	if (cu_gdb_starthidden()){ flags |= GUICORE_HIDDEN; } /* An unattended run stays unseen */
	main_fmerge = (main_cfg.frame_merge && main_cfg_render_allows_frame_merge());
	cu_avr_set_tv_sync(main_cfg.tv_sync_pll);
	cu_avr_set_tv_sync_recovery(main_cfg.tv_sync_recovery);
	cu_avr_set_tv_sync_strength(main_cfg.tv_sync_strength);
	frame_invalidate_merge();
	main_nolimit = main_headless ? main_unthrottled : (!main_cfg.frame_rate_limiter && main_cfg.emulation_speed_pct == 100U);
	main_audio_freqscale = (main_cfg.audio_freqscale && main_cfg.frame_rate_limiter);
	audio_output_rate_set(main_cfg.audio_output_rate);
	audio_latency_set(main_cfg.audio_latency);
	audio_output_s16_ena(main_cfg.audio_s16);
	audio_resampler_set(main_cfg.audio_resampler);
	audio_dcblock_ena(main_cfg.audio_dcblock);
	audio_lowpass_set(main_cfg.audio_lowpass);
	audio_lowpass_quality_set(main_cfg.audio_lowpass_quality);
	audio_monitor_mode_set(main_cfg.audio_monitor_mode);
	audio_monitor_width_set(main_cfg.audio_monitor_width);
	audio_reverb_set(main_cfg.audio_reverb);
	audio_master_volume_set(main_cfg.audio_master_volume);
	ginput_setkbuzem(main_cfg.input_kbuzem);
	ginput_set2palloc(main_cfg.input_player2alloc);
	cu_mouse_set_enabled((main_cfg.mouse_enable || (main_rom_mouse_auto && !main_rom_mouse_user_override)) ? 1U : 0U);
	cu_mouse_set_scale((uint8)((cu_mouse_get_enabled() && main_cfg.mouse_scale == 0U) ? 1U : main_cfg.mouse_scale));
	cu_mouse_set_hide_host_cursor(main_cfg.mouse_hide_cursor);
	cu_mouse_set_trap_host_cursor(main_cfg.mouse_trap_cursor);
	cu_mouse_set_model(main_cfg.snes_mouse_model);
	main_sd_apply_access();
	main_sd_apply_policy();
	main_interlace_apply_policy();
	main_cfg_apply_virtual_runtime();
	main_apply_rom_peripheral_policy(main_rom_is_uze, main_rom_is_uze ? &main_rom_head : NULL);
	audio_freqscale_ena(main_audio_freqscale);
	textgui_log_set_enabled(main_cfg.display_system_messages);
	textgui_log_set_level(main_cfg.log_verbosity);
	if (!main_headless && main_cfg.controllerdb_path[0] != 0){
		if (strcmp(main_controllerdb_loaded, main_cfg.controllerdb_path) != 0){
			if (ginput_reload_controllerdb_quiet(main_cfg.controllerdb_path) >= 0){
				main_copy_str(main_controllerdb_loaded, sizeof(main_controllerdb_loaded), main_cfg.controllerdb_path);
			}
		}
	}else{
		main_controllerdb_loaded[0] = 0;
	}

	need_reinit = ((curflags == 0U) ||
	               ((curflags & (GUICORE_SMALL | GUICORE_GAMEONLY | GUICORE_NOVSYNC)) !=
	                (flags    & (GUICORE_SMALL | GUICORE_GAMEONLY | GUICORE_NOVSYNC))));
	want_fullscreen = ((flags & GUICORE_FULLSCREEN) != 0U);
	need_fullscreen = ((curflags != 0U) &&
	                   (((curflags & GUICORE_FULLSCREEN) != 0U) != want_fullscreen));

	if (need_reinit){
		if (!guicore_init(flags, main_title)){
			main_exit = TRUE;
			return;
		}
	}else if (need_fullscreen){
		if (!guicore_setfullscreen(want_fullscreen)){
			if (!guicore_init(flags, main_title)){
				main_exit = TRUE;
				return;
			}
		}
	}
	guicore_set_render_path(main_cfg_get_effective_render_path());
	guicore_set_filter_pre_mode(main_cfg.filter_pre_mode);
	guicore_set_filter_scale_mode(main_cfg.filter_scale_mode);
	guicore_set_filter_crt_mode(main_cfg.filter_crt_mode);
	mainui_set_netplay_rollback_window(main_cfg.netplay_rollback_window);
	mainui_set_netplay_input_delay(main_cfg.netplay_input_delay);
	main_apply_netplay_config_runtime();
	remote_roms_set_host(main_cfg.remote_roms_host[0] ? main_cfg.remote_roms_host : "uzenet.us");
	api_server_configure(main_headless || main_cli_api_port || main_cfg.api_server,
	                     main_cli_api_port ? main_cli_api_port : main_cfg.api_server_port);
	web_server_configure(!main_headless && main_cfg.api_server, WEB_SERVER_DEFAULT_PORT, api_server_get_port());
#ifdef ENABLE_VCAP
	avconv_set_filename(main_cfg.video_dump_file);
	avconv_set_autoinc(main_cfg.video_dump_autoinc);
	avconv_set_omit_messages(main_cfg.video_dump_omit_messages);
#endif
#ifdef ENABLE_MICROUI
	main_copy_str(main_gui_theme_name, sizeof(main_gui_theme_name), main_cfg.gui_theme_name);
	main_copy_str(main_gui_theme_file, sizeof(main_gui_theme_file), main_cfg.gui_theme_file);
	if (!main_headless){ main_cfg_apply_gui_runtime(); }
#endif
	cheats_set_master_enabled(main_cfg.cheats_enabled);
	cheats_set_autoloadsave(main_cfg.cheats_autoloadsave);
	cu_mic_set_host_device((main_cli_mic_device != NULL) ? main_cli_mic_device : main_cfg.mic_device);
	cu_mic_set_wav_path((main_cli_mic_wav != NULL) ? main_cli_mic_wav : main_cfg.mic_wav_path);
	cu_mic_set_source((cu_mic_source_t)((main_cli_mic_source >= 0) ? (auint)main_cli_mic_source : main_cfg.mic_source));
	cu_mic_set_ptt_only((main_cli_mic_ptt >= 0) ? (main_cli_mic_ptt != 0) : main_cfg.mic_ptt_only);
	cu_mic_set_vad_enabled(main_cfg.mic_vad_enabled);
	cu_mic_set_gain_pct(main_cfg.mic_gain_pct);
	main_cfg_capture_runtime();
}

static void main_cfg_apply_runtime_pending(void)
{
	if (!main_runtime_apply_pending){
		return;
	}
	main_runtime_apply_pending = FALSE;
	main_cfg_apply_runtime();
}

static void main_recent_rom_add(char const* path)
{
	auint i;
	auint j;
	if ((path == NULL) || (path[0] == 0)){
		return;
	}
	if (main_cfg.recent_roms_frozen){
		return;
	}
	for (i = 0U; i < MAINUI_RECENT_ROMS; i++){
		if (strcmp(main_cfg.recent_roms[i], path) == 0){
			for (j = i; j > 0U; j--){
				strncpy(main_cfg.recent_roms[j], main_cfg.recent_roms[j - 1U], APPCFG_PATH_MAX - 1U);
				main_cfg.recent_roms[j][APPCFG_PATH_MAX - 1U] = 0;
			}
			strncpy(main_cfg.recent_roms[0], path, APPCFG_PATH_MAX - 1U);
			main_cfg.recent_roms[0][APPCFG_PATH_MAX - 1U] = 0;
			main_cfg_save_immediate();
			return;
		}
	}
	for (i = MAINUI_RECENT_ROMS - 1U; i > 0U; i--){
		strncpy(main_cfg.recent_roms[i], main_cfg.recent_roms[i - 1U], APPCFG_PATH_MAX - 1U);
		main_cfg.recent_roms[i][APPCFG_PATH_MAX - 1U] = 0;
	}
	strncpy(main_cfg.recent_roms[0], path, APPCFG_PATH_MAX - 1U);
	main_cfg.recent_roms[0][APPCFG_PATH_MAX - 1U] = 0;
	main_cfg_save_immediate();
}

static void main_recent_rom_clear(void)
{
	memset(main_cfg.recent_roms, 0, sizeof(main_cfg.recent_roms));
	main_cfg_save_immediate();
}

static boole main_netplay_player_is_owned(uint32 mask, auint logical_player);

static auint CU_UNUSED_FN main_netplay_player_index(auint player_one_based)
{
	if (player_one_based <= 1U){
		return 0U;
	}
	if (player_one_based > ROLLBACK_MAX_PLAYERS){
		return (ROLLBACK_MAX_PLAYERS - 1U);
	}
	return player_one_based - 1U;
}

static void main_netplay_map_logical_player(auint logical_player, auint *port, auint *slot)
{
	auint lp = logical_player;
	if (port != NULL){
		*port = lp & 1U;
	}
	if (slot != NULL){
		*slot = (lp >> 1U);
	}
}

static void main_netplay_map_local_pad(auint pad_index, auint *port, auint *slot)
{
	auint p = pad_index;
	if (port != NULL){
		*port = p & 1U;
	}
	if (slot != NULL){
		*slot = (p >> 1U);
	}
}

static auint main_netplay_port_slot_to_logical(auint port, auint slot)
{
	return ((slot & 0x3U) << 1U) | (port & 0x1U);
}

static auint main_netplay_device_event_target_frame(void)
{
	auint delay = main_np_input_delay;
	if (delay == 0U){
		delay = 1U;
	}
	return main_np_frame + delay;
}

static boole main_netplay_submit_device_event(rollback_device_event_t const *ev, auint frame)
{
	rollback_device_event_t tmp;
	if (ev == NULL){
		return FALSE;
	}
	tmp = *ev;
	if (tmp.seq == 0U){
		tmp.seq = main_np_dev_event_seq++;
		if (main_np_dev_event_seq == 0U){
			main_np_dev_event_seq = 1U;
		}
	}
	(void)rollback_submit_local_device_event(frame, &tmp);
	(void)netplay_send_device_event(frame, &tmp);
	return TRUE;
}

static boole main_netplay_submit_tap_select(auint port, auint slot)
{
	rollback_device_event_t ev;
	auint logical;
	auint target_frame;

	if ((!main_np_session_active) || (!netplay_is_connected())){
		return FALSE;
	}
	if ((port >= 2U) || (slot >= 4U)){
		return TRUE;
	}
	logical = main_netplay_port_slot_to_logical(port, slot);
	if (!main_netplay_player_is_owned(main_np_local_mask, logical)){
		return TRUE;
	}
	memset(&ev, 0, sizeof(ev));
	ev.type = ROLLBACK_DEV_EVT_TAP_SELECT;
	ev.port = (uint8)port;
	ev.slot = (uint8)slot;
	ev.len = 1U;
	ev.data[0] = (uint8)(slot & 0x03U);
	target_frame = main_netplay_device_event_target_frame();
	(void)main_netplay_submit_device_event(&ev, target_frame);
	return TRUE;
}

static boole main_netplay_submit_tap_probe(auint port)
{
	rollback_device_event_t ev;
	auint slot;
	auint logical;
	auint target_frame;

	if ((!main_np_session_active) || (!netplay_is_connected())){
		return FALSE;
	}
	if (port >= 2U){
		return TRUE;
	}
	slot = cu_multitap_get_active_slot(port) & 0x03U;
	logical = main_netplay_port_slot_to_logical(port, slot);
	if (!main_netplay_player_is_owned(main_np_local_mask, logical)){
		return TRUE;
	}
	memset(&ev, 0, sizeof(ev));
	ev.type = ROLLBACK_DEV_EVT_TAP_PROBE;
	ev.port = (uint8)port;
	ev.slot = (uint8)slot;
	target_frame = main_netplay_device_event_target_frame();
	(void)main_netplay_submit_device_event(&ev, target_frame);
	return TRUE;
}

static boole main_netplay_kbd_enqueue_hook(auint port, uint8 value)
{
	rollback_device_event_t ev;
	auint slot;
	auint logical;
	auint target_frame;

	if ((!main_np_session_active) || (!netplay_is_connected())){
		return FALSE;
	}
	if (port >= 2U){
		return TRUE;
	}
	slot = cu_multitap_get_active_slot(port);
	logical = main_netplay_port_slot_to_logical(port, slot);
	if (!main_netplay_player_is_owned(main_np_local_mask, logical)){
		return TRUE;
	}
	memset(&ev, 0, sizeof(ev));
	ev.type = ROLLBACK_DEV_EVT_KBD_BYTES;
	ev.port = (uint8)port;
	ev.slot = (uint8)slot;
	ev.len = 1U;
	ev.data[0] = value;
	target_frame = main_netplay_device_event_target_frame();
	(void)main_netplay_submit_device_event(&ev, target_frame);
	return TRUE;
}

static void main_netplay_capture_physical_inputs(void)
{
	auint i;
	for (i = 0U; i < ROLLBACK_MAX_PLAYERS; i++){
		auint port;
		auint slot;
		main_netplay_map_local_pad(i, &port, &slot);
		main_np_physical_buttons[i] = 0U;
		(void)cu_ctr_getslot_packet_state(port, slot, &(main_np_physical_buttons[i]), NULL);
	}
}

static void main_netplay_restore_physical_inputs(void)
{
	auint i;
	cu_ctr_clear_packet_overrides();
	for (i = 0U; i < ROLLBACK_MAX_PLAYERS; i++){
		auint port;
		auint slot;
		main_netplay_map_local_pad(i, &port, &slot);
		cu_ctr_setsnes_slot(port, slot, main_np_physical_buttons[i]);
	}
}


static uint32 main_netplay_active_mask(auint max_players)
{
	if (max_players == 0U){
		return 0U;
	}
	if (max_players >= 32U){
		return 0xFFFFFFFFUL;
	}
	return (((uint32)1UL << max_players) - 1UL);
}

static uint32 main_netplay_mask_from_player(auint player_one_based)
{
	if ((player_one_based == 0U) || (player_one_based > 32U)){
		return 0U;
	}
	return ((uint32)1UL << (player_one_based - 1U));
}

static auint main_netplay_first_player_from_mask(uint32 mask, auint max_players)
{
	auint i;
	uint32 active = main_netplay_active_mask(max_players);
	mask &= active;
	for (i = 0U; i < max_players; i++){
		if ((mask & ((uint32)1UL << i)) != 0U){
			return i;
		}
	}
	return 0U;
}

static boole main_netplay_player_is_owned(uint32 mask, auint logical_player)
{
	return ((mask & ((uint32)1UL << logical_player)) != 0U);
}

static boole main_netplay_cheats_blocked(void)
{
	netplay_status_t st;
	if (main_rpl_active()){ return TRUE; }
	netplay_get_status(&st);
	return st.enabled ? TRUE : FALSE;
}

static void main_netplay_runtime_reset(void)
{
	auint i;
	main_rec_close(); /* While rollback still has the last inputs */
	rollback_reset();
	savestate_checkpoint_clear();
	main_np_hash_reset();
	main_np_session_active = FALSE;
	main_np_last_predicted = FALSE;
	main_np_last_stalled = FALSE;
	main_np_quiet_shown = FALSE;
	main_np_last_resim = FALSE;
	main_np_frame = 0U;
	main_np_local_player = 0U;
	main_np_remote_player = 1U;
	main_np_local_mask = 0x00000001UL;
	main_np_remote_mask = 0x00000002UL;
	main_np_active_mask = 0x00000003UL;
	for (i = 0U; i < ROLLBACK_MAX_PLAYERS; i++){
		main_np_local_pad_map[i] = i;
		main_np_physical_buttons[i] = 0U;
		main_np_local_next[i] = 0U;
	}
	main_np_resim_from = 0U;
	main_np_resim_to = 0U;
	main_np_dev_event_seq = 1U;
}

static void main_netplay_put_u32(uint8 *dst, uint32 value)
{
	dst[0] = (uint8)(value >> 24); dst[1] = (uint8)(value >> 16); dst[2] = (uint8)(value >> 8); dst[3] = (uint8)value;
}

static uint32 main_netplay_get_u32(uint8 const *src)
{
	return ((uint32)src[0] << 24) | ((uint32)src[1] << 16) | ((uint32)src[2] << 8) | (uint32)src[3];
}

/* Start state: EEPROM, then random seed, SPI RAM banks, resident bootloader
** and the SD timing model as big-endian words. */
#define MAIN_NP_START_WORDS 2048U
/* SD card: file count, the game's name on the card, then the files' ids */
#define MAIN_NP_START_SD    2112U
#if (MAIN_NP_START_SD + 16U + (CU_VFAT_SHARE_MAX * CU_VFAT_SHARE_ID)) > NETPLAY_START_STATE_SIZE
#error "NETPLAY_START_STATE_SIZE is too small"
#endif
#if (CU_VFAT_SHARE_MAX / 8U) != NETPLAY_START_REPLY_SIZE
#error "NETPLAY_START_REPLY_SIZE must match CU_VFAT_SHARE_MAX"
#endif

void main_netplay_start_state_save(uint8 *dst)
{
	cu_spisd_model_t const *sd = cu_spisd_model_get();
	uint32 words[13];
	auint i;
	words[0] = ((uint32)rand() << 16) ^ (uint32)rand() ^ (uint32)time(NULL);
	words[1] = cu_spir_get_state()->size / 65536U;
	words[2] = (main_cfg.resident_bootloader_enable ? 1U : 0U) | ((uint32)main_active_bootloader_version() << 8);
	words[3] = sd->preset;
	words[4] = sd->init_ms;
	words[5] = sd->cmd_wait_bytes;
	words[6] = sd->read_wait_bytes;
	words[7] = sd->write_busy_ms;
	words[8] = sd->cs_high_ms;
	words[9] = sd->init_min_byte_cycles;
	words[10] = sd->init_max_byte_cycles;
	/* The host's fuses and lock bits: a guest's own --fuse settings must not
	** change the shared machine. */
	words[11] = 0U;
	for (i = 0U; i < 4U; i++){ words[11] |= (uint32)cu_avr_fuse_get(i) << (i * 8U); }
	words[12] = 1U; /* words[11] is valid */
	memset(dst, 0, NETPLAY_START_STATE_SIZE);
	memcpy(dst, cu_avr_get_state()->eepr, 2048U);
	for (i = 0U; i < 13U; i++){ main_netplay_put_u32(dst + MAIN_NP_START_WORDS + (i * 4U), words[i]); }
	main_netplay_put_u32(dst + MAIN_NP_START_SD, (uint32)cu_vfat_share_scan(dst + MAIN_NP_START_SD + 16U));
	cu_vfat_tofat(filesys_getleaf(), dst + MAIN_NP_START_SD + 4U);
}

char const* main_netplay_start_state_load(uint8 const *src, boole is_host, uint8 *reply)
{
	uint32 banks = main_netplay_get_u32(src + MAIN_NP_START_WORDS + 4U);
	uint32 files = main_netplay_get_u32(src + MAIN_NP_START_SD);
	if ((banks > (MAX_SPI_RAM_SIZE / 65536U)) || ((banks & (banks - 1U)) != 0U)){ return "unsupported SPI RAM size"; }
	if (files > CU_VFAT_SHARE_MAX){ return "invalid SD card list"; }
	if (!is_host){
		cu_vfat_share_match(src + MAIN_NP_START_SD + 16U, (auint)files, reply);
		memcpy(main_np_rec_reply, reply, NETPLAY_START_REPLY_SIZE);
	}
	memcpy(main_np_start_state, src, sizeof(main_np_start_state));
	main_np_start_valid = TRUE;
	return NULL;
}

void main_netplay_start_state_reply(uint8 const *reply)
{
	cu_vfat_share_accept(reply);
	memcpy(main_np_rec_reply, reply, NETPLAY_START_REPLY_SIZE);
}

static void main_netplay_sd_notice(void)
{
	char name[64];
	auint n = cu_vfat_share_hidden(name, sizeof(name));
	if (n == 0U){ return; }
	print_info("Netplay: %u SD card file(s) the other player does not have are hidden (%s).\n", (unsigned)n, name);
	if (n == 1U){ main_system_alert("SD FILE ONLY YOU HAVE IS HIDDEN: %s", name); }
	else{         main_system_alert("%u SD FILES ONLY YOU HAVE ARE HIDDEN: %s...", (unsigned)n, name); }
}

static void main_netplay_apply_start_state(void)
{
	uint8 const *w = &(main_np_start_state[MAIN_NP_START_WORDS]);
	cu_spisd_model_t sd;
	memcpy(cu_avr_get_state()->eepr, main_np_start_state, 2048U);
	cu_avr_get_state()->wd_seed = main_netplay_get_u32(w);
	cu_spir_set_size((auint)main_netplay_get_u32(w + 4U));
	sd.preset = main_netplay_get_u32(w + 12U);
	sd.init_ms = main_netplay_get_u32(w + 16U);
	sd.cmd_wait_bytes = main_netplay_get_u32(w + 20U);
	sd.read_wait_bytes = main_netplay_get_u32(w + 24U);
	sd.write_busy_ms = main_netplay_get_u32(w + 28U);
	sd.cs_high_ms = main_netplay_get_u32(w + 32U);
	sd.init_min_byte_cycles = main_netplay_get_u32(w + 36U);
	sd.init_max_byte_cycles = main_netplay_get_u32(w + 40U);
	cu_spisd_model_set(&sd);
	if (main_netplay_get_u32(w + 48U) == 1U){
		/* Both peers apply the host's fuses right after the same reset, so
		** the reset vector follows them identically on each side. */
		uint32 f = main_netplay_get_u32(w + 44U);
		uint8 bytes[4];
		auint i;
		for (i = 0U; i < 4U; i++){ bytes[i] = (uint8)(f >> (i * 8U)); }
		cu_avr_fuse_set_all(&bytes[0]);
		cu_avr_get_state()->pc = cu_avr_reset_vector();
	}
}

static void main_netplay_sync_reset_start_state(boole is_host)
{
	/* The reset below builds the same SD card on both sides. */
	if (main_np_start_valid){ cu_vfat_share_set(TRUE, &(main_np_start_state[MAIN_NP_START_SD + 4U])); }
	if (main_loaded_rom_path[0] != 0){
		/* Load with the host's bootloader choice, keeping the saved one. */
		boole resident = main_cfg.resident_bootloader_enable;
		auint resident_ver = main_cfg.resident_bootloader_version;
		int   cli_ver = main_cli_bootloader_version;
		if (main_np_start_valid){
			uint32 w2 = main_netplay_get_u32(&(main_np_start_state[MAIN_NP_START_WORDS + 8U]));
			auint np_ver = (auint)((w2 >> 8) & 0xFFU);
			main_cfg.resident_bootloader_enable = (w2 & 1U) ? TRUE : FALSE;
			if (np_ver == CU_BOOTLOADER_VERSION_V5 || np_ver == CU_BOOTLOADER_VERSION_V6){
				main_cfg.resident_bootloader_version = np_ver;
				main_cli_bootloader_version = 0;
			}
		}
		(void)main_load_rom_file_internal(main_loaded_rom_path);
		main_cfg.resident_bootloader_enable = resident;
		main_cfg.resident_bootloader_version = resident_ver;
		main_cli_bootloader_version = cli_ver;
	}else{
		if (main_peepch || cu_avr_eeprom_ischanged(TRUE)){
			if (!main_input_private_storage){ eepdump_save(&(cu_avr_get_state()->eepr[0])); }
			main_peepch = FALSE;
		}
		main_avr_reset();
		main_netplay_runtime_reset();
		main_t5_cc = cu_avr_getcycle();
		audio_reset();
		textgui_reset();
		main_ispause = FALSE;
		main_isadvfr = FALSE;
#ifdef ENABLE_DEBUGGER
		mainui_debug_nav_clear();
#endif
	}
	/* Games seed their random numbers from the watchdog at boot. Loading picks
	** that seed with the host's own rand(), which peers cannot agree on. */
	cu_avr_get_state()->wd_seed = main_rom_head.crc32;
	main_np_rec_start_valid = main_np_start_valid;
	if (main_np_start_valid){
		memcpy(main_np_rec_start, main_np_start_state, NETPLAY_START_STATE_SIZE);
		main_netplay_apply_start_state();
		main_np_start_valid = FALSE;
		/* A guest plays on the host's EEPROM: its own save must survive. */
		if (!is_host){ main_input_private_storage = TRUE; }
	}
	/* A reset keeps RAM contents, which are whatever each peer ran before. */
	memset(cu_avr_get_state()->sram, 0, sizeof(cu_avr_get_state()->sram));
	if (cu_spir_get_state()->ram != NULL){
		memset(cu_spir_get_state()->ram, 0, cu_spir_get_state()->alloc_bytes);
	}
	print_message("Netplay: synchronized reset to ROM start.\n");
}

static void main_netplay_session_begin(netplay_status_t const* st)
{
	auint peer_player;
	auint i;

	uint32 active_mask;
	main_netplay_runtime_reset();
	main_np_session_active = TRUE;
	main_np_is_host = (st->mode == NETPLAY_MODE_SERVER) ? TRUE : FALSE;
	active_mask = main_netplay_active_mask((st->max_players == 0U) ? 1U : st->max_players);
	main_np_active_mask = active_mask;
	main_np_local_mask = st->local_player_mask;
	if (main_np_local_mask == 0U){
		main_np_local_mask = main_netplay_mask_from_player((st->local_player != 0U) ? st->local_player : 1U);
	}
	main_np_local_mask &= active_mask;
	if (main_np_local_mask == 0U){
		main_np_local_mask = 1UL;
	}
	main_np_remote_mask = st->peer_player_mask;
	if (main_np_remote_mask == 0U){
		peer_player = (st->peer_player != 0U) ? st->peer_player : ((st->local_player == 1U) ? 2U : 1U);
		main_np_remote_mask = main_netplay_mask_from_player(peer_player);
	}
	main_np_remote_mask &= active_mask;
	if (main_np_remote_mask == 0U){
		main_np_remote_mask = (active_mask & (~main_np_local_mask));
	}
	main_np_local_player = main_netplay_first_player_from_mask(main_np_local_mask, st->max_players ? st->max_players : 1U);
	main_np_remote_player = main_netplay_first_player_from_mask(main_np_remote_mask, st->max_players ? st->max_players : 1U);
	for (i = 0U; i < ROLLBACK_MAX_PLAYERS; i++){
		main_np_local_pad_map[i] = i;
		if (st->lobby_seat_map_valid && (i < st->max_players) && (((st->local_player_mask >> i) & 1U) != 0U)){
			main_np_local_pad_map[i] = st->lobby_seat_pad_index[i];
		}
		if ((active_mask & ((uint32)1UL << i)) != 0U){
			auint delay_frame;
			rollback_seed_remote_input(i, 0U);
			if (main_netplay_player_is_owned(main_np_local_mask, i)){
				for (delay_frame = 0U; delay_frame < main_np_input_delay; delay_frame++){
					rollback_submit_local_input(delay_frame, i, 0U);
				}
			}
		}
	}
	if (st->max_players > ROLLBACK_MAX_PLAYERS){
		print_message("Netplay: gameplay sync currently clamps to %u players.\n", (unsigned)ROLLBACK_MAX_PLAYERS);
	}
	print_message("Netplay: gameplay input sync active (local mask %08X, peer mask %08X).\n",
			(unsigned)main_np_local_mask,
			(unsigned)main_np_remote_mask);
	main_system_alert("NETPLAY SESSION STARTED");
	main_netplay_sd_notice();
	main_rec_open(st);
}

static void main_netplay_sync_runtime_state(void)
{
	netplay_status_t st;
	boole active;

	netplay_get_status(&st);
	active = st.enabled && st.connected && st.compat_ok && st.session_started;
	if (active){
		if (!main_np_session_active){
			main_netplay_sync_reset_start_state(st.mode == NETPLAY_MODE_SERVER);
			netplay_get_status(&st);
			main_netplay_session_begin(&st);
		}
	}else if (main_np_session_active){
		print_message("Netplay: gameplay input sync stopped.\n");
		main_system_alert("NETPLAY SESSION STOPPED");
		cu_vfat_share_set(FALSE, NULL); /* From the next reset on */
		main_netplay_runtime_reset();
	}
}

static void main_netplay_apply_device_event(rollback_device_event_t const *ev)
{
	switch (ev->type){
		case ROLLBACK_DEV_EVT_TAP_SELECT:
			if ((ev->port < 2U) && (ev->len >= 1U)){
				cu_multitap_set_active_slot(ev->port, (auint)(ev->data[0] & 0x03U));
				cu_multitap_touch_activity(ev->port, cu_avr_getcycle());
			}
			break;
		case ROLLBACK_DEV_EVT_TAP_PROBE:
			if (ev->port < 2U){
				cu_multitap_set_probe_pending(ev->port, 1U);
				cu_multitap_touch_activity(ev->port, cu_avr_getcycle());
			}
			break;
		case ROLLBACK_DEV_EVT_KBD_BYTES:
			if (ev->port < 2U){
				auint bi;
				for (bi = 0U; bi < ev->len && bi < ROLLBACK_DEVICE_EVENT_DATA_MAX; ++bi){
					cu_kbd_debug_enqueue_port_byte(ev->port, ev->data[bi]);
				}
			}
			break;
		default:
			break;
	}
}

static void main_netplay_apply_frame_inputs(auint frame)
{
	auint player;
	auint buttons;
	auint port;
	auint slot;
	auint ev_count = 0U;
	auint ei;
	boole predicted;
	rollback_device_event_t events[ROLLBACK_DEVICE_EVENTS_PER_FRAME];
	main_input_trace_ctx_valid = TRUE;
	main_input_trace_ctx_frame = frame;
	main_input_trace_ctx_phase = "APPLY";

	for (player = 0U; player < ROLLBACK_MAX_PLAYERS; player++){
		auint bits = 16U;
		main_netplay_map_logical_player(player, &port, &slot);
		(void)cu_ctr_getslot_packet_format(port, slot, &bits);
		if (rollback_get_buttons(frame, player, &buttons, &predicted)){
			cu_ctr_setslot_packet_override(port, slot, TRUE, buttons, bits);
			cu_ctr_setsnes_slot(port, slot, buttons);
		}else{
			cu_ctr_setslot_packet_override(port, slot, TRUE, 0U, bits);
			cu_ctr_setsnes_slot(port, slot, 0U);
		}
	}
	if (rollback_get_device_events(frame, events, ROLLBACK_DEVICE_EVENTS_PER_FRAME, &ev_count)){
		for (ei = 0U; ei < ev_count; ++ei){
			main_input_trace_log_device_event(frame, &(events[ei]), "APPLY");
			main_netplay_apply_device_event(&(events[ei]));
		}
	}
	main_input_trace_log_frame_summary(frame, "APPLY");
	main_input_trace_ctx_valid = FALSE;
}

static void main_netplay_audio_resync(void)
{
	/*
	** Netplay rollback can restore an older savestate and resimulate from there,
	** but audio already queued toward SDL is not rollback-safe: we don't know how
	** much of that queue the host has already consumed, so trying to "undo" or
	** splice old samples is more likely to cause drift or duplication. Instead we
	** discard pending emulator-side audio at rollback / stall boundaries and let
	** fresh audio start from the corrected emulated state.
	*/
	audio_flush();
}

static void main_netplay_resim_to_current(void)
{
	auint correction_frame;
	auint loaded_frame;
	auint frame;
#ifdef ENABLE_DEBUGGER
	auint break_addr;
#endif

	if (!main_np_session_active){
		return;
	}
	if (!rollback_has_pending_correction()){
		main_np_last_resim = FALSE;
		return;
	}

	correction_frame = rollback_get_pending_correction_frame();
	if (!savestate_checkpoint_restore_at_or_before(correction_frame, &loaded_frame)){
		rollback_clear_pending_correction();
		print_message("Netplay: correction at frame %u ignored (no checkpoint).\n", (unsigned)correction_frame);
		main_np_last_resim = FALSE;
		return;
	}

	rollback_clear_pending_correction();
	main_np_last_resim = TRUE;
	main_np_resim_from = loaded_frame;
	main_np_hash_forget_from(loaded_frame);
	main_res_rollback(loaded_frame);
	main_np_resim_to = main_np_frame;
	main_netplay_audio_resync();
	print_message("Netplay: rollback correction, resim %u..%u.\n",
			(unsigned)loaded_frame,
			(unsigned)((main_np_frame == 0U) ? 0U : (main_np_frame - 1U)));

	for (frame = loaded_frame; frame < main_np_frame; frame++){
		rollback_prepare_t prep;
		rollback_process_remote_queue();
		rollback_prepare_frame(frame, &prep);
		if (prep.stall){
			main_np_last_stalled = TRUE;
			break;
		}
		savestate_checkpoint_capture(frame);
		main_np_hash_capture(frame);
		main_netplay_apply_frame_inputs(frame);
		if (!main_netplay_cheats_blocked()){ cheats_apply(); }
		main_np_run_frame = frame;
		cu_avr_flash_rd_resume();  /* SPM fuse / signature read in progress */
		(void)frame_run(TRUE, FALSE);
		cu_avr_flash_rd_suspend(); /* Real Code ROM between frames */
#ifdef ENABLE_DEBUGGER
		if (frame_breakpoint_hit(TRUE, &break_addr)){
			main_dbg_break_hit = TRUE;
			main_dbg_break_addr = break_addr;
			main_ispause = TRUE;
			main_isadvfr = FALSE;
			if ((!cu_avr_temp_break_get(NULL)) && (!cu_avr_debug_step_active())){
				mainui_debug_run_status_set("Idle.");
			}
			break;
		}
#endif
	}
}

/* The other player went silent (a dropped connection): say who the match is
** waiting for and how long it still waits, every 5 s and each of the last 5,
** and when they are back. */
static void main_netplay_quiet_tick(void)
{
	char name[NETPLAY_LOBBY_NAME_LEN + 1U];
	auint quiet = netplay_peer_quiet_ms(name, sizeof(name));
	if (quiet != 0U){
		auint wait = netplay_rejoin_wait_ms();
		auint left = (wait > quiet) ? ((wait - quiet + 999U) / 1000U) : 0U;
		if ((!main_np_quiet_shown) || ((left != main_np_quiet_last_s) && (((left % 5U) == 0U) || (left < 5U)))){
			main_system_alert("WAITING FOR %s... %u S", name, (unsigned)left);
			main_np_quiet_last_s = left;
		}
		main_np_quiet_shown = TRUE;
	}else if (main_np_quiet_shown){
		main_np_quiet_shown = FALSE;
		main_system_alert("%s IS BACK", name);
	}
}

static boole main_netplay_prepare_live_frame(void)
{
	rollback_prepare_t prep;
	auint raw_buttons[ROLLBACK_MAX_PLAYERS];
	auint local_buttons = 0U;
	boole sent = FALSE;
	auint i;

	for (i = 0U; i < ROLLBACK_MAX_PLAYERS; i++){
		raw_buttons[i] = main_np_physical_buttons[i];
	}

	main_netplay_quiet_tick();
	main_netplay_resim_to_current();
	rollback_process_remote_queue();

	for (i = 0U; i < ROLLBACK_MAX_PLAYERS; i++){
		uint32 bit = ((uint32)1UL << i);
		if ((main_np_active_mask & bit) == 0U){
			rollback_submit_local_input(main_np_frame, i, 0U);
			continue;
		}
		if (main_netplay_player_is_owned(main_np_local_mask, i)){
			auint pad = main_np_local_pad_map[i];
			auint target_frame = main_np_frame + main_np_input_delay;
			if (pad >= ROLLBACK_MAX_PLAYERS){
				pad = i;
			}
			/* Every frame's input is sent once, in order, and never changes: the
			** peer may have played it. Waiting adds no frame, so nothing is sent. */
			while (main_np_local_next[i] <= target_frame){
				boole predicted = FALSE;
				if ((!rollback_get_buttons(main_np_local_next[i], i, &local_buttons, &predicted)) || predicted){
					local_buttons = raw_buttons[pad];
					rollback_submit_local_input(main_np_local_next[i], i, local_buttons);
				}
				(void)netplay_send_input(main_np_local_next[i], i, local_buttons);
				main_np_local_next[i]++;
				sent = TRUE;
			}
		}else if ((main_np_remote_mask & bit) == 0U){
			rollback_submit_local_input(main_np_frame, i, 0U);
		}
	}

	if (!sent){ netplay_resend_inputs(); }
	rollback_process_remote_queue();
	rollback_prepare_frame(main_np_frame, &prep);
	main_np_last_predicted = prep.predicted_any;
	if (prep.stall && (!main_np_last_stalled)){
		/*
		** Flush only on stall entry. Once one peer is forced to wait, any audio it
		** already queued locally is liable to trail behind the corrected gameplay
		** timeline after the wait clears. Re-flushing every stalled frame would only
		** add needless churn, so the transition into stall is the right barrier.
		*/
		main_netplay_audio_resync();
		print_message("Netplay: waiting for input mask %08X at frame %u.\n",
				(unsigned)prep.missing_mask,
				(unsigned)main_np_frame);
	}
	main_np_last_stalled = prep.stall;
	if (prep.stall){
		return FALSE;
	}

	savestate_checkpoint_capture(main_np_frame);
	if (main_np_repair_pending && (main_np_repair_frame <= main_np_frame)){
		auint loaded;
		if ((savestate_checkpoint_sync_patch(main_np_repair_frame, main_np_repair_data, main_np_repair_size) == 0U) &&
		    ((main_np_repair_frame < main_np_frame) || savestate_checkpoint_restore_at_or_before(main_np_frame, &loaded))){
			if (main_np_repair_frame < main_np_frame){ rollback_force_correction(main_np_repair_frame); }
			main_rec_repair(main_np_repair_frame, main_np_repair_data, main_np_repair_size);
			main_np_repair_done(main_np_repair_frame);
		}else{
			main_np_repair_failed();
		}
	}
	main_np_hash_capture(main_np_frame);
	main_np_hash_send_final();
	main_netplay_apply_frame_inputs(main_np_frame);
	main_np_run_frame = main_np_frame;
	main_rec_tick();
	main_res_tick();
	return TRUE;
}

/*
** Match replays. Recording: from the synchronized reset on, every frame whose
** inputs are final (no longer guessed) goes to replays/, with the host's
** fingerprints and any repair this side took. Playback: the same reset from
** the recorded start state, then the recorded inputs in place of the pads.
*/
#define MAIN_REC_DIR        "replays"
#define MAIN_REC_MIN_FRAMES 300U /* Shorter matches (5 s) are not kept */
static FILE                  *main_rec_file = NULL;
static char                   main_rec_path[APPCFG_PATH_MAX + 96U];
static match_replay_encoder_t main_rec_enc;
static match_replay_buf_t     main_rec_buf;
static auint                  main_rec_next = 0U;      /* the next frame to write */
static auint                  main_rec_last_hash = 0U;
static boole                  main_rec_failed = FALSE;
/* The same records stream to spectators while the host plays a public match. */
static boole                  main_rec_on = FALSE;     /* recording: to a file, the stream, or both */
static boole                  main_rec_streaming = FALSE;
static auint                  main_rec_streamed = 0U;  /* bytes of main_rec_buf streamed */
static auint                  main_rec_flushed = 0U;   /* frame of the last flush for the stream */
#define MAIN_REC_STREAM_FLUSH 15U                      /* frames spectators may wait for */

static void main_rec_write(boole all)
{
	if ((!main_rec_on) || (main_rec_buf.size == 0U)){ return; }
	if (main_rec_streaming && (main_rec_buf.size > main_rec_streamed)){
		netplay_stream_add(main_rec_buf.data + main_rec_streamed, main_rec_buf.size - main_rec_streamed);
		main_rec_streamed = main_rec_buf.size;
	}
	if (main_rec_file == NULL){
		match_replay_buf_clear(&main_rec_buf);
		main_rec_streamed = 0U;
		return;
	}
	if ((!all) && (main_rec_buf.size < 16384U)){ return; }
	if (main_rec_buf.failed || (fwrite(main_rec_buf.data, 1U, main_rec_buf.size, main_rec_file) != main_rec_buf.size)){
		if (!main_rec_failed){ main_system_error("COULD NOT SAVE THE MATCH REPLAY"); }
		main_rec_failed = TRUE;
	}
	match_replay_buf_clear(&main_rec_buf);
	main_rec_streamed = 0U;
}

static void main_rec_open(netplay_status_t const *st)
{
	match_replay_header_t h;
	uint8 header[MATCH_REPLAY_HEADER_SIZE];
	char stem[48];
	char stamp[32];
	time_t now = time(NULL);
	struct tm *tmv = localtime(&now);
	auint i, j = 0U;
	boole save;
	if (!main_np_rec_start_valid){ return; }
	main_res_begin(st);
	main_rec_streaming = netplay_stream_begin(main_cfg.allow_spectators);
	save = main_cfg.save_match_replays;
	if ((!save) && (!main_rec_streaming)){ return; }
	memset(&h, 0, sizeof(h));
	snprintf(h.emu_version, sizeof(h.emu_version), "%s", netplay_version_name());
	(void)main_get_loaded_rom_info(&h.rom_crc, &h.rom_size, h.rom_name, sizeof(h.rom_name), NULL);
	h.players = ((st->max_players == 0U) || (st->max_players > MATCH_REPLAY_PLAYERS)) ? 2U : st->max_players;
	h.recorder_mask = main_np_local_mask;
	h.start_time = (uint32)now;
	for (i = 0U; i < MATCH_REPLAY_PLAYERS; i++){
		auint port, slot, bits = 16U;
		char const *name = main_netplay_player_is_owned(main_np_local_mask, i) ? st->local_name :
		                   main_netplay_player_is_owned(main_np_remote_mask, i) ? st->peer_name : "";
		snprintf(h.names[i], sizeof(h.names[i]), "%s", name);
		main_netplay_map_logical_player(i, &port, &slot);
		(void)cu_ctr_getslot_packet_format(port, slot, &bits);
		h.packet_bits[i] = (uint8)((bits == 32U) ? 32U : 16U);
	}
	memcpy(h.start_state, main_np_rec_start, NETPLAY_START_STATE_SIZE);
	memcpy(h.start_reply, main_np_rec_reply, NETPLAY_START_REPLY_SIZE);
	/* replays/GAME_2026-12-13_201500.cmr */
	for (i = 0U; (main_rom_name[i] != 0) && (j < (sizeof(stem) - 1U)); i++){
		char c = main_rom_name[i];
		if (c == '.'){ break; }
		stem[j++] = (isalnum((unsigned char)c) || (c == '-')) ? c : '_';
	}
	stem[j] = 0;
	if (j == 0U){ strcpy(stem, "match"); }
	if ((tmv == NULL) || (strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H%M%S", tmv) == 0U)){ snprintf(stamp, sizeof(stamp), "%lu", (unsigned long)now); }
	if (save){
		if (!main_mkdirs(MAIN_REC_DIR)){
			main_system_error("COULD NOT MAKE THE REPLAYS FOLDER");
		}else{
			snprintf(main_rec_path, sizeof(main_rec_path), "%s/%s_%s%s", MAIN_REC_DIR, stem, stamp, MATCH_REPLAY_EXT);
			main_rec_file = fopen(main_rec_path, "wb");
			if (main_rec_file == NULL){ main_system_error("COULD NOT SAVE THE MATCH REPLAY"); }
		}
	}
	if ((main_rec_file == NULL) && (!main_rec_streaming)){ return; }
	match_replay_header_encode(&h, header);
	match_replay_buf_clear(&main_rec_buf);
	match_replay_buf_add(&main_rec_buf, header, sizeof(header));
	match_replay_encode_begin(&main_rec_enc, h.players);
	main_rec_on = TRUE;
	main_rec_streamed = 0U;
	main_rec_flushed = 0U;
	main_rec_next = 0U;
	main_rec_last_hash = 0U;
	main_rec_failed = FALSE;
	if (main_rec_file != NULL){ print_message("Netplay: saving the match replay to %s\n", main_rec_path); }
	if (main_rec_streaming){ print_message("Netplay: streaming the match for spectators\n"); }
	main_rec_write(FALSE); /* The header, so spectators can start */
}

/* Writes every frame whose inputs are final. */
static void main_rec_tick(void)
{
	if (!main_rec_on){ return; }
	while (rollback_inputs_final_before(main_rec_next + 1U)){
		uint32 buttons[MATCH_REPLAY_PLAYERS];
		rollback_device_event_t events[ROLLBACK_DEVICE_EVENTS_PER_FRAME];
		auint count = 0U, i;
		/* Never ahead of what this side played. */
		if (main_rec_next >= main_np_frame + 1U){ break; }
		for (i = 0U; i < main_rec_enc.players; i++){
			auint b = 0U;
			boole predicted = FALSE;
			if ((!rollback_get_buttons(main_rec_next, i, &b, &predicted)) || predicted){ b = 0U; }
			buttons[i] = (uint32)b;
		}
		if (!rollback_get_device_events(main_rec_next, events, ROLLBACK_DEVICE_EVENTS_PER_FRAME, &count)){ count = 0U; }
		match_replay_encode_frame(&main_rec_enc, &main_rec_buf, buttons, events, count);
		main_rec_next++;
	}
	/* Frames like the one before are held back; spectators get them soon anyway. */
	if (main_rec_streaming && ((main_rec_next - main_rec_flushed) >= MAIN_REC_STREAM_FLUSH)){
		match_replay_encode_flush(&main_rec_enc, &main_rec_buf);
		main_rec_flushed = main_rec_next;
	}
	main_rec_write(FALSE);
}

static void main_rec_hash(auint frame, uint32 hash)
{
	if ((!main_rec_on) || (frame <= main_rec_last_hash)){ return; }
	main_rec_last_hash = frame;
	match_replay_encode_hash(&main_rec_enc, &main_rec_buf, frame, hash);
}

static void main_rec_repair(auint frame, uint8 const *data, auint size)
{
	if ((!main_rec_on) || (data == NULL)){ return; }
	match_replay_encode_repair(&main_rec_enc, &main_rec_buf, frame, data, size);
}

/*
** Match results. Games say who won with the 0x87 hint (1 = player 1, 2 =
** player 2, 3 = draw). In a two-player netplay match a result waits until
** its frame's inputs are final (a rollback drops it; the replayed frames
** give it again if it still happens), then it goes into the match replay,
** to the lobby for its rankings (from the host), and on screen. A game that
** repeats it on its results screen is counted once.
*/
#define MAIN_RES_PENDING 8U
#define MAIN_RES_GAP     300U /* frames (5 s): results closer than this are one */
typedef struct{ auint frame; auint result; }main_res_t;
static main_res_t main_res_pending[MAIN_RES_PENDING];
static auint      main_res_count = 0U;
static boole      main_res_on = FALSE;
static boole      main_res_any = FALSE;      /* a result was counted this match */
static auint      main_res_frame = 0U;       /* the last one's frame and value */
static auint      main_res_value = 0U;
static char       main_res_names[2][NETPLAY_LOBBY_NAME_LEN + 1U];

static void main_res_begin(netplay_status_t const *st)
{
	auint i;
	main_res_count = 0U;
	main_res_any = FALSE;
	main_res_frame = 0U;
	main_res_value = 0U;
	main_res_on = (st->max_players == 0U) || (st->max_players == 2U);
	for (i = 0U; i < 2U; i++){
		char const *name = main_netplay_player_is_owned(main_np_local_mask, i) ? st->local_name :
		                   main_netplay_player_is_owned(main_np_remote_mask, i) ? st->peer_name : "";
		snprintf(main_res_names[i], sizeof(main_res_names[i]), "%s", name);
	}
}

static void main_res_hint(auint value)
{
	auint frame = main_np_run_frame;
	auint i;
	if ((!main_res_on) || (value < MATCH_REPLAY_RESULT_P1) || (value > MATCH_REPLAY_RESULT_DRAW)){ return; }
	if (main_res_any && (frame < (main_res_frame + MAIN_RES_GAP))){ return; }
	for (i = 0U; i < main_res_count; i++){
		if ((frame >= main_res_pending[i].frame) && (frame < (main_res_pending[i].frame + MAIN_RES_GAP))){ return; }
	}
	if (main_res_count >= MAIN_RES_PENDING){ return; }
	main_res_pending[main_res_count].frame = frame;
	main_res_pending[main_res_count].result = value;
	main_res_count++;
}

/* Frames from 'frame' on are played again: their results are given again. */
static void main_res_rollback(auint frame)
{
	while ((main_res_count != 0U) && (main_res_pending[main_res_count - 1U].frame >= frame)){ main_res_count--; }
}

static void main_res_tick(void)
{
	while ((main_res_count != 0U) && (main_res_pending[0].frame < main_np_frame) &&
	       rollback_inputs_final_before(main_res_pending[0].frame + 1U)){
		main_res_t r = main_res_pending[0];
		main_res_count--;
		memmove(&main_res_pending[0], &main_res_pending[1], main_res_count * sizeof(main_res_pending[0]));
		main_res_any = TRUE;
		main_res_frame = r.frame;
		main_res_value = r.result;
		if (main_rec_on){ match_replay_encode_result(&main_rec_enc, &main_rec_buf, r.frame, r.result); }
		(void)netplay_report_result(r.result, r.frame, main_res_names[0], main_res_names[1]);
		if (r.result == MATCH_REPLAY_RESULT_DRAW){
			main_system_message("THE MATCH IS A DRAW");
		}else{
			char const *who = main_res_names[r.result - 1U];
			main_system_message("%s%s WINS", (who[0] != 0) ? who : "PLAYER ", (who[0] != 0) ? "" : ((r.result == 1U) ? "1" : "2"));
		}
		print_message("Netplay: match result %u at frame %u\n", (unsigned)r.result, (unsigned)r.frame);
	}
}

/* The last result of the match being played, 0 for none. */
auint mainui_match_result(auint *frame)
{
	if (frame != NULL){ *frame = main_res_frame; }
	return main_res_any ? main_res_value : 0U;
}

void mainui_match_result_hint(auint result){ main_res_hint(result); }

static void main_rec_close(void)
{
	boole keep;
	if (!main_rec_on){
		if (main_rec_streaming){ netplay_stream_end(); }
		main_rec_streaming = FALSE;
		main_res_on = FALSE;
		main_res_count = 0U;
		return;
	}
	main_rec_tick();
	match_replay_encode_end(&main_rec_enc, &main_rec_buf);
	main_rec_write(TRUE);
	main_rec_on = FALSE;
	if (main_rec_streaming){ netplay_stream_end(); }
	main_rec_streaming = FALSE;
	match_replay_buf_free(&main_rec_buf);
	main_rec_streamed = 0U;
	main_res_on = FALSE;
	main_res_count = 0U;
	if (main_rec_file == NULL){ return; }
	keep = (main_rec_next >= MAIN_REC_MIN_FRAMES) && (!main_rec_failed);
	if (fclose(main_rec_file) != 0){ keep = FALSE; }
	main_rec_file = NULL;
	if (keep){
		print_message("Netplay: match replay saved (%u frames): %s\n", (unsigned)main_rec_next, main_rec_path);
	}else{
		(void)remove(main_rec_path);
	}
}

/* Playback */
static match_replay_decoder_t main_rpl_dec;
static boole                  main_rpl_playing = FALSE;
static auint                  main_rpl_frame = 0U;
static boole                  main_rpl_differs = FALSE;
static char                   main_rpl_status[160] = "";
static boole                  main_rpl_loading = FALSE; /* starting: loading the game, resetting */
/*
** Watching a match live: the host's stream from the lobby server goes into the
** decoder as it comes, and plays as a replay that grows. Playback starts once
** MAIN_SPEC_BUFFER frames are in, waits whenever it runs out, and runs ahead
** fast while more than MAIN_SPEC_BEHIND frames are waiting.
*/
#define MAIN_SPEC_BUFFER 90U
#define MAIN_SPEC_BEHIND 300U
static boole main_spec_mode = FALSE;     /* this playback is a live match */
static boole main_spec_on = FALSE;       /* still reading its stream */
static boole main_spec_more = FALSE;     /* more of it may come */
static boole main_spec_waiting = FALSE;  /* waiting for frames */
static boole main_spec_catchup = FALSE;
static char  main_spec_code[16] = "";

static boole main_rpl_active(void)
{
	return main_rpl_playing || main_spec_mode;
}

static void main_rpl_stop(char const *why)
{
	if ((!main_rpl_playing) && (!main_spec_mode)){ return; }
	if (main_spec_on){ netplay_spectate_end(); }
	main_spec_mode = FALSE;
	main_spec_on = FALSE;
	main_spec_more = FALSE;
	main_spec_catchup = FALSE;
	if (main_rpl_playing){
		main_rpl_playing = FALSE;
		cu_ctr_clear_packet_overrides();
		cu_vfat_share_set(FALSE, NULL); /* From the next reset on */
	}
	match_replay_decode_free(&main_rpl_dec);
	if (why != NULL){
		snprintf(main_rpl_status, sizeof(main_rpl_status), "%s", why);
		main_system_alert("%s", why);
	}
}

/* Loads the replay's game, from the loaded one, its folder or the ROM folder. */
static boole main_rpl_load_rom(match_replay_header_t const *h)
{
	char path[APPCFG_PATH_MAX + 96U];
	char dir[APPCFG_PATH_MAX];
	char const *roots[3];
	uint32 crc = 0U;
	auint i;
	(void)main_get_loaded_rom_info(&crc, NULL, NULL, 0U, NULL);
	if ((crc == h->rom_crc) && (main_loaded_rom_path[0] != 0)){ return TRUE; }
	snprintf(dir, sizeof(dir), "%s", main_loaded_rom_path);
	{
		char *slash = strrchr(dir, '/');
		char *bslash = strrchr(dir, '\\');
		if ((bslash != NULL) && ((slash == NULL) || (bslash > slash))){ slash = bslash; }
		if (slash != NULL){ *slash = 0; }else{ dir[0] = 0; }
	}
	roots[0] = dir;
	roots[1] = mainui_get_rom_browse_path();
	roots[2] = "roms";
	if ((h->rom_name[0] == 0) || (strchr(h->rom_name, '/') != NULL) || (strchr(h->rom_name, '\\') != NULL)){ return FALSE; }
	for (i = 0U; i < 3U; i++){
		FILE *f;
		if ((roots[i] == NULL) || (roots[i][0] == 0)){ continue; }
		snprintf(path, sizeof(path), "%s/%s", roots[i], h->rom_name);
		f = fopen(path, "rb");
		if (f == NULL){ continue; }
		fclose(f);
		if (main_load_rom_file_internal(path)){
			(void)main_get_loaded_rom_info(&crc, NULL, NULL, 0U, NULL);
			if (crc == h->rom_crc){ return TRUE; }
		}
	}
	return FALSE;
}

static boole main_rpl_start_inner(void);

/* Starts playing the decoded header's match: its game, its SD card files and
** its start. Loading the game and resetting must not stop what starts here. */
static boole main_rpl_start(void)
{
	boole ok;
	main_rpl_loading = TRUE;
	ok = main_rpl_start_inner();
	main_rpl_loading = FALSE;
	return ok;
}

static boole main_rpl_start_inner(void)
{
	match_replay_header_t const *h = &main_rpl_dec.header;
	uint8 ids[CU_VFAT_SHARE_MAX * CU_VFAT_SHARE_ID];
	uint8 have[NETPLAY_START_REPLY_SIZE];
	auint files, kept = 0U, found = 0U, i;
	char rel[24];
	char const *what = main_spec_mode ? "MATCH" : "REPLAY";

	if (!netplay_versions_compatible(h->emu_version, netplay_version_name())){
		netplay_version_display(h->emu_version, rel, sizeof(rel));
		snprintf(main_rpl_status, sizeof(main_rpl_status), "THIS %s NEEDS CUEX %s", what, rel[0] ? rel : h->emu_version);
		return FALSE;
	}
	if (!main_rpl_load_rom(h)){
		snprintf(main_rpl_status, sizeof(main_rpl_status), "LOAD %s FIRST: THE %s'S GAME", h->rom_name[0] ? h->rom_name : "ITS GAME", what);
		return FALSE;
	}
	/* The SD card both players had: the host's files the other one had too. */
	files = (auint)main_netplay_get_u32(&(h->start_state[MAIN_NP_START_SD]));
	if (files > CU_VFAT_SHARE_MAX){ files = 0U; }
	for (i = 0U; i < files; i++){
		if (((h->start_reply[i >> 3] >> (i & 7U)) & 1U) != 0U){
			memcpy(&ids[kept * CU_VFAT_SHARE_ID], &(h->start_state[MAIN_NP_START_SD + 16U + (i * CU_VFAT_SHARE_ID)]), CU_VFAT_SHARE_ID);
			kept++;
		}
	}
	cu_vfat_share_match(ids, kept, have);
	for (i = 0U; i < kept; i++){ if (((have[i >> 3] >> (i & 7U)) & 1U) != 0U){ found++; } }
	memcpy(main_np_start_state, h->start_state, NETPLAY_START_STATE_SIZE);
	main_np_start_valid = TRUE;
	main_netplay_sync_reset_start_state(FALSE); /* As a guest: saves stay untouched */
	savestate_checkpoint_clear();
	main_rpl_playing = TRUE;
	main_rpl_frame = 0U;
	main_rpl_differs = FALSE;
	main_ispause = FALSE;
	main_isadvfr = FALSE;
	if (found < kept){
		snprintf(main_rpl_status, sizeof(main_rpl_status), "%u OF THE MATCH'S SD FILES ARE MISSING: IT MAY PLAY DIFFERENTLY", (unsigned)(kept - found));
	}else{
		snprintf(main_rpl_status, sizeof(main_rpl_status), "WATCHING %s VS %s%s", h->names[0][0] ? h->names[0] : "P1", h->names[1][0] ? h->names[1] : "P2", main_spec_mode ? " LIVE" : "");
	}
	main_system_alert("%s", main_rpl_status);
	return TRUE;
}

boole mainui_match_replay_play(char const *path)
{
	FILE *f;
	uint8 chunk[65536];
	size_t got;
	netplay_status_t st;

	main_rpl_stop(NULL);
	netplay_get_status(&st);
	if (st.enabled || main_np_session_active){
		snprintf(main_rpl_status, sizeof(main_rpl_status), "LEAVE THE NETPLAY MATCH FIRST");
		return FALSE;
	}
#ifdef ENABLE_ICAP
	if (capture_is_active()){ mainui_set_input_capture_active(FALSE); }
#endif
	f = ((path != NULL) && (path[0] != 0)) ? fopen(path, "rb") : NULL;
	if (f == NULL){
		snprintf(main_rpl_status, sizeof(main_rpl_status), "COULD NOT OPEN THE REPLAY");
		return FALSE;
	}
	match_replay_decode_init(&main_rpl_dec);
	while ((got = fread(chunk, 1U, sizeof(chunk), f)) != 0U){
		if (!match_replay_decode_feed(&main_rpl_dec, chunk, (auint)got)){ break; }
	}
	fclose(f);
	if ((main_rpl_dec.error != NULL) || (!main_rpl_dec.have_header) || (main_rpl_dec.frames == 0U)){
		snprintf(main_rpl_status, sizeof(main_rpl_status), "REPLAY: %s", (main_rpl_dec.error != NULL) ? main_rpl_dec.error : "no frames");
		match_replay_decode_free(&main_rpl_dec);
		return FALSE;
	}
	if (!main_rpl_start()){
		match_replay_decode_free(&main_rpl_dec);
		return FALSE;
	}
	return TRUE;
}

/* Watches the lobby match room_code live: see main_spec_tick(). */
boole mainui_match_spectate(char const *lobby_server, char const *room_code)
{
	netplay_status_t st;
	char status[128];
	main_rpl_stop(NULL);
	netplay_get_status(&st);
	if (st.enabled || main_np_session_active){
		snprintf(main_rpl_status, sizeof(main_rpl_status), "LEAVE THE NETPLAY MATCH FIRST");
		return FALSE;
	}
#ifdef ENABLE_ICAP
	if (capture_is_active()){ mainui_set_input_capture_active(FALSE); }
#endif
	if (!netplay_spectate_begin(lobby_server, room_code, status, sizeof(status))){
		snprintf(main_rpl_status, sizeof(main_rpl_status), "%s", status);
		return FALSE;
	}
	match_replay_decode_init(&main_rpl_dec);
	main_spec_mode = TRUE;
	main_spec_on = TRUE;
	main_spec_more = TRUE;
	main_spec_waiting = TRUE;
	main_spec_catchup = FALSE;
	snprintf(main_spec_code, sizeof(main_spec_code), "%s", room_code);
	snprintf(main_rpl_status, sizeof(main_rpl_status), "CONNECTING TO MATCH %s", main_spec_code);
	return TRUE;
}

/* The stream stopped coming: play what has come, then stop. */
static void main_spec_net_done(char const *why)
{
	netplay_spectate_end();
	main_spec_on = FALSE;
	main_spec_more = FALSE;
	if (!main_rpl_playing){
		main_rpl_stop(why);
	}else{
		print_message("Spectating: %s\n", why);
	}
}

/* Each loop: what has come of the stream goes into the decoder. */
static void main_spec_tick(void)
{
	static uint8 chunk[16384];
	auint len = 0U;
	boole more = TRUE;
	char status[128];
	int r;
	if (!main_spec_on){ return; }
	r = netplay_spectate_poll(chunk, sizeof(chunk), &len, &more, status, sizeof(status));
	if (r < 0){
		main_spec_net_done(status);
		return;
	}
	if (r == 2){
		/* A new match in the room: watch that one from its start. */
		if (main_rpl_playing){
			main_rpl_playing = FALSE;
			cu_ctr_clear_packet_overrides();
		}
		match_replay_decode_free(&main_rpl_dec);
		match_replay_decode_init(&main_rpl_dec);
		main_spec_waiting = TRUE;
		main_spec_catchup = FALSE;
		main_system_alert("A NEW MATCH STARTED");
	}
	main_spec_more = more;
	if ((len != 0U) && (!match_replay_decode_feed(&main_rpl_dec, chunk, len))){
		char why[160];
		snprintf(why, sizeof(why), "THE MATCH STREAM IS BROKEN: %s", (main_rpl_dec.error != NULL) ? main_rpl_dec.error : "?");
		main_rpl_stop(why);
		return;
	}
	if ((!main_rpl_playing) && main_rpl_dec.have_header){
		if (!main_rpl_start()){
			char why[160];
			snprintf(why, sizeof(why), "%s", main_rpl_status);
			main_rpl_stop(why);
			return;
		}
		main_spec_waiting = TRUE;
	}
}

/* Sets up the next frame's inputs, or FALSE when there is none (yet). */
static boole main_rpl_prepare_frame(void)
{
	match_replay_decoder_t const *d = &main_rpl_dec;
	match_replay_repair_t const *r;
	auint player, first, n, i;
	uint32 hash;
	if (!main_rpl_playing){ return FALSE; } /* A live match that hasn't started here yet */
	if (main_spec_mode){
		/* Live: keep a little ahead, wait when there is none, hurry when far behind. */
		auint ahead = (d->frames > main_rpl_frame) ? (d->frames - main_rpl_frame) : 0U;
		boole more = (main_spec_more && (!d->ended)) ? TRUE : FALSE;
		if (main_spec_waiting && more && (ahead < MAIN_SPEC_BUFFER)){
			snprintf(main_rpl_status, sizeof(main_rpl_status), "WAITING FOR THE MATCH...");
			main_spec_catchup = FALSE;
			return FALSE;
		}
		main_spec_waiting = FALSE;
		if ((ahead == 0U) && more){
			main_spec_waiting = TRUE;
			main_spec_catchup = FALSE;
			return FALSE;
		}
		if (main_spec_catchup){
			if (ahead <= MAIN_SPEC_BUFFER){ main_spec_catchup = FALSE; }
		}else if (ahead > MAIN_SPEC_BEHIND){
			main_spec_catchup = TRUE;
		}
		if (!more){ main_spec_catchup = FALSE; }
	}
	if (main_rpl_frame >= d->frames){
		auint secs = main_rpl_frame / 60U;
		char done[80];
		snprintf(done, sizeof(done), main_spec_mode ? "THE MATCH ENDED (%u:%02u)" : "REPLAY FINISHED (%u:%02u)", (unsigned)(secs / 60U), (unsigned)(secs % 60U));
		main_rpl_stop(done);
		main_ispause = TRUE;
		return FALSE;
	}
	r = match_replay_decode_repair(d, main_rpl_frame);
	if (r != NULL){
		/* The recording side took the host's state here. */
		auint loaded;
		if (savestate_checkpoint_capture(main_rpl_frame) &&
		    (savestate_checkpoint_sync_patch(main_rpl_frame, r->data, r->size) == 0U) &&
		    savestate_checkpoint_restore_at_or_before(main_rpl_frame, &loaded)){
			main_rpl_differs = FALSE;
		}
	}
	if (match_replay_decode_hash(d, main_rpl_frame, &hash) && (main_np_state_hash() != hash) && (!main_rpl_differs)){
		auint secs = main_rpl_frame / 60U;
		main_rpl_differs = TRUE;
		snprintf(main_rpl_status, sizeof(main_rpl_status), "REPLAY DIFFERS FROM THE MATCH AT %u:%02u", (unsigned)(secs / 60U), (unsigned)(secs % 60U));
		main_system_alert("%s", main_rpl_status);
		print_message("Match replay: differs from the host's game at frame %u\n", (unsigned)main_rpl_frame);
	}
	for (player = 0U; player < ROLLBACK_MAX_PLAYERS; player++){
		auint port, slot, bits = 16U, b = 0U;
		main_netplay_map_logical_player(player, &port, &slot);
		if (player < d->header.players){
			bits = d->header.packet_bits[player];
			b = (auint)d->buttons[(main_rpl_frame * d->header.players) + player];
		}else{
			(void)cu_ctr_getslot_packet_format(port, slot, &bits);
		}
		cu_ctr_setslot_packet_override(port, slot, TRUE, b, bits);
		cu_ctr_setsnes_slot(port, slot, b);
	}
	n = match_replay_decode_events(d, main_rpl_frame, &first);
	for (i = 0U; i < n; i++){ main_netplay_apply_device_event(&(d->events[first + i].ev)); }
	return TRUE;
}

boole mainui_match_replay_active(void){ return main_rpl_active(); }
void  mainui_match_replay_stop(void){ main_rpl_stop(main_spec_mode ? "STOPPED WATCHING" : "REPLAY STOPPED"); }

int mainui_match_spectate_state(void)
{
	if (!main_spec_mode){ return MAINUI_SPECTATE_NONE; }
	if (!main_rpl_playing){ return MAINUI_SPECTATE_CONNECTING; }
	if (main_spec_waiting){ return MAINUI_SPECTATE_WAITING; }
	if (main_spec_catchup){ return MAINUI_SPECTATE_CATCHING_UP; }
	return MAINUI_SPECTATE_WATCHING;
}

char const* mainui_match_spectate_code(void){ return main_spec_mode ? main_spec_code : ""; }

boole mainui_get_allow_spectators(void){ return main_cfg.allow_spectators; }

void mainui_set_allow_spectators(boole enable)
{
	enable = enable ? TRUE : FALSE;
	if (main_cfg.allow_spectators == enable){ return; }
	main_cfg.allow_spectators = enable;
	main_cfg_save_immediate();
}
char const* mainui_match_replay_status(void){ return main_rpl_status; }

void mainui_match_replay_progress(auint *frame, auint *frames)
{
	if (frame != NULL){ *frame = main_rpl_playing ? main_rpl_frame : 0U; }
	if (frames != NULL){ *frames = main_rpl_playing ? main_rpl_dec.frames : 0U; }
}

char const* mainui_match_replay_dir(void)
{
	(void)main_mkdirs(MAIN_REC_DIR);
	return MAIN_REC_DIR;
}

boole mainui_get_save_match_replays(void){ return main_cfg.save_match_replays; }

void mainui_set_save_match_replays(boole enable)
{
	enable = enable ? TRUE : FALSE;
	if (main_cfg.save_match_replays == enable){ return; }
	main_cfg.save_match_replays = enable;
	main_cfg_save_immediate();
}

boole mainui_get_display_gameonly(void)
{
	return main_cfg.display_gameonly;
}

boole mainui_get_display_fullscreen(void)
{
	return main_cfg.display_fullscreen;
}

boole mainui_get_system_messages(void)
{
	return main_cfg.display_system_messages;
}

auint mainui_get_log_verbosity(void){ return main_cfg.log_verbosity; }

boole mainui_get_gui_gamepad_enable(void)
{
	return main_cfg.gui_gamepad_enable;
}

auint mainui_get_gui_gamepad_speed_pct(void)
{
	return main_cfg.gui_gamepad_speed_pct;
}

boole mainui_get_gui_pause_while_open(void)
{
	return main_cfg.gui_pause_while_open;
}

boole mainui_get_gui_hover_help(void)
{
	return main_cfg.gui_hover_help;
}

boole mainui_get_gui_virtual_keyboard(void)
{
	return main_cfg.gui_virtual_keyboard;
}

boole mainui_get_frame_rate_limiter(void)
{
	return main_cfg.frame_rate_limiter;
}

boole mainui_get_frame_merge(void)
{
	return (main_cfg.frame_merge && main_cfg_render_allows_frame_merge());
}

boole mainui_get_input_kbuzem(void)
{
	return main_cfg.input_kbuzem;
}

boole mainui_get_input_player2alloc(void)
{
	return main_cfg.input_player2alloc;
}

boole mainui_get_audio_freqscale(void)
{
	return main_cfg.audio_freqscale;
}

boole mainui_get_audio_s16(void)
{
	return main_cfg.audio_s16;
}

auint mainui_get_audio_output_rate(void)
{
	return main_cfg.audio_output_rate;
}

auint mainui_get_audio_latency(void)
{
	return main_cfg.audio_latency;
}

auint mainui_get_audio_resampler(void)
{
	return main_cfg.audio_resampler;
}

boole mainui_get_audio_dcblock(void)
{
	return main_cfg.audio_dcblock;
}

auint mainui_get_audio_lowpass(void)
{
	return main_cfg.audio_lowpass;
}

auint mainui_get_audio_lowpass_quality(void)
{
	return main_cfg.audio_lowpass_quality;
}

auint mainui_get_audio_monitor_mode(void)
{
	return main_cfg.audio_monitor_mode;
}

auint mainui_get_audio_monitor_width(void)
{
	return main_cfg.audio_monitor_width;
}

auint mainui_get_audio_reverb(void)
{
	return main_cfg.audio_reverb;
}

auint mainui_get_audio_master_volume(void)
{
	return main_cfg.audio_master_volume;
}

auint mainui_get_audio_freq_hz(void)
{
	return audio_get_output_freq();
}

auint mainui_get_audio_source_freq_hz(void)
{
	return audio_getfreq();
}

auint mainui_get_audio_output_format(void)
{
	return audio_get_output_format();
}

auint mainui_get_audio_output_channels(void)
{
	return audio_get_output_channels();
}

auint mainui_get_audio_output_samples(void)
{
	return audio_get_output_samples();
}

boole mainui_get_mouse_enable(void)
{
	return (cu_mouse_get_enabled() != 0U) ? TRUE : FALSE;
}

auint mainui_get_mouse_scale(void)
{
	return cu_mouse_get_scale();
}

boole mainui_get_mouse_hide_cursor(void)
{
	return cu_mouse_get_hide_host_cursor();
}

boole mainui_get_mouse_trap_cursor(void)
{
	return cu_mouse_get_trap_host_cursor();
}

auint mainui_get_render_path(void)
{
	return main_cfg_get_effective_render_path();
}

auint mainui_get_filter_pre_mode(void)
{
	return main_cfg.filter_pre_mode;
}

auint mainui_get_filter_scale_mode(void)
{
	return main_cfg.filter_scale_mode;
}

auint mainui_get_filter_crt_mode(void)
{
	return main_cfg.filter_crt_mode;
}

auint mainui_get_spiram_pages_mode(void)
{
	if (main_cfg.spiram_pages_mode > 9U){ return 0U; }
	return main_cfg.spiram_pages_mode;
}

boole mainui_get_sd_subfolders(void)
{
	return main_cfg.sd_subfolders;
}

boole mainui_get_sd_allow_new_files(void)
{
	return main_cfg.sd_allow_new_files;
}

auint mainui_get_sd_timing_preset(void)
{
	return main_cfg.sd_timing_preset;
}

void mainui_get_sd_timing_model(cu_spisd_model_t* out)
{
	if (out != NULL){ *out = *cu_spisd_model_get(); }
}

auint mainui_get_esp_softap_mode(void)
{
	if (main_cfg.esp_softap_mode > MAINUI_ESP_SOFTAP_MODE_ENABLE){ return MAINUI_ESP_SOFTAP_MODE_HINT; }
	return main_cfg.esp_softap_mode;
}

static uint32 main_mic_current_rom_crc(void)
{
	return main_rom_is_uze ? (uint32)main_rom_head.crc32 : 0U;
}

static boole main_mic_crc_is_allowed(uint32 crc)
{
	auint i;
	if (crc == 0U){ return FALSE; }
	for (i = 0U; (i < main_cfg.mic_allowed_rom_count) && (i < APPCFG_MIC_ALLOW_MAX); ++i){
		if (main_cfg.mic_allowed_roms[i] == crc){ return TRUE; }
	}
	return FALSE;
}

static void main_mic_crc_add_allowed(uint32 crc)
{
	if (crc == 0U){ return; }
	if (main_mic_crc_is_allowed(crc)){ return; }
	if (main_cfg.mic_allowed_rom_count >= APPCFG_MIC_ALLOW_MAX){
		memmove(&main_cfg.mic_allowed_roms[0], &main_cfg.mic_allowed_roms[1],
			(APPCFG_MIC_ALLOW_MAX - 1U) * sizeof(uint32));
		main_cfg.mic_allowed_rom_count = APPCFG_MIC_ALLOW_MAX - 1U;
	}
	main_cfg.mic_allowed_roms[main_cfg.mic_allowed_rom_count++] = crc;
	main_cfg_mark_dirty();
	main_cfg_save_immediate();
}

static void main_mic_crc_remove_allowed(uint32 crc)
{
	auint i;
	if (crc == 0U){ return; }
	for (i = 0U; (i < main_cfg.mic_allowed_rom_count) && (i < APPCFG_MIC_ALLOW_MAX); ++i){
		if (main_cfg.mic_allowed_roms[i] == crc){
			if ((i + 1U) < main_cfg.mic_allowed_rom_count){
				memmove(&main_cfg.mic_allowed_roms[i], &main_cfg.mic_allowed_roms[i + 1U],
					(main_cfg.mic_allowed_rom_count - i - 1U) * sizeof(uint32));
			}
			main_cfg.mic_allowed_rom_count--;
			main_cfg_mark_dirty();
			main_cfg_save_immediate();
			return;
		}
	}
}

static void main_mic_consent_requested(void)
{
	if (main_headless || main_mic_ask_pending){ return; }
	if (cu_mic_is_disabled() || (cu_mic_get_source() != CU_MIC_SRC_HOST)){ return; }
	if (cu_mic_get_consent() != CU_MIC_CONSENT_UNASKED){ return; }
	main_mic_ask_pending = TRUE;
}

static void main_mic_reset_for_rom(void)
{
	uint32 crc = main_mic_current_rom_crc();
	main_mic_ask_pending = FALSE;
	cu_mic_reset_rom_session();
	cu_mic_set_consent(main_mic_crc_is_allowed(crc) ? CU_MIC_CONSENT_ALLOWED : CU_MIC_CONSENT_UNASKED);
}

static void main_mic_apply_policy(void)
{
	if (main_cli_mic_p2){
		cu_mic_set_disabled(FALSE);
		cu_mic_set_policy_attached(FALSE);
		return;
	}
	switch (mainui_get_mic_mode()){
		case MAINUI_MIC_MODE_DISABLE:
			cu_mic_set_disabled(TRUE);
			cu_mic_set_policy_attached(FALSE);
			break;
		case MAINUI_MIC_MODE_ENABLE:
			cu_mic_set_disabled(FALSE);
			cu_mic_set_policy_attached(TRUE);
			break;
		default:
			cu_mic_set_disabled(FALSE);
			cu_mic_set_policy_attached(main_rom_mic_hint);
			break;
	}
}

auint mainui_get_mic_mode(void)
{
	if (main_cfg.mic_mode > MAINUI_MIC_MODE_ENABLE){ return MAINUI_MIC_MODE_HINT; }
	return main_cfg.mic_mode;
}

boole mainui_get_mic_rom_hint(void)
{
	return main_rom_mic_hint;
}

boole mainui_get_mic_effective_attached(void)
{
	return (cu_mic_is_port_attached(0U) || cu_mic_is_port_attached(1U)) ? TRUE : FALSE;
}

boole mainui_get_mic_muted(void)
{
	return cu_mic_get_muted();
}

boole mainui_mic_ask_take(char* rom_name, auint rom_name_size, char* dev_name, auint dev_name_size, boole* out_has_network, boole* out_can_remember)
{
	boole has_net = FALSE;
	if (!main_mic_ask_pending){ return FALSE; }
	main_mic_ask_pending = FALSE;
	if (main_headless || cu_mic_is_disabled() || (cu_mic_get_source() != CU_MIC_SRC_HOST)){ return FALSE; }
	if (cu_mic_get_consent() != CU_MIC_CONSENT_UNASKED){ return FALSE; }
	if ((rom_name != NULL) && (rom_name_size != 0U)){
		snprintf(rom_name, rom_name_size, "%s", (main_rom_name[0] != 0) ? main_rom_name : "THIS GAME");
	}
	if ((dev_name != NULL) && (dev_name_size != 0U)){
#ifdef __EMSCRIPTEN__
		snprintf(dev_name, dev_name_size, "BROWSER MICROPHONE");
#else
		char const* dev = cu_mic_get_host_device();
		snprintf(dev_name, dev_name_size, "%s", ((dev != NULL) && (dev[0] != 0)) ? dev : "SYSTEM DEFAULT");
#endif
	}
	if (cu_esp_get_serial_route() != CU_ESP_SERIAL_DISCONNECTED){ has_net = TRUE; }
	if (main_rom_is_uze){
		if (((main_rom_head.pdefault | main_rom_head.psupport) & (PERIPHERAL_ESP8266 | PERIPHERAL_ESP8266_AP)) != 0U){
			has_net = TRUE;
		}
		if ((main_rom_head.uart & (UART_UZELINK_SUPPORT | UART_UZELINK_DEFAULT)) != 0U){
			has_net = TRUE;
		}
	}
	if (out_has_network != NULL){ *out_has_network = has_net; }
	if (out_can_remember != NULL){ *out_can_remember = (main_mic_current_rom_crc() != 0U) ? TRUE : FALSE; }
	return TRUE;
}

void mainui_mic_consent_decide(boole allow, boole always_allow)
{
	uint32 crc = main_mic_current_rom_crc();
	main_mic_ask_pending = FALSE;
	if (allow){
		cu_mic_set_consent(CU_MIC_CONSENT_ALLOWED);
		if (always_allow && (crc != 0U)){
			main_mic_crc_add_allowed(crc);
		}
		cu_mic_notify_host_open_if_ready();
	}else{
		cu_mic_set_consent(CU_MIC_CONSENT_DENIED);
	}
}

boole mainui_mic_is_rom_always_allowed(void)
{
	return main_mic_crc_is_allowed(main_mic_current_rom_crc());
}

auint mainui_mic_get_always_allowed_count(void)
{
	return main_cfg.mic_allowed_rom_count;
}

void mainui_mic_revoke_current_rom_allow(void)
{
	uint32 crc = main_mic_current_rom_crc();
	if (crc != 0U){
		main_mic_crc_remove_allowed(crc);
	}
	cu_mic_set_consent(CU_MIC_CONSENT_DENIED);
	main_mic_ask_pending = FALSE;
}

void mainui_mic_clear_all_always_allowed(void)
{
	memset(main_cfg.mic_allowed_roms, 0, sizeof(main_cfg.mic_allowed_roms));
	main_cfg.mic_allowed_rom_count = 0U;
	main_cfg_mark_dirty();
	main_cfg_save_immediate();
}

auint mainui_get_serial_route_selection(void)
{
	return cu_esp_get_serial_route_selection();
}

auint mainui_get_serial_route(void)
{
	return cu_esp_get_serial_route();
}

auint mainui_get_serial_esp_model(void)
{
	return cu_esp_get_serial_esp_model();
}

auint mainui_get_esp_at_firmware_profile(void)
{
	return cu_esp_get_at_firmware_profile();
}

auint mainui_get_uart_profile(void)
{
	return cu_esp_get_uart_profile();
}

char const* mainui_get_host_serial_device_name(void)
{
	return cu_esp_get_host_serial_device_name();
}

char const* mainui_get_host_midi_port_name(void)
{
	return cu_esp_get_host_midi_port_name();
}

auint mainui_get_virtual_midi_mode(void)
{
	return cu_esp_get_virtual_midi_mode();
}

char const* mainui_get_virtual_midi_port_name(void)
{
	return cu_esp_get_virtual_midi_port_name();
}

char const* mainui_get_tcp_serial_host(void)
{
	return cu_esp_get_tcp_serial_host();
}

auint mainui_get_tcp_serial_port(void)
{
	return cu_esp_get_tcp_serial_port();
}

boole mainui_get_tcp_serial_auto_reconnect(void)
{
	return cu_esp_get_tcp_serial_auto_reconnect();
}

auint mainui_get_tcp_serial_mode(void)
{
	return cu_esp_get_tcp_serial_mode();
}

auint mainui_get_tcp_serial_state(void)
{
	return cu_esp_get_tcp_serial_state();
}

sint32 mainui_get_tcp_serial_last_error(void)
{
	return cu_esp_get_tcp_serial_last_error();
}

boole mainui_get_host_midi_supported(void)
{
	return cu_esp_host_midi_supported();
}

boole mainui_get_virtual_midi_supported(void)
{
	return cu_esp_virtual_midi_supported();
}

void mainui_refresh_host_midi_ports(void)
{
	cu_esp_host_midi_refresh_ports();
}

auint mainui_get_host_midi_port_count(void)
{
	return cu_esp_host_midi_get_port_count();
}

char const* mainui_get_host_midi_port_name_at(auint idx)
{
	return cu_esp_host_midi_get_port_name(idx);
}

char const* mainui_get_host_midi_port_label_at(auint idx)
{
	return cu_esp_host_midi_get_port_label(idx);
}

char const* mainui_get_rom_path(void)
{
	return main_cfg.rom_path;
}

char const* mainui_get_rom_browse_path(void)
{
	return main_cfg.rom_browse_path[0] ? main_cfg.rom_browse_path : main_cfg.rom_path;
}

char const* mainui_get_screenshot_path(void)
{
	return main_cfg.screenshot_path;
}

char const* mainui_get_save_path(void)
{
	return main_cfg.save_path;
}

char const* mainui_get_controllerdb_path(void)
{
	return main_cfg.controllerdb_path;
}

boole mainui_get_resident_bootloader_enable(void)
{
	return main_cfg.resident_bootloader_enable;
}

auint mainui_get_resident_bootloader_version(void)
{
	return main_active_bootloader_version();
}

boole mainui_get_api_server_enable(void)
{
#ifdef ENABLE_API_SERVER
	return api_server_is_enabled();
#else
	return main_cfg.api_server; /* Saved choice; a launcher may act on it. */
#endif
}

void mainui_set_api_server_enable(boole enable)
{
#ifdef ENABLE_API_SERVER
	if (main_cfg.api_server == enable){ return; }
#ifdef ENABLE_DEBUGGER
	if (!enable && cu_debug_source_step_active){ mainui_debug_set_paused(TRUE); }
#endif
	main_cfg.api_server = enable;
	api_server_configure(enable, main_cfg.api_server_port);
	web_server_configure(enable, WEB_SERVER_DEFAULT_PORT, main_cfg.api_server_port);
	main_cfg_mark_dirty();
#else
	if (main_cfg.api_server == enable){ return; }
	main_cfg.api_server = enable;
	main_cfg_mark_dirty();
#endif
}

boole mainui_get_fast_flash(void)
{
	return main_cfg.fast_flash;
}

char const* mainui_get_resident_bootloader_file(void)
{
	return main_cfg.resident_bootloader_file;
}

char const* mainui_get_remote_roms_host(void)
{
	return main_cfg.remote_roms_host[0] ? main_cfg.remote_roms_host : "uzenet.us";
}

char const* mainui_get_gui_theme_name(void)
{
	return main_gui_theme_name;
}

char const* mainui_get_gui_theme_file(void)
{
	return main_gui_theme_file;
}

void mainui_get_netplay_runtime(mainui_netplay_runtime_t* out)
{
	if (out == NULL){ return; }
	memset(out, 0, sizeof(*out));
	out->active = main_np_session_active;
	out->predicted_any = main_np_last_predicted;
	out->stalled = main_np_last_stalled;
	out->resim_applied = main_np_last_resim;
	out->frame = main_np_frame;
	out->local_player = main_np_local_player + 1U;
	out->remote_player = main_np_remote_player + 1U;
	out->local_player_mask = main_np_local_mask;
	out->remote_player_mask = main_np_remote_mask;
	out->rollback_window = rollback_get_window();
	out->input_delay = main_np_input_delay;
	out->resim_from_frame = main_np_resim_from;
	out->resim_to_frame = main_np_resim_to;
}

auint mainui_get_netplay_rollback_window(void)
{
	return rollback_get_window();
}

void mainui_set_netplay_rollback_window(auint frames)
{
	auint max_frames = SAVESTATE_DEFAULT_CHECKPOINTS - 1U;
	if (max_frames == 0U){
		max_frames = 1U;
	}
	if (frames == 0U){
		frames = ROLLBACK_DEFAULT_WINDOW;
	}
	if (frames > max_frames){
		frames = max_frames;
	}
	rollback_set_window(frames);
	if (main_cfg.netplay_rollback_window != frames){
		main_cfg.netplay_rollback_window = frames;
		main_cfg_dirty = TRUE;
	}
}

auint mainui_get_netplay_input_delay(void)
{
	return main_np_input_delay;
}

void mainui_set_netplay_input_delay(auint frames)
{
	if (frames > 8U){
		frames = 8U;
	}
	main_np_input_delay = frames;
	if (main_cfg.netplay_input_delay != frames){
		main_cfg.netplay_input_delay = frames;
		main_cfg_dirty = TRUE;
	}
}

char const* mainui_get_current_rom_name(void)
{
	if (main_rom_name[0] != 0){ return main_rom_name; }
	if (main_loaded_rom_path[0] != 0){
		return main_path_basename(main_loaded_rom_path);
	}
	return "(no ROM loaded)";
}

char const* mainui_get_current_rom_author(void)
{
	if (!main_rom_is_uze){ return ""; }
	return (char const*)(&(main_rom_head.author[0]));
}

auint mainui_get_current_rom_year(void)
{
	if (!main_rom_is_uze){ return 0U; }
	return main_rom_head.year;
}


static uint32 main_hash_step(uint32 h, uint32 v)
{
	h ^= v;
	h *= 16777619U;
	return h;
}

/*
 * Netplay peers must present the same devices to the game: the multitap state
 * and, per slot, the device the console reads. Only that is hashed. Host-side
 * details (which keyboard or gamepad drives a virtual device, its slot number,
 * its current buttons) differ between players without affecting the game, and
 * a slot without a virtual device reads as a plain pad, the same as a PAD16.
 * So a browser profile (two keyboard/gamepad PAD16s) matches a native one that
 * uses the built-in pads.
 */
uint32 mainui_get_input_topology_hash(void)
{
	uint32 h = 2166136261U;
	auint port;
	auint slot;
	for (port = 0U; port < CU_MULTITAP_MAX_PORTS; port++){
		h = main_hash_step(h, cu_multitap_get_tap_present(port) ? 1U : 0U);
		h = main_hash_step(h, cu_multitap_get_active_slot(port) & 0xFFU);
		h = main_hash_step(h, cu_multitap_get_probe_pending(port) ? 1U : 0U);
		for (slot = 0U; slot < CU_MULTITAP_MAX_SLOTS; slot++){
			auint id = cu_multitap_get_slot_vdev(port, slot);
			cu_vdev_t const* v = (id != CU_VDEV_INVALID) ? cu_vdev_get(id) : NULL;
			if ((v == NULL) || !v->used){
				h = main_hash_step(h, (uint32)CU_VDEV_TYPE_PAD16);
				h = main_hash_step(h, 0U);
				h = main_hash_step(h, 0U);
				continue;
			}
			h = main_hash_step(h, (uint32)v->type);
			h = main_hash_step(h, (uint32)v->options);
			h = main_hash_step(h, (v->haptic_enabled ? 1U : 0U) | (v->mic_enabled ? 2U : 0U));
		}
	}
	return h;
}

uint32 mainui_get_current_rom_crc32(void)
{
	if (!main_rom_is_uze){ return 0U; }
	return (uint32)main_rom_head.crc32;
}

boole mainui_get_current_rom_is_uze(void)
{
	return main_rom_is_uze;
}


static boole main_uze_icon_has_visible_pixels(uint8 const* icon)
{
	auint i;
	if (icon == NULL){ return FALSE; }
	for (i = 0U; i < 256U; i++){
		if (icon[i] != 0U){
			return TRUE;
		}
	}
	return FALSE;
}

uint8 const* mainui_get_current_rom_icon(void)
{
	if (!main_rom_is_uze){ return NULL; }
	if (!main_uze_icon_has_visible_pixels(&(main_rom_head.icon[0]))){ return NULL; }
	return &(main_rom_head.icon[0]);
}

uint32 mainui_get_frame_counter(void)
{
	return main_frame_counter;
}

boole mainui_get_input_trace_enabled(void)
{
	return main_input_trace_enabled;
}

void mainui_set_input_trace_enabled(boole enable)
{
	#ifdef TARGET_EMSCRIPTEN
    (void)enable;
    main_input_trace_enabled = FALSE;
#else
    main_input_trace_enabled = enable ? TRUE : FALSE;
#endif
}

void mainui_clear_input_trace(void)
{
	main_input_trace_head = 0U;
	main_input_trace_count = 0U;
}

auint mainui_get_input_trace_line_count(void)
{
	return main_input_trace_count;
}

auint mainui_get_input_trace_capacity(void)
{
	return MAIN_INPUT_TRACE_CAP;
}

void mainui_format_input_trace_line(auint idx, char* out, auint out_size)
{
	if ((out == NULL) || (out_size == 0U)){
		return;
	}
	if (idx >= main_input_trace_count){
		out[0] = 0;
		return;
	}
	main_copy_str(out, out_size,
		main_input_trace_lines[(main_input_trace_head + idx) % MAIN_INPUT_TRACE_CAP]);
}

char const* mainui_get_loaded_rom_path(void)
{
	return main_loaded_rom_path;
}

boole mainui_get_recent_rom_path(auint idx, char* out, auint out_size)
{
	if ((out == NULL) || (out_size == 0U)){ return FALSE; }
	out[0] = 0;
	if (idx >= MAINUI_RECENT_ROMS){ return FALSE; }
	if (main_cfg.recent_roms[idx][0] == 0){ return FALSE; }
	strncpy(out, main_cfg.recent_roms[idx], out_size - 1U);
	out[out_size - 1U] = 0;
	return TRUE;
}

boole mainui_load_recent_rom(auint idx)
{
	char path[APPCFG_PATH_MAX];
	if (idx >= MAINUI_RECENT_ROMS){ return FALSE; }
	if (main_cfg.recent_roms[idx][0] == 0){ return FALSE; }
	strncpy(path, main_cfg.recent_roms[idx], sizeof(path) - 1U);
	path[sizeof(path) - 1U] = 0;
	return main_load_rom_file_internal(path);
}

void mainui_clear_recent_roms(void)
{
	main_recent_rom_clear();
}

boole mainui_get_recent_roms_frozen(void)
{
	return main_cfg.recent_roms_frozen;
}

void mainui_set_recent_roms_frozen(boole frozen)
{
	main_cfg.recent_roms_frozen = frozen ? TRUE : FALSE;
	main_cfg_save_immediate();
}

void mainui_reset_mcu(boole application_first)
{
 /* Keep self-programmed flash and the mounted external media intact. The
 ** normal ROM Reset command intentionally reloads the original file. */
 if (application_first){
  /* Lock bits are programmed state, like the retained flash. */
  uint8 lock = cu_avr_get_state()->fuse[3];
  cu_avr_autofuse(FALSE);
  cu_avr_get_state()->fuse[1] |= 0x01U; /* Application reset vector */
  cu_avr_get_state()->fuse[3] = lock;
 }
 main_avr_reset();
 main_netplay_runtime_reset();
 main_t5_cc = cu_avr_getcycle();
 audio_reset();
 textgui_reset();
 main_ispause = TRUE;
 main_isadvfr = FALSE;
#ifdef ENABLE_DEBUGGER
 mainui_debug_nav_clear();
#endif
}

void mainui_reset_rom(void)
{
#ifdef ENABLE_DEBUGGER
 logical_test_reset();
#endif
#ifdef ENABLE_ICAP
 if (capture_is_active()){ mainui_set_input_capture_active(FALSE); }
#endif
	if (main_loaded_rom_path[0] != 0){
		boole ok;
		main_suppress_rom_load_system_message = TRUE;
		ok = main_load_rom_file_internal(main_loaded_rom_path);
		main_suppress_rom_load_system_message = FALSE;
		if (ok){
			main_system_message("ROM RESET");
		}else{
			main_system_error("ROM RESET FAILED");
		}
		return;
	}
	if (strcmp(main_rom_name, "Built-in Bootloader") == 0){
		cu_state_cpu_t* ecpu = cu_avr_get_state();
		memset(&(ecpu->crom[0]), 0, sizeof(ecpu->crom));
		main_seed_builtin_bootloader(&(ecpu->crom[0]));
		(void)main_try_external_bootloader_override(&(ecpu->crom[0]));
		cu_avr_autofuse(TRUE);
		main_mic_reset_for_rom();
		main_apply_rom_peripheral_policy(FALSE, NULL);
	}
	main_avr_reset();
	main_netplay_runtime_reset();
	main_t5_cc = cu_avr_getcycle();
	audio_reset();
	textgui_reset();
	main_ispause = FALSE;
	main_isadvfr = FALSE;
#ifdef ENABLE_DEBUGGER
	mainui_debug_nav_clear();
#endif
	main_system_message("ROM RESET");
}

void mainui_request_quit(void)
{
	main_exit = TRUE;
}

boole mainui_get_video_dump_active(void)
{
#ifdef ENABLE_VCAP
	return main_isvcap;
#else
	return FALSE;
#endif
}

char const* mainui_get_video_dump_file(void)
{
#ifdef ENABLE_VCAP
	return avconv_get_filename();
#else
	return "";
#endif
}

char const* mainui_get_video_dump_active_file(void)
{
#ifdef ENABLE_VCAP
	return avconv_get_active_filename();
#else
	return "";
#endif
}

char const* mainui_get_video_dump_status(void)
{
#ifdef ENABLE_VCAP
	if (main_vcap_finish != 0U){ return MAIN_VCAP_FINISH_TEXT; }
	return avconv_get_status();
#else
	return "VIDEO DUMP IS DISABLED IN THIS BUILD.";
#endif
}

boole mainui_get_video_dump_autoinc(void)
{
#ifdef ENABLE_VCAP
	return avconv_get_autoinc();
#else
	return FALSE;
#endif
}

boole mainui_get_video_dump_reset_first(void)
{
#ifdef ENABLE_VCAP
	return main_cfg.video_dump_reset_first;
#else
	return FALSE;
#endif
}

boole mainui_get_video_dump_omit_messages(void)
{
 return main_cfg.video_dump_omit_messages;
}

void mainui_set_video_dump_omit_messages(boole enable)
{
 main_cfg.video_dump_omit_messages=enable?TRUE:FALSE;
#ifdef ENABLE_VCAP
 avconv_set_omit_messages(main_cfg.video_dump_omit_messages);
#endif
 main_cfg_mark_dirty();
}

#ifdef ENABLE_VCAP
static void main_video_dump_finish(void)
{
	main_vcap_finish = 0U;
	avconv_finalize();
	if (avconv_get_status()[0] != 0){
		main_system_message("%s", avconv_get_status());
	}else{
		main_system_message("VIDEO DUMP STOPPED");
	}
}

/* Call after presenting a frame */
static void main_video_dump_tick(void)
{
	if (main_vcap_finish == 0U){ return; }
	main_vcap_finish--;
	if (main_vcap_finish == 0U){ main_video_dump_finish(); }
}
#endif

static void main_video_dump_set_active(boole active, boole reset_first)
{
#ifdef ENABLE_VCAP
	if (active){
		if (main_vcap_finish != 0U){ main_video_dump_finish(); }
		if (!main_isvcap){
			/* Reset while capture is still disabled so the recording starts at
			 * the first post-reset emulation frame rather than including reload
			 * work or the previous game's final frame. */
			if (reset_first && main_cfg.video_dump_reset_first){
				mainui_reset_rom();
			}
			main_system_message("VIDEO DUMP STARTED");
		}
		main_isvcap = TRUE;
	}else{
		if (main_isvcap){
			if (main_headless || !avconv_is_initialized()){
				main_video_dump_finish();
			}else{
				main_vcap_finish = MAIN_VCAP_FINISH_FRAMES;
				main_system_message(MAIN_VCAP_FINISH_TEXT);
			}
		}
		main_isvcap = FALSE;
	}
#else
	(void)active;
	(void)reset_first;
#endif
}

void mainui_set_video_dump_active(boole active)
{
#ifdef ENABLE_ICAP
 /* Manual video controls take ownership away from input replay. */
 main_input_replay_video = FALSE;
#endif
 main_video_dump_set_active(active, TRUE);
}

void mainui_set_video_dump_file(char const* name)
{
#ifdef ENABLE_VCAP
	avconv_set_filename(name);
	main_cfg_mark_dirty();
#else
	(void)name;
#endif
}

void mainui_set_video_dump_autoinc(boole enable)
{
#ifdef ENABLE_VCAP
	avconv_set_autoinc(enable);
	main_cfg_mark_dirty();
#else
	(void)enable;
#endif
}

void mainui_set_video_dump_reset_first(boole enable)
{
#ifdef ENABLE_VCAP
	main_cfg.video_dump_reset_first = enable ? TRUE : FALSE;
	main_cfg_mark_dirty();
#else
	(void)enable;
#endif
}

boole mainui_get_input_capture_active(void)
{
#ifdef ENABLE_ICAP
	return main_input_capture_active;
#else
	return FALSE;
#endif
}

void mainui_set_input_capture_active(boole active)
{
#ifdef ENABLE_ICAP
 if (active){ (void)mainui_start_input_record("input.cic", TRUE); }
 else{
  main_input_start_error = "";
  capture_reset();
  main_input_capture_active = FALSE;
  if (main_input_replay_video){ main_video_dump_set_active(FALSE, FALSE); }
  main_input_replay_video = FALSE;
  main_system_message("INPUT SESSION STOPPED");
 }
#else
 (void)active;
#endif
}

#ifdef ENABLE_ICAP
static void main_input_movie_finished(void)
{
 main_ispause=TRUE; main_isadvfr=FALSE; main_gui_pause_owned=FALSE;
 main_input_capture_active=FALSE;
 if (main_input_replay_video){ main_video_dump_set_active(FALSE,FALSE); }
 main_input_replay_video=FALSE;
 api_server_notify_run_stopped();
 main_system_message("%s",capture_get_status());
}
#endif

boole mainui_get_input_movie_compact(void){return main_cfg.input_movie_compact;}
void mainui_set_input_movie_compact(boole compact){
 main_cfg.input_movie_compact=compact?TRUE:FALSE;
 main_cfg_mark_dirty();
}

boole mainui_start_input_record(char const* file, boole reset_first)
{
#ifdef ENABLE_ICAP
#ifdef ENABLE_DEBUGGER
 if (logical_test_active()){ main_input_start_error="Stop logical tests before starting a movie."; return FALSE; }
#endif
 main_input_start_error = "";
 if (main_np_session_active){
  main_input_start_error = "Stop netplay before recording input.";
  return FALSE;
 }
 capture_set_compact(main_cfg.input_movie_compact);
 if (!capture_start_ex(file, FALSE, reset_first)){ return FALSE; }
 if (main_input_replay_video){ main_video_dump_set_active(FALSE, FALSE); }
 main_input_replay_video = FALSE;
 main_input_capture_active = TRUE;
 main_input_private_storage = TRUE;
 main_ispause = FALSE;
 main_isadvfr = FALSE;
 main_system_message("INPUT RECORDING STARTED");
 return TRUE;
#else
 (void)file; (void)reset_first; return FALSE;
#endif
}

boole mainui_start_input_replay(char const* file, boole reset_first, boole record_video)
{
#if defined(ENABLE_ICAP) && defined(ENABLE_IREP)
#ifdef ENABLE_DEBUGGER
 if (logical_test_active()){ main_input_start_error="Stop logical tests before starting a movie."; return FALSE; }
#endif
 main_input_start_error = "";
 if (main_np_session_active){
  main_input_start_error = "Stop netplay before input replay.";
  return FALSE;
 }
 /* An unrelated video session must not be reset, joined, or finalized here. */
 if (mainui_get_video_dump_active() && !main_input_replay_video){
  main_input_start_error = "Stop the current video recording before input replay.";
  main_system_error("STOP VIDEO RECORDING BEFORE STARTING INPUT REPLAY");
  return FALSE;
 }
 if (!capture_start_ex(file, TRUE, FALSE)){ return FALSE; }
 if (main_input_replay_video){ main_video_dump_set_active(FALSE, FALSE); }
 main_input_replay_video = FALSE;
 (void)reset_first; /* Replay always restores its recorded starting state. */
 if (record_video){
  main_video_dump_set_active(TRUE, FALSE);
  main_input_replay_video = mainui_get_video_dump_active();
 }
 main_input_capture_active = TRUE;
 main_input_private_storage = TRUE;
 main_ispause = FALSE;
 main_isadvfr = FALSE;
 main_system_message("INPUT REPLAY STARTED");
 return TRUE;
#else
 (void)file; (void)reset_first; (void)record_video; return FALSE;
#endif
}

boole mainui_get_input_replaying(void)
{
#ifdef ENABLE_ICAP
 return capture_is_replaying();
#else
 return FALSE;
#endif
}

char const* mainui_get_input_capture_status(void)
{
#ifdef ENABLE_ICAP
 return main_input_start_error[0] ? main_input_start_error : capture_get_status();
#else
 return "Input capture is disabled in this build.";
#endif
}

char const* mainui_get_input_capture_file(void)
{
#ifdef ENABLE_ICAP
	return capture_get_filename();
#else
	return "";
#endif
}

static boole main_screenshot_build_path(char* out, auint out_size)
{
	auint i;
	FILE* fp;
	char base[APPCFG_PATH_MAX + 32U];
	char candidate[APPCFG_PATH_MAX + 96U];
	char stem[64];
	auint j = 0U;
	if ((out == NULL) || (out_size == 0U)){ return FALSE; }
	if (main_cfg.screenshot_path[0] != 0){
		main_copy_str(base, sizeof(base), main_cfg.screenshot_path);
	}else{
		main_copy_str(base, sizeof(base), "screenshots");
	}
	if (!main_mkdirs(base)){ return FALSE; }
	while ((j < (sizeof(stem) - 1U)) && (main_rom_name[j] != 0)){
		char c = main_rom_name[j];
		if (!(isalnum((unsigned char)c) || (c == '_') || (c == '-'))){ c = '_'; }
		stem[j] = c;
		j++;
	}
	if (j == 0U){ strcpy(stem, "cuzebox"); }
	else{ stem[j] = 0; }
	for (i = 0U; i < 10000U; i++){
		snprintf(candidate, sizeof(candidate), "%s/%s_shot_%04u.png", base, stem, (unsigned)i);
		fp = fopen(candidate, "rb");
		if (fp == NULL){
			strncpy(out, candidate, out_size - 1U);
			out[out_size - 1U] = 0;
			return TRUE;
		}
		fclose(fp);
	}
	return FALSE;
}

static boole main_save_screenshot_pixels(char const* path, uint32 const* pixels, auint pitch, auint texw, auint texh,boole gui)
{
#ifdef TARGET_EMSCRIPTEN
    /* MEMFS retains each saved file until tab closure. No file-writing tools
     * in the gameplay web build, including shortcut-driven screenshots. */
    (void)path; (void)pixels; (void)pitch; (void)texw; (void)texh;(void)gui;
    return FALSE;
#else
	guicore_pixfmt_t pixfmt;
	SDL_Surface* surf;
	uint32 rmask;
	uint32 gmask;
	uint32 bmask;
	char dirbuf[APPCFG_PATH_MAX + 64U];
	char* slash;
	if ((path == NULL) || (path[0] == 0)){ return FALSE; }
	main_copy_str(dirbuf, sizeof(dirbuf), path);
	slash = strrchr(dirbuf, '/');
#ifdef WIN32
	{
		char* bslash = strrchr(dirbuf, '\\');
		if ((bslash != NULL) && ((slash == NULL) || (bslash > slash))){ slash = bslash; }
	}
#endif
	if (slash != NULL){
		*slash = 0;
		if (dirbuf[0] != 0){
			if (!main_mkdirs(dirbuf)){ return FALSE; }
		}
	}
	guicore_getpixfmt(&pixfmt);
	if (!SDL_strcasecmp(strrchr(path,'.') ? strrchr(path,'.') : "", ".png")){
		uint8* png=NULL;auint bytes=0U;FILE* f;boole ok;
		if(!screenshot_png_encode(pixels,pitch,texw,texh,pixfmt.rsh,pixfmt.gsh,pixfmt.bsh,&png,&bytes))return FALSE;
		{char meta[1400];mainui_screenshot_metadata(meta,sizeof(meta),texw,texh,FALSE,gui);
		 if(!screenshot_png_annotate(&png,&bytes,meta)){free(png);return FALSE;}}
		f=fopen(path,"wb");if(!f){free(png);return FALSE;}
		ok=fwrite(png,1U,bytes,f)==bytes;
		if(fclose(f)!=0)ok=FALSE;
		free(png);return ok;
	}
	rmask = 0xFFUL << pixfmt.rsh;
	gmask = 0xFFUL << pixfmt.gsh;
	bmask = 0xFFUL << pixfmt.bsh;
	surf = SDL_CreateRGBSurfaceFrom((void*)pixels, (int)texw, (int)texh, 32, (int)(pitch * sizeof(uint32)), rmask, gmask, bmask, 0U);
	if (surf == NULL){ return FALSE; }
	if (SDL_SaveBMP(surf, path) != 0){
		SDL_FreeSurface(surf);
		return FALSE;
	}
	SDL_FreeSurface(surf);
	return TRUE;
#endif
}

static boole main_capture_game_screenshot(uint32** pixels,auint* w,auint* h)
{
 return main_cfg.screenshot_bypass_filters ? frame_capture_cycle_pixels_ex(pixels,w,h,
     main_cfg.screenshot_x_width,main_cfg.screenshot_y_scale,main_cfg.screenshot_sampling) :
     guicore_capture_game_pixels(pixels,w,h);
}

static boole main_save_screenshot_to_path(char const* path)
{
 uint32* pixels;
 auint w, h;
 boole ok;
 /* Explicit non-PNG paths retain the historical BMP export for old tools,
  * including extensionless filenames. Automatic screenshots use PNG. */
 char const* ext=path?strrchr(path,'.'):NULL;
 boole bmp=!ext||SDL_strcasecmp(ext,".png");
 if(!path||!*path)return FALSE;
 if (!(bmp ? guicore_capture_pixels(&pixels,&w,&h) : main_capture_game_screenshot(&pixels,&w,&h)))return FALSE;
 ok = main_save_screenshot_pixels(path, pixels, w, w, h,FALSE);
 free(pixels);
 return ok;
}

boole mainui_get_screenshot_include_gui(void){ return main_cfg.screenshot_include_gui; }
boole mainui_get_screenshot_bypass_filters(void){ return main_cfg.screenshot_bypass_filters; }
auint mainui_get_screenshot_x_width(void){return main_cfg.screenshot_x_width;}
auint mainui_get_screenshot_y_scale(void){return main_cfg.screenshot_y_scale;}
auint mainui_get_screenshot_sampling(void){return main_cfg.screenshot_sampling;}
boole mainui_set_screenshot_scale(auint w,auint y,auint sampling)
{
 if(w<1U||w>2880U||y<1U||y>10U||sampling>2U)return FALSE;
 main_cfg.screenshot_x_width=w;main_cfg.screenshot_y_scale=y;main_cfg.screenshot_sampling=sampling;
 main_cfg_mark_dirty();return TRUE;
}

void mainui_screenshot_metadata(char* json,auint cap,auint width,auint height,boole legacy,boole gui)
{
 auint first,rows,fields,pw,ph;boole valid,interlaced;
 boole cycle=!legacy&&!gui&&main_cfg.screenshot_bypass_filters;
 frame_capture_geometry(&first,&rows,&valid,&interlaced);fields=interlaced?2U:1U;
 pw=cycle?main_cfg.screenshot_x_width:width;ph=cycle?rows*main_cfg.screenshot_y_scale:height;
 snprintf(json,cap,"{\"schema\":\"cuex-shot-1\",\"path\":\"%s\",\"filters_bypassed\":%u,\"scale_applied\":%u,\"source_valid\":%u,\"source_cycle_begin\":%u,\"source_width_cycles\":%u,\"source_row_first\":%u,\"source_rows\":%u,\"source_fields\":%u,\"requested_x_width\":%u,\"requested_y_scale\":%u,\"sampling\":\"%s\",\"x_scale_num\":%u,\"x_scale_den\":%u,\"y_scale_num\":%u,\"y_scale_den\":%u,\"pre_rotation_width\":%u,\"pre_rotation_height\":%u,\"width\":%u,\"height\":%u,\"jamma_flags\":%u,\"cycle_exact_x\":%u}",
 legacy?"legacy_bmp":gui?"gui":cycle?"cycle":"display",cycle,cycle,cycle&&valid,
 cycle?299U:0U,cycle?1440U:0U,cycle?first:0U,cycle?rows:0U,cycle?fields:0U,
 main_cfg.screenshot_x_width,main_cfg.screenshot_y_scale,shot_sampling_name(main_cfg.screenshot_sampling),
 cycle?pw:0U,cycle?1440U:0U,cycle?main_cfg.screenshot_y_scale:0U,cycle?fields:0U,
 pw,ph,width,height,(unsigned)guicore_get_jamma(),cycle&&pw==1440U);
}

boole mainui_screenshot_settings(char const* args,char* json,auint cap)
{
 char op[24]="STATUS",key[32]="",value[32]="",extra[2];int n;
 auint w=main_cfg.screenshot_x_width,y=main_cfg.screenshot_y_scale,s=main_cfg.screenshot_sampling,i,pos;
 n=sscanf(args?args:"","%23s %31s %31s %1s",op,key,value,extra);
 if(!SDL_strcasecmp(op,"PRESET")&&n==2){
  for(i=0U;i<SHOT_PRESET_COUNT;i++)if(!SDL_strcasecmp(key,shot_preset_name(i)))break;
  if(i==SHOT_PRESET_COUNT)return FALSE;
  mainui_set_screenshot_scale(shot_preset_width(i),shot_preset_y(i),s);
 }else if(!SDL_strcasecmp(op,"SET")&&n==3){
  char* end;unsigned long v=strtoul(value,&end,10);
  if(!SDL_strcasecmp(key,"SAMPLING")){
   for(s=0U;s<3U;s++)if(!SDL_strcasecmp(value,shot_sampling_name(s)))break;
   if(s==3U)return FALSE;
  }else{
   if(!value[0]||*end||value[0]=='-'||v>2880UL)return FALSE;
   if(!SDL_strcasecmp(key,"X_WIDTH"))w=(auint)v;
   else if(!SDL_strcasecmp(key,"Y_SCALE"))y=(auint)v;
   else if(!SDL_strcasecmp(key,"BYPASS_FILTERS")&&v<=1UL)mainui_set_screenshot_bypass_filters(v!=0);
   else if(!SDL_strcasecmp(key,"INCLUDE_GUI")&&v<=1UL)mainui_set_screenshot_include_gui(v!=0);
   else return FALSE;
  }
  if(!mainui_set_screenshot_scale(w,y,s))return FALSE;
 }else if(SDL_strcasecmp(op,"STATUS")||n>1)return FALSE;
 w=main_cfg.screenshot_x_width;y=main_cfg.screenshot_y_scale;s=main_cfg.screenshot_sampling;
 pos=(auint)snprintf(json,cap,"{\"ok\":1,\"x_width\":%u,\"y_scale\":%u,\"sampling\":\"%s\",\"bypass_filters\":%u,\"include_gui\":%u,\"preset\":\"%s\",\"x_min\":1,\"x_max\":2880,\"y_min\":1,\"y_max\":10,\"x_choices\":[",w,y,shot_sampling_name(s),main_cfg.screenshot_bypass_filters,main_cfg.screenshot_include_gui,shot_preset_name(shot_preset_index(w,y)));
 for(i=0U;i<SHOT_WIDTH_COUNT&&pos<cap;i++)pos+=(auint)snprintf(json+pos,cap-pos,"%s%u",i?",":"",shot_width(i));
 if(pos<cap)pos+=(auint)snprintf(json+pos,cap-pos,"],\"sampling_choices\":[\"NEAREST\",\"AREA\",\"LINEAR\"],\"presets\":[");
 for(i=0U;i<SHOT_PRESET_COUNT&&pos<cap;i++)pos+=(auint)snprintf(json+pos,cap-pos,"%s{\"name\":\"%s\",\"x_width\":%u,\"y_scale\":%u}",i?",":"",shot_preset_name(i),shot_preset_width(i),shot_preset_y(i));
 if(pos<cap)pos+=(auint)snprintf(json+pos,cap-pos,"]}");
 return pos<cap;
}
void mainui_set_screenshot_bypass_filters(boole enable)
{
 main_cfg.screenshot_bypass_filters=enable;main_cfg_mark_dirty();
}
void mainui_set_screenshot_include_gui(boole enable)
{
 main_cfg.screenshot_include_gui = enable;
 main_cfg_mark_dirty();
}

boole mainui_save_screenshot_gui(uint32 const* pixels, auint pitch, auint width, auint height, char* out_path, auint out_size)
{
 char path[APPCFG_PATH_MAX + 64U];
 uint32* game = NULL;
 boole ok;
 if (!main_screenshot_build_path(path, sizeof(path))){ return FALSE; }
 if (!main_cfg.screenshot_include_gui){
  if (!main_capture_game_screenshot(&game, &width, &height)){ return FALSE; }
  pixels = game;
  pitch = width;
 }
 if (!pixels || pitch < width || width == 0U || height == 0U){ free(game); return FALSE; }
 ok = main_save_screenshot_pixels(path, pixels, pitch, width, height,main_cfg.screenshot_include_gui);
 free(game);
 if (ok && out_path != NULL && out_size){ main_copy_str(out_path, out_size, path); }
 return ok; /* GUI reports the result; do not queue a second OSD notification. */
}

boole mainui_save_screenshot_auto(char* out_path, auint out_size)
{
	char pathbuf[APPCFG_PATH_MAX + 64U];
	if (!main_screenshot_build_path(pathbuf, (auint)sizeof(pathbuf))){
		main_system_error("SCREENSHOT FAILED");
		return FALSE;
	}
	if (!main_save_screenshot_to_path(pathbuf)){
		main_system_error("SCREENSHOT FAILED");
		return FALSE;
	}
	if ((out_path != NULL) && (out_size != 0U)){
		strncpy(out_path, pathbuf, out_size - 1U);
		out_path[out_size - 1U] = 0;
	}
	main_system_message("SCREENSHOT SAVED: %s", main_path_basename(pathbuf));
	return TRUE;
}

boole mainui_save_screenshot_file(char const* path)
{
	if (!main_save_screenshot_to_path(path)){
		main_system_error("SCREENSHOT FAILED");
		return FALSE;
	}
	main_system_message("SCREENSHOT SAVED: %s", main_path_basename(path));
	return TRUE;
}

boole mainui_capture_screenshot_png(uint8** out_data,auint* out_size,auint* out_width,auint* out_height)
{
 uint32* pixels=NULL;auint w,h;boole ok;guicore_pixfmt_t fmt;
 if(!out_data||!out_size)return FALSE;
 *out_data=NULL;*out_size=0U;
 if(!main_capture_game_screenshot(&pixels,&w,&h))return FALSE;
 guicore_getpixfmt(&fmt);
 ok=screenshot_png_encode(pixels,w,w,h,fmt.rsh,fmt.gsh,fmt.bsh,out_data,out_size);
 if(ok){char meta[1400];mainui_screenshot_metadata(meta,sizeof(meta),w,h,FALSE,FALSE);
  if(!screenshot_png_annotate(out_data,out_size,meta)){free(*out_data);*out_data=NULL;*out_size=0U;ok=FALSE;}}
 free(pixels);
 if(ok){if(out_width)*out_width=w;if(out_height)*out_height=h;}
 return ok;
}

static void main_bmp_put16(uint8* p, auint v)
{
	p[0] = (uint8)(v & 0xFFU);
	p[1] = (uint8)((v >> 8) & 0xFFU);
}

static void main_bmp_put32(uint8* p, uint32 v)
{
	p[0] = (uint8)(v & 0xFFU);
	p[1] = (uint8)((v >> 8) & 0xFFU);
	p[2] = (uint8)((v >> 16) & 0xFFU);
	p[3] = (uint8)((v >> 24) & 0xFFU);
}

/* Encodes w x h native pixels as a 24-bit BMP and frees pixels. */
static boole main_encode_bmp24(uint32* pixels, auint w, auint h, uint8** out_data, auint* out_size, auint* out_width, auint* out_height)
{
	guicore_pixfmt_t pixfmt;
	uint8* bmp;
	auint pitch, row_bytes, image_bytes, total;
	auint x, y;
	if ((w == 0U) || (h == 0U)){ free(pixels); return FALSE; }
	pitch = w;
	row_bytes = ((w * 3U) + 3U) & ~3U;
	image_bytes = row_bytes * h;
	total = 54U + image_bytes;
	if ((image_bytes / h) != row_bytes || total < image_bytes){ free(pixels); return FALSE; }
	bmp = (uint8*)malloc(total);
	if (bmp == NULL){ free(pixels); return FALSE; }
	memset(bmp, 0, total);
	/* BITMAPFILEHEADER */
	bmp[0] = 'B'; bmp[1] = 'M';
	main_bmp_put32(bmp + 2U, (uint32)total);
	main_bmp_put32(bmp + 10U, 54U);
	/* BITMAPINFOHEADER: uncompressed 24-bit BGR, bottom-up. */
	main_bmp_put32(bmp + 14U, 40U);
	main_bmp_put32(bmp + 18U, (uint32)w);
	main_bmp_put32(bmp + 22U, (uint32)h);
	main_bmp_put16(bmp + 26U, 1U);
	main_bmp_put16(bmp + 28U, 24U);
	main_bmp_put32(bmp + 34U, (uint32)image_bytes);
	guicore_getpixfmt(&pixfmt);
	for (y = 0U; y < h; ++y){
		uint32 const* src = pixels + ((h - 1U - y) * pitch);
		uint8* dst = bmp + 54U + (y * row_bytes);
		for (x = 0U; x < w; ++x){
			uint32 c = src[x];
			dst[(x * 3U) + 0U] = (uint8)((c >> pixfmt.bsh) & 0xFFU);
			dst[(x * 3U) + 1U] = (uint8)((c >> pixfmt.gsh) & 0xFFU);
			dst[(x * 3U) + 2U] = (uint8)((c >> pixfmt.rsh) & 0xFFU);
		}
	}
	*out_data = bmp;
	free(pixels);
	*out_size = total;
	if (out_width != NULL){ *out_width = w; }
	if (out_height != NULL){ *out_height = h; }
	return TRUE;
}

boole mainui_capture_screenshot_bmp(uint8** out_data, auint* out_size, auint* out_width, auint* out_height)
{
	uint32* pixels;
	auint w, h;
	if ((out_data == NULL) || (out_size == NULL)){ return FALSE; }
	*out_data = NULL;
	*out_size = 0U;
	if (!guicore_capture_pixels(&pixels, &w, &h)){ return FALSE; }
	return main_encode_bmp24(pixels, w, h, out_data, out_size, out_width, out_height);
}

boole mainui_capture_framebuffer_bmp(uint8** out_data, auint* out_size, auint* out_width, auint* out_height)
{
	uint32* pixels;
	auint w, h;
	if ((out_data == NULL) || (out_size == NULL)){ return FALSE; }
	*out_data = NULL;
	*out_size = 0U;
	if (!frame_capture_game_image(&pixels, &w, &h)){ return FALSE; }
	return main_encode_bmp24(pixels, w, h, out_data, out_size, out_width, out_height);
}

boole mainui_get_config_dirty(void)
{
	return main_cfg_dirty;
}

void mainui_set_display_gameonly(boole enable)
{
	if (main_cfg.display_gameonly == enable){ return; }
	main_cfg.display_gameonly = enable;
	main_system_message(enable ? "GAME-ONLY LAYOUT ENABLED" : "GAME-ONLY LAYOUT DISABLED");
	main_cfg_apply_runtime_later();
}

void mainui_set_display_fullscreen(boole enable)
{
	if (main_cfg.display_fullscreen == enable){ return; }
	main_cfg.display_fullscreen = enable;
	main_system_message(enable ? "FULLSCREEN ENABLED" : "FULLSCREEN DISABLED");
	main_cfg_apply_runtime_later();
}

void mainui_set_system_messages(boole enable)
{
	if (main_cfg.display_system_messages == enable){ return; }
	main_cfg.display_system_messages = enable;
	textgui_log_set_enabled(enable);
	main_cfg_mark_dirty();
}

void mainui_set_log_verbosity(auint level)
{
 if (level > CU_LOG_TRACE){ level = CU_LOG_INFO; }
 if (main_cfg.log_verbosity == level){ return; }
 main_cfg.log_verbosity = level;
 textgui_log_set_level(level);
 main_cfg_mark_dirty();
}

void mainui_set_gui_gamepad_enable(boole enable)
{
	if (main_cfg.gui_gamepad_enable == enable){ return; }
	main_cfg.gui_gamepad_enable = enable;
	main_system_message(enable ? "GUI GAMEPAD ENABLED" : "GUI GAMEPAD DISABLED");
	main_cfg_mark_dirty();
}

void mainui_set_gui_gamepad_speed_pct(auint percent)
{
	if (percent < 10U){ percent = 10U; }
	if (percent > 200U){ percent = 200U; }
	if (main_cfg.gui_gamepad_speed_pct == percent){ return; }
	main_cfg.gui_gamepad_speed_pct = percent;
	main_cfg_mark_dirty();
}

void mainui_set_gui_pause_while_open(boole enable)
{
	if (main_cfg.gui_pause_while_open == enable){ return; }
	main_cfg.gui_pause_while_open = enable;
	main_system_message(enable ? "PAUSE WHILE GUI OPEN ENABLED" : "PAUSE WHILE GUI OPEN DISABLED");
	main_cfg_mark_dirty();
}

void mainui_set_gui_hover_help(boole enable)
{
	if (main_cfg.gui_hover_help == enable){ return; }
	main_cfg.gui_hover_help = enable;
	main_system_message(enable ? "HOVER HELP ENABLED" : "HOVER HELP DISABLED");
	main_cfg_mark_dirty();
}

void mainui_set_gui_virtual_keyboard(boole enable)
{
	if (main_cfg.gui_virtual_keyboard == enable){ return; }
	main_cfg.gui_virtual_keyboard = enable;
	main_system_message(enable ? "VIRTUAL KEYBOARD ENABLED" : "VIRTUAL KEYBOARD DISABLED");
	main_cfg_mark_dirty();
}

auint mainui_get_emulation_speed_pct(void){ return main_cfg.emulation_speed_pct; }

auint mainui_get_effective_emulation_speed_pct(void)
{
 /* Netplay and deterministic movie replay retain their normal pacing. Fast
  * loading and explicitly unthrottled headless runs bypass slow play too. */
 if (main_np_session_active || main_rpl_active() || main_acceleration_active || (main_headless && main_unthrottled)) return 100U;
#ifdef ENABLE_ICAP
 if (capture_is_replaying()) return 100U;
#endif
 return main_cfg.emulation_speed_pct;
}

void mainui_set_emulation_speed_pct(auint percent)
{
 if (percent != 25U && percent != 50U && percent != 75U && percent != 100U) return;
 if (main_cfg.emulation_speed_pct == percent) return;
 main_cfg.emulation_speed_pct = percent;
 main_speed_phase = 0U;
 main_system_message("EMULATION SPEED %u%% (VIDEO EXPORT STAYS NORMAL)", (unsigned)percent);
 main_cfg_apply_runtime_later();
}

void mainui_set_frame_rate_limiter(boole enable)
{
	if (main_cfg.frame_rate_limiter == enable){ return; }
	main_cfg.frame_rate_limiter = enable;
	main_system_message(enable ? "FRAME RATE LIMITER ENABLED" : "FRAME RATE LIMITER DISABLED");
	/* Changing the limiter changes GUICORE_NOVSYNC, which recreates the SDL
	** renderer.  This setter can be called while MicroUI is being rendered into
	** the currently locked texture, so applying it immediately would destroy
	** that texture/renderer underneath guicore_update().  Defer display
	** reinitialization until guicore_update() has returned. */
	main_cfg_apply_runtime_later();
}

auint mainui_get_interlace_mode(void) { return main_cfg.interlace_mode; }
auint mainui_get_interlace_presentation(void) { return main_cfg.interlace_presentation; }
void mainui_set_interlace_mode(auint mode)
{
 if(mode>3U || main_cfg.interlace_mode==mode) return;
 main_cfg.interlace_mode=mode;
 main_interlace_apply_policy();
 main_cfg_mark_dirty();
}
void mainui_set_interlace_presentation(auint mode)
{
 if(mode>2U || main_cfg.interlace_presentation==mode) return;
 main_cfg.interlace_presentation=mode;
 main_interlace_apply_policy();
 main_cfg_mark_dirty();
}
boole mainui_get_tv_sync_pll(void) { return main_cfg.tv_sync_pll; }
auint mainui_get_tv_sync_recovery(void) { return main_cfg.tv_sync_recovery; }

auint mainui_get_tv_sync_strength(void) { return main_cfg.tv_sync_strength; }

void mainui_set_tv_sync_strength(auint percent)
{
	if (percent > 100U) percent = 100U;
	if (main_cfg.tv_sync_strength == percent) return;
	main_cfg.tv_sync_strength = percent;
	cu_avr_set_tv_sync_strength(percent);
	frame_invalidate_merge();
	main_cfg_mark_dirty();
}

void mainui_set_tv_sync_recovery(auint percent)
{
	if (percent < 25U) percent = 25U;
	if (percent > 800U) percent = 800U;
	if (main_cfg.tv_sync_recovery == percent) return;
	main_cfg.tv_sync_recovery = percent;
	cu_avr_set_tv_sync_recovery(percent);
	frame_invalidate_merge();
	main_cfg_mark_dirty();
}

void mainui_set_tv_sync_pll(boole enable)
{
	if (main_cfg.tv_sync_pll == enable) return;
	main_cfg.tv_sync_pll = enable;
	cu_avr_set_tv_sync(enable);
	frame_invalidate_merge();
	main_cfg_mark_dirty();
}

void mainui_set_frame_merge(boole enable)
{
	if (main_cfg.frame_merge == enable){ return; }
	main_cfg.frame_merge = enable;
	main_system_message(enable ? "FRAME MERGE ENABLED" : "FRAME MERGE DISABLED");
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_render_path(auint mode)
{
	if (mode > RENDER_PATH_STAGED){ mode = RENDER_PATH_STAGED; }
	if (main_cfg.render_path == mode){ return; }
	main_cfg.render_path = mode;
	main_cfg_apply_runtime_later();
}

void mainui_set_input_kbuzem(boole enable)
{
	if (main_cfg.input_kbuzem == enable){ return; }
	main_cfg.input_kbuzem = enable;
	main_cfg_apply_runtime();
	main_system_message(enable ? "KEYBOARD PASSTHROUGH ENABLED" : "KEYBOARD PASSTHROUGH DISABLED");
	main_cfg_mark_dirty();
}

void mainui_set_input_player2alloc(boole enable)
{
	if (main_cfg.input_player2alloc == enable){ return; }
	main_cfg.input_player2alloc = enable;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_freqscale(boole enable)
{
	if (main_cfg.audio_freqscale == enable){ return; }
	main_cfg.audio_freqscale = enable;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_s16(boole enable)
{
	if (main_cfg.audio_s16 == enable){ return; }
	main_cfg.audio_s16 = enable;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_output_rate(auint mode)
{
	if (mode > AUDIO_OUTRATE_96000){ mode = AUDIO_OUTRATE_48000; }
	if (main_cfg.audio_output_rate == mode){ return; }
	main_cfg.audio_output_rate = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_latency(auint mode)
{
	if (mode > AUDIO_LATENCY_SAFE){ mode = AUDIO_LATENCY_NORMAL; }
	if (main_cfg.audio_latency == mode){ return; }
	main_cfg.audio_latency = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_resampler(auint mode)
{
	if (mode > AUDIO_RESAMPLER_CUBIC){ mode = AUDIO_RESAMPLER_LINEAR; }
	if (main_cfg.audio_resampler == mode){ return; }
	main_cfg.audio_resampler = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_dcblock(boole enable)
{
	if (main_cfg.audio_dcblock == enable){ return; }
	main_cfg.audio_dcblock = enable;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_lowpass(auint mode)
{
	if (mode > AUDIO_LOWPASS_STRONG){ mode = AUDIO_LOWPASS_LIGHT; }
	if (main_cfg.audio_lowpass == mode){ return; }
	main_cfg.audio_lowpass = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_lowpass_quality(auint mode)
{
	if (mode > AUDIO_LOWPASS_QUALITY_HQ){ mode = AUDIO_LOWPASS_QUALITY_HQ; }
	if (main_cfg.audio_lowpass_quality == mode){ return; }
	main_cfg.audio_lowpass_quality = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_monitor_mode(auint mode)
{
	if (mode > AUDIO_MONITOR_STEREO){ mode = AUDIO_MONITOR_STEREO; }
	if (main_cfg.audio_monitor_mode == mode){ return; }
	main_cfg.audio_monitor_mode = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_monitor_width(auint percent)
{
	if (percent > 200U){ percent = 200U; }
	if (main_cfg.audio_monitor_width == percent){ return; }
	main_cfg.audio_monitor_width = percent;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_reverb(auint mode)
{
	if (mode > AUDIO_REVERB_STRONG){ mode = AUDIO_REVERB_OFF; }
	if (main_cfg.audio_reverb == mode){ return; }
	main_cfg.audio_reverb = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_audio_master_volume(auint percent)
{
	if (percent > 200U){ percent = 200U; }
	if (main_cfg.audio_master_volume == percent){ return; }
	main_cfg.audio_master_volume = percent;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_mouse_enable(boole enable)
{
	enable = enable ? TRUE : FALSE;
	main_rom_mouse_user_override = TRUE;
	if (!enable){ main_rom_mouse_auto = FALSE; }
	if ((main_cfg.mouse_enable == enable) && ((cu_mouse_get_enabled() != 0U) == enable) && ((!enable) || (main_cfg.mouse_scale != 0U))){ return; }
	main_cfg.mouse_enable = enable;
	if (enable && (main_cfg.mouse_scale == 0U)){
		main_cfg.mouse_scale = 1U;
	}
	if (!enable){ main_cfg.mouse_scale = 0U; }
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_mouse_scale(auint scale)
{
	boole need_enable;
	if (scale > 5U){ scale = 5U; }
	need_enable = ((!main_cfg.mouse_enable) && (!main_rom_mouse_auto) && (scale != 0U));
	if ((!need_enable) && (main_cfg.mouse_scale == scale)){ return; }
	if (need_enable){
		main_cfg.mouse_enable = TRUE;
	}
	main_cfg.mouse_scale = scale;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_mouse_hide_cursor(boole enable)
{
	enable = enable ? TRUE : FALSE;
	if ((main_cfg.mouse_hide_cursor == enable) && (cu_mouse_get_hide_host_cursor() == enable)){ return; }
	main_cfg.mouse_hide_cursor = enable;
	cu_mouse_set_hide_host_cursor(enable);
	main_cfg_mark_dirty();
}

void mainui_set_mouse_trap_cursor(boole enable)
{
	enable = enable ? TRUE : FALSE;
	if ((main_cfg.mouse_trap_cursor == enable) && (cu_mouse_get_trap_host_cursor() == enable)){ return; }
	main_cfg.mouse_trap_cursor = enable;
	cu_mouse_set_trap_host_cursor(enable);
	main_cfg_mark_dirty();
}

void mainui_set_filter_pre_mode(auint mode)
{
	if (mode > (auint)FILTER_PRE_BLACK_WHITE){ mode = (auint)FILTER_PRE_NONE; }
	if (main_cfg.filter_pre_mode == mode){ return; }
	main_cfg.filter_pre_mode = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_filter_scale_mode(auint mode)
{
	if (mode > FILTER_SCALE_XBR2X){ mode = FILTER_SCALE_NONE; }
	if (main_cfg.filter_scale_mode == mode){ return; }
	main_cfg.filter_scale_mode = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_filter_crt_mode(auint mode)
{
	if ((mode == 7U) || (mode == 8U) || (mode > FILTER_CRT_MODE_MAX)){ mode = FILTER_CRT_NONE; }
	if (main_cfg.filter_crt_mode == mode){ return; }
	main_cfg.filter_crt_mode = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_spiram_pages_mode(auint mode)
{
	if (mode > 9U){ mode = 0U; }
	if (main_cfg.spiram_pages_mode == mode){ return; }
	main_cfg.spiram_pages_mode = mode;
	main_cfg_mark_dirty();
	if (main_loaded_rom_path[0] != 0){
		(void)main_load_rom_file_internal(main_loaded_rom_path);
	}else{
		main_apply_spiram_policy(main_rom_is_uze, main_rom_head.spiram_banks);
	}
}

boole mainui_get_check_for_updates(void)
{
	return main_cfg.check_for_updates;
}

/* Saved. Turning it off also ends this run's check (see update_check_stop);
** turning it on takes effect from the next start. */
void mainui_set_check_for_updates(boole enable)
{
	enable = enable ? TRUE : FALSE;
	if (!enable){ update_check_stop(); }
	if (main_cfg.check_for_updates == enable){ return; }
	main_cfg.check_for_updates = enable;
	main_cfg_mark_dirty();
}

void mainui_set_sd_allow_new_files(boole enable)
{
	enable = enable ? TRUE : FALSE;
	if (main_cfg.sd_allow_new_files == enable){ return; }
	main_cfg.sd_allow_new_files = enable;
	if (enable){
		/* Save what the card held back so far, before any remount drops it. */
		auint saved;
		filesys_set_sd_allow_new_files(TRUE);
		saved = cu_vfat_commit_refused();
		if (saved != 0U){ main_system_message("SD: %u HELD FILE%s SAVED TO YOUR COMPUTER", (unsigned)saved, (saved == 1U) ? "" : "S"); }
	}
	main_sd_apply_access();
	main_cfg_mark_dirty();
}

/* Takes effect when the card is next mounted, rather than under a running game. */
void mainui_set_sd_subfolders(boole enable)
{
	enable = enable ? TRUE : FALSE;
	if (main_cfg.sd_subfolders == enable){ return; }
	main_cfg.sd_subfolders = enable;
	main_sd_apply_access();
	main_cfg_mark_dirty();
}

void mainui_set_sd_timing_preset(auint preset)
{
	if (preset > CU_SPISD_PRESET_UZE_HINT){ preset = CU_SPISD_PRESET_NORMAL; }
	if (preset == CU_SPISD_PRESET_CUSTOM){ main_sd_model_to_cfg(cu_spisd_model_get()); }
	main_cfg.sd_timing_preset = preset;
	main_sd_apply_policy();
	main_interlace_apply_policy();
	cu_spisd_reset(cu_avr_getcycle());
	main_cfg_mark_dirty();
}

void mainui_set_sd_timing_custom(cu_spisd_model_t const* model)
{
	cu_spisd_model_t m;
	if (model == NULL){ return; }
	m = *model;
	m.preset = CU_SPISD_PRESET_CUSTOM;
	cu_spisd_model_set(&m);
	m = *cu_spisd_model_get();
	m.preset = CU_SPISD_PRESET_CUSTOM;
	main_sd_model_to_cfg(&m);
	cu_spisd_reset(cu_avr_getcycle());
	main_cfg_mark_dirty();
}

void mainui_reset_sd_card(void)
{
	cu_spisd_reset(cu_avr_getcycle());
}

void mainui_set_esp_softap_mode(auint mode)
{
	if (mode > MAINUI_ESP_SOFTAP_MODE_ENABLE){ mode = MAINUI_ESP_SOFTAP_MODE_HINT; }
	if (main_cfg.esp_softap_mode == mode){ return; }
	main_cfg.esp_softap_mode = mode;
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
}

void mainui_set_mic_mode(auint mode)
{
	if (mode > MAINUI_MIC_MODE_ENABLE){ mode = MAINUI_MIC_MODE_HINT; }
	if (main_cfg.mic_mode == mode){ return; }
	main_cfg.mic_mode = mode;
	if (mode == MAINUI_MIC_MODE_DISABLE){
		main_mic_ask_pending = FALSE;
	}
	main_mic_apply_policy();
	main_cfg_mark_dirty();
}

void mainui_set_mic_muted(boole muted)
{
	cu_mic_set_muted(muted);
}

void mainui_set_serial_route(auint route)
{
	if (cu_esp_get_serial_route_selection() == route){ return; }
	cu_esp_set_serial_route(route);
	if (mainui_serial_profile_active()){ (void)mainui_serial_profile_save(); }
	main_cfg_mark_dirty();
}

void mainui_set_serial_esp_model(auint model)
{
	if (cu_esp_get_serial_esp_model() == model){ return; }
	cu_esp_set_serial_esp_model(model);
	main_cfg_mark_dirty();
}

void mainui_set_esp_at_firmware_profile(auint profile)
{
	if (cu_esp_get_at_firmware_profile() == profile){ return; }
	cu_esp_set_at_firmware_profile(profile);
	main_cfg_mark_dirty();
}

const char *mainui_get_config_path(void){ return main_cfgfile; }

const char *mainui_apply_esp_identity(auint slot, const char *cert, const char *key, const char *ca)
{
	cu_state_esp_t *es = cu_esp_get_state();
	char old_cert[ESP_SSL_PATH_MAX], old_key[ESP_SSL_PATH_MAX], old_ca[ESP_SSL_PATH_MAX];
	uint8 old_slot = es->ssl_pki_num[0], old_ca_slot = es->ssl_ca_num[0], old_auth = es->ssl_auth_mode[0];
	const char *error;
	if(slot >= ESP_SSL_SLOT_COUNT) return "INVALID CERTIFICATE SLOT";
	error = cu_esp_validate_identity(cert, key, ca);
	if(error) return error;
	memcpy(old_cert, es->ssl_pki_cert_path[slot], sizeof(old_cert));
	memcpy(old_key, es->ssl_pki_key_path[slot], sizeof(old_key));
	memcpy(old_ca, es->ssl_ca_path[slot], sizeof(old_ca));
	main_copy_str((char *)es->ssl_pki_cert_path[slot], ESP_SSL_PATH_MAX, cert);
	main_copy_str((char *)es->ssl_pki_key_path[slot], ESP_SSL_PATH_MAX, key);
	if(ca[0]) main_copy_str((char *)es->ssl_ca_path[slot], ESP_SSL_PATH_MAX, ca);
	es->ssl_pki_num[0] = (uint8)slot;
	/* Empty CA preserves the active server trust configuration. */
	es->ssl_ca_num[0] = ca[0] ? (uint8)slot : old_ca_slot;
	es->ssl_auth_mode[0] = 3;
	main_cfg_capture_runtime();
	if(!appcfg_save(&main_cfg, main_cfgfile)){
		memcpy(es->ssl_pki_cert_path[slot], old_cert, sizeof(old_cert));
		memcpy(es->ssl_pki_key_path[slot], old_key, sizeof(old_key));
		memcpy(es->ssl_ca_path[slot], old_ca, sizeof(old_ca));
		es->ssl_pki_num[0] = old_slot; es->ssl_ca_num[0] = old_ca_slot; es->ssl_auth_mode[0] = old_auth;
		return "COULD NOT SAVE CONFIG; IDENTITY UNCHANGED";
	}
	main_cfg_dirty = FALSE;
	cu_esp_reset_pin(0, cu_avr_get_state()->cycle);
	cu_esp_reset_pin(1, cu_avr_get_state()->cycle);
	return NULL;
}

void mainui_set_uart_profile(auint profile)
{
	if (cu_esp_get_uart_profile() == profile){ return; }
	cu_esp_set_uart_profile(profile);
	main_cfg_mark_dirty();
}

void mainui_set_host_serial_device_name(char const* name)
{
	cu_esp_set_host_serial_device_name(name);
	main_cfg_mark_dirty();
}

void mainui_set_host_midi_port_name(char const* name)
{
	cu_esp_set_host_midi_port_name(name);
	main_cfg_mark_dirty();
}

void mainui_set_virtual_midi_mode(auint mode)
{
	if (cu_esp_get_virtual_midi_mode() == mode){ return; }
	cu_esp_set_virtual_midi_mode(mode);
	main_cfg_mark_dirty();
}

void mainui_set_virtual_midi_port_name(char const* name)
{
	cu_esp_set_virtual_midi_port_name(name);
	main_cfg_mark_dirty();
}

void mainui_set_tcp_serial_host(char const* host)
{
	cu_esp_set_tcp_serial_host(host);
	main_cfg_mark_dirty();
}

void mainui_set_tcp_serial_port(auint port)
{
	cu_esp_set_tcp_serial_port(port);
	main_cfg_mark_dirty();
}

void mainui_set_tcp_serial_auto_reconnect(boole enable)
{
	cu_esp_set_tcp_serial_auto_reconnect(enable);
	main_cfg_mark_dirty();
}

void mainui_set_tcp_serial_mode(auint mode)
{
	if (cu_esp_get_tcp_serial_mode() == mode){ return; }
	cu_esp_set_tcp_serial_mode(mode);
	main_cfg_mark_dirty();
}

void mainui_set_rom_path(char const* path)
{
	strncpy(main_cfg.rom_path, (path == NULL) ? "" : path, APPCFG_PATH_MAX - 1U);
	main_cfg.rom_path[APPCFG_PATH_MAX - 1U] = 0;
	main_cfg.rom_browse_path[0] = 0; /* Browse the newly chosen library next */
	main_cfg_mark_dirty();
}

void mainui_set_screenshot_path(char const* path)
{
	strncpy(main_cfg.screenshot_path, (path == NULL) ? "" : path, APPCFG_PATH_MAX - 1U);
	main_cfg.screenshot_path[APPCFG_PATH_MAX - 1U] = 0;
	main_cfg_mark_dirty();
}

void mainui_set_save_path(char const* path)
{
	strncpy(main_cfg.save_path, (path == NULL) ? "" : path, APPCFG_PATH_MAX - 1U);
	main_cfg.save_path[APPCFG_PATH_MAX - 1U] = 0;
	main_cfg_mark_dirty();
}

void mainui_set_controllerdb_path(char const* path)
{
	strncpy(main_cfg.controllerdb_path, (path == NULL) ? "" : path, APPCFG_PATH_MAX - 1U);
	main_cfg.controllerdb_path[APPCFG_PATH_MAX - 1U] = 0;
	main_cfg_mark_dirty();
}

boole mainui_reload_controllerdb_now(void)
{
	asint n;
	if (main_cfg.controllerdb_path[0] == 0){
		main_controllerdb_loaded[0] = 0;
		main_system_message("CONTROLLER DB PATH EMPTY");
		return FALSE;
	}
	n = ginput_reload_controllerdb(main_cfg.controllerdb_path);
	if (n >= 0){
		main_copy_str(main_controllerdb_loaded, sizeof(main_controllerdb_loaded), main_cfg.controllerdb_path);
		main_system_message("CONTROLLER DB RELOADED: %d ENTRIES", (int)n);
		return TRUE;
	}
	main_system_error("CONTROLLER DB LOAD FAILED");
	return FALSE;
}

void mainui_set_resident_bootloader_enable(boole enable)
{
	if (main_cfg.resident_bootloader_enable == enable){ return; }
	main_cfg.resident_bootloader_enable = enable;
	main_cfg_mark_dirty();
}

void mainui_set_resident_bootloader_version(auint version)
{
	auint clean = (version == CU_BOOTLOADER_VERSION_V5) ? CU_BOOTLOADER_VERSION_V5 : CU_BOOTLOADER_VERSION_V6;
	main_cli_bootloader_version = 0;
	if (main_cfg.resident_bootloader_version == clean){ return; }
	main_cfg.resident_bootloader_version = clean;
	main_cfg_mark_dirty();
}

void mainui_set_fast_flash(boole enable)
{
	if (main_cfg.fast_flash == enable){ return; }
	main_cfg.fast_flash = enable;
	main_cfg_mark_dirty();
}

void mainui_set_resident_bootloader_file(char const* path)
{
	strncpy(main_cfg.resident_bootloader_file, (path == NULL) ? "" : path, APPCFG_PATH_MAX - 1U);
	main_cfg.resident_bootloader_file[APPCFG_PATH_MAX - 1U] = 0;
	main_cfg_mark_dirty();
}

void mainui_set_remote_roms_host(char const* host)
{
	char prev[APPCFG_PATH_MAX];
	main_copy_str(prev, sizeof(prev), main_cfg.remote_roms_host);
	strncpy(main_cfg.remote_roms_host, ((host != NULL) && (host[0] != 0)) ? host : "uzenet.us", APPCFG_PATH_MAX - 1U);
	main_cfg.remote_roms_host[APPCFG_PATH_MAX - 1U] = 0;
	remote_roms_set_host(main_cfg.remote_roms_host);
	main_cfg_mark_dirty();
	if (strcmp(prev, main_cfg.remote_roms_host) != 0){
		main_system_message("REMOTE ROM HOST: %s", main_cfg.remote_roms_host);
	}
}

void mainui_set_gui_theme_file(char const* path)
{
	strncpy(main_gui_theme_file, (path != NULL) ? path : "", sizeof(main_gui_theme_file) - 1U);
	main_gui_theme_file[sizeof(main_gui_theme_file) - 1U] = 0;
	main_cfg_mark_dirty();
}

void mainui_apply_gui_theme_preset(char const* name)
{
#ifdef ENABLE_MICROUI
	main_gui_theme_apply_preset(name);
	main_cfg_apply_gui_runtime();
	main_system_message("GUI THEME APPLIED: %s", main_gui_theme_name);
#else
	(void)name;
#endif
	main_cfg_mark_dirty();
}

boole mainui_load_gui_theme_file(char const* path)
{
#ifdef ENABLE_MICROUI
	FILE* f;
	char buf[256];
	char* eq;
	char* key;
	char* val;
	if ((path == NULL) || (path[0] == 0)){
		main_system_error("GUI THEME LOAD FAILED");
		return FALSE;
	}
	f = fopen(path, "r");
	if (f == NULL){
		main_system_error("GUI THEME LOAD FAILED: %s", main_path_basename(path));
		return FALSE;
	}
	while (fgets(buf, sizeof(buf), f) != NULL){
		key = buf;
		while ((*key == ' ') || (*key == '\t')){ key++; }
		if ((*key == 0) || (*key == '#') || (*key == ';') || (*key == '\n')){ continue; }
		eq = strchr(key, '=');
		if (eq == NULL){ continue; }
		*eq = 0;
		val = eq + 1;
		while ((*val == ' ') || (*val == '\t')){ val++; }
		for (eq = key + strlen(key); (eq > key) && ((eq[-1] == ' ') || (eq[-1] == '\t')); eq--){ eq[-1] = 0; }
		for (eq = val + strlen(val); (eq > val) && ((eq[-1] == '\r') || (eq[-1] == '\n') || (eq[-1] == ' ') || (eq[-1] == '\t')); eq--){ eq[-1] = 0; }
		main_gui_theme_parse_keyval(key, val);
	}
	fclose(f);
	strncpy(main_gui_theme_file, path, sizeof(main_gui_theme_file) - 1U);
	main_gui_theme_file[sizeof(main_gui_theme_file) - 1U] = 0;
	main_cfg_apply_gui_runtime();
	main_cfg_mark_dirty();
	main_system_message("GUI THEME FILE LOADED: %s", main_path_basename(path));
	return TRUE;
#else
	(void)path;
	return FALSE;
#endif
}

boole mainui_save_gui_theme_file(char const* path)
{
#ifdef ENABLE_MICROUI
	FILE* f;
	auint i;
	static const char* names[APPCFG_GUI_COLOR_COUNT] = { "Text", "Border", "WindowBg", "TitleBg", "TitleText", "PanelBg", "Button", "ButtonHover", "ButtonFocus", "Base", "BaseHover", "BaseFocus", "ScrollBase", "ScrollThumb" };
	if ((path == NULL) || (path[0] == 0)){
		main_system_error("GUI THEME SAVE FAILED");
		return FALSE;
	}
	main_cfg_capture_gui_runtime();
	f = fopen(path, "w");
	if (f == NULL){
		main_system_error("GUI THEME SAVE FAILED: %s", main_path_basename(path));
		return FALSE;
	}
	fprintf(f, "GuiTheme=%s\n", main_gui_theme_name);
	for (i = 0U; i < APPCFG_GUI_COLOR_COUNT; i++){
		fprintf(f, "GuiColor%s=%u,%u,%u,%u\n", names[i], (unsigned)main_cfg.gui_colors[i][0], (unsigned)main_cfg.gui_colors[i][1], (unsigned)main_cfg.gui_colors[i][2], (unsigned)main_cfg.gui_colors[i][3]);
	}
	fclose(f);
	strncpy(main_gui_theme_file, path, sizeof(main_gui_theme_file) - 1U);
	main_gui_theme_file[sizeof(main_gui_theme_file) - 1U] = 0;
	main_cfg_mark_dirty();
	main_system_message("GUI THEME FILE SAVED: %s", main_path_basename(path));
	return TRUE;
#else
	(void)path;
	return FALSE;
#endif
}

void mainui_config_save_now(void)
{
	main_cfg_capture_runtime();
	main_cfg_dirty = TRUE;
	if (appcfg_save(&main_cfg, main_cfgfile)){
#ifdef ENABLE_ESP
		cu_esp_save_config();
#endif
		main_cfg_dirty = FALSE;
		main_system_message("CONFIG SAVED");
	}else{
		main_system_error("CONFIG SAVE FAILED");
	}
}

void mainui_config_reload_now(void)
{
	if (appcfg_load_or_create(&main_cfg, main_cfgfile)){
		main_cfg_apply_runtime();
		main_apply_fuse_settings();
#ifdef ENABLE_ESP
		cu_esp_reload_config_runtime();
#endif
		main_cfg_dirty = FALSE;
		main_system_message("CONFIG RELOADED");
	}else{
		main_system_error("CONFIG RELOAD FAILED");
	}
}

/* Which main_cfg field each labeled setting is, for the changed markers and
** RESET PAGE. A field without a label is only reset with its page. */
typedef struct{ uint8 page; char const* label; auint off; auint size; } main_setting_t;
#define MAIN_SETTING(page, label, field) { page, label, (auint)offsetof(app_config_t, field), (auint)sizeof(((app_config_t*)0)->field) }
static main_setting_t const main_settings[] = {
	MAIN_SETTING(0U, "PATH", render_path),
	MAIN_SETTING(0U, "GAME-ONLY LAYOUT", display_gameonly),
	MAIN_SETTING(0U, "FULLSCREEN", display_fullscreen),
	MAIN_SETTING(0U, "ON-SCREEN MESSAGES", display_system_messages),
	MAIN_SETTING(0U, "LOG LEVEL", log_verbosity),
	MAIN_SETTING(0U, "GUI GAMEPAD", gui_gamepad_enable),
	MAIN_SETTING(0U, "GUI CURSOR SPEED", gui_gamepad_speed_pct),
	MAIN_SETTING(0U, "PAUSE WHILE GUI OPEN", gui_pause_while_open),
	MAIN_SETTING(0U, "HOVER HELP", gui_hover_help),
	MAIN_SETTING(0U, "CHECK FOR UPDATES AT START", check_for_updates),
	MAIN_SETTING(0U, "VIRTUAL KEYBOARD", gui_virtual_keyboard),
	MAIN_SETTING(0U, "EMULATION SPEED", emulation_speed_pct),
	MAIN_SETTING(0U, "FRAME RATE LIMITER", frame_rate_limiter),
	MAIN_SETTING(0U, "SAMPLING", area_weighted_mode),
	MAIN_SETTING(0U, "FRAME MERGE", frame_merge),
	MAIN_SETTING(0U, "INTERLACE", interlace_mode),
	MAIN_SETTING(0U, "INTERLACE", interlace_presentation),
	MAIN_SETTING(0U, "TV SYNC PLL", tv_sync_pll),
	MAIN_SETTING(0U, "PLL RECOVERY %", tv_sync_recovery),
	MAIN_SETTING(0U, "PLL SKEW %", tv_sync_strength),
	MAIN_SETTING(0U, "PRE", filter_pre_mode),
	MAIN_SETTING(0U, "SCALER", filter_scale_mode),
	MAIN_SETTING(0U, "POST", filter_crt_mode),
	MAIN_SETTING(1U, "KEYBOARD AS UZEBOX CONTROLLER", input_kbuzem),
	MAIN_SETTING(1U, "SPLIT GAMEPADS P1/P2", input_player2alloc),
	MAIN_SETTING(1U, "SNES MOUSE OVERRIDE P1", mouse_enable),
	MAIN_SETTING(1U, NULL, mouse_scale), /* 0 while the override is off */
	MAIN_SETTING(1U, "HIDE HOST CURSOR", mouse_hide_cursor),
	MAIN_SETTING(1U, "TRAP CURSOR FOR SNES MOUSE", mouse_trap_cursor),
	MAIN_SETTING(1U, "NINTENDO MOUSE SPEED CYCLING", snes_mouse_model),
	MAIN_SETTING(2U, "SPI RAM", spiram_pages_mode),
	MAIN_SETTING(2U, "SD TIMING", sd_timing_preset),
	MAIN_SETTING(2U, "ESP AP", esp_softap_mode),
	MAIN_SETTING(2U, "RESIDENT BOOTLOADER", resident_bootloader_enable),
	MAIN_SETTING(2U, "BOOTLOADER", resident_bootloader_version),
	MAIN_SETTING(2U, "FAST FLASH", fast_flash),
	MAIN_SETTING(2U, "ALLOW NEW SD FILES", sd_allow_new_files),
	MAIN_SETTING(2U, "SD SUBFOLDERS", sd_subfolders),
	MAIN_SETTING(3U, "S16 OUTPUT EXTENSION", audio_s16),
	MAIN_SETTING(3U, "DC BLOCK", audio_dcblock),
	MAIN_SETTING(3U, "ENABLE FREQUENCY SCALING", audio_freqscale),
	MAIN_SETTING(3U, "OUTPUT RATE", audio_output_rate),
	MAIN_SETTING(3U, "LATENCY", audio_latency),
	MAIN_SETTING(3U, "RESAMPLER", audio_resampler),
	MAIN_SETTING(3U, "LOW-PASS", audio_lowpass),
	MAIN_SETTING(3U, "LP QUALITY", audio_lowpass_quality),
	MAIN_SETTING(3U, "MONITOR MODE", audio_monitor_mode),
	MAIN_SETTING(3U, "STEREO WIDTH", audio_monitor_width),
	MAIN_SETTING(3U, "MON REVERB", audio_reverb),
	MAIN_SETTING(3U, "VOLUME", audio_master_volume),
	MAIN_SETTING(4U, "ROM PATH", rom_path),
	MAIN_SETTING(4U, "SCREENSHOT PATH", screenshot_path),
	MAIN_SETTING(4U, "STATE PATH", save_path),
	MAIN_SETTING(4U, "CONTROLLER DB PATH", controllerdb_path),
	MAIN_SETTING(4U, "BOOTLOADER OVERRIDE", resident_bootloader_file),
	MAIN_SETTING(5U, "THEME", gui_theme_name),
	MAIN_SETTING(5U, "THEME FILE", gui_theme_file),
	MAIN_SETTING(5U, NULL, gui_colors), /* THEME says CUSTOM once one is edited */
};
#define MAIN_SETTINGS_COUNT (sizeof(main_settings) / sizeof(main_settings[0]))

static app_config_t const* main_settings_defaults(void)
{
	static app_config_t defaults;
	static boole ready = FALSE;
	if (!ready){ appcfg_defaults(&defaults); ready = TRUE; }
	return &defaults;
}

/* Strings compare as strings: bytes after the end are leftovers. */
static boole main_setting_changed(main_setting_t const* set)
{
	char const* now = (char const*)&main_cfg + set->off;
	char const* def = (char const*)main_settings_defaults() + set->off;
	if ((set->page == 4U) || ((set->page == 5U) && (set->label != NULL))){ return (strcmp(now, def) != 0) ? TRUE : FALSE; }
	return (memcmp(now, def, set->size) != 0) ? TRUE : FALSE;
}

boole mainui_config_label_changed(auint page, char const* label)
{
	auint i;
	if (label == NULL){ return FALSE; }
#ifdef ENABLE_ESP /* kept by the ESP code, not in main_cfg */
	if ((page == 2U) && (strcmp(label, "SERIAL") == 0)){ return (mainui_get_serial_route_selection() != CU_ESP_SERIAL_UZE_HINT) ? TRUE : FALSE; }
	if ((page == 2U) && (strcmp(label, "ESP MODEL") == 0)){ return (mainui_get_serial_esp_model() > 1U) ? TRUE : FALSE; }
#endif
	for (i = 0U; i < MAIN_SETTINGS_COUNT; i++){
		main_setting_t const* set = &main_settings[i];
		if ((set->page == page) && (set->label != NULL) && (strcmp(set->label, label) == 0) && main_setting_changed(set)){ return TRUE; }
	}
	return FALSE;
}

boole mainui_config_page_changed(auint page)
{
	auint i;
	if (mainui_config_label_changed(page, "SERIAL") || mainui_config_label_changed(page, "ESP MODEL")){ return TRUE; }
	for (i = 0U; i < MAIN_SETTINGS_COUNT; i++){
		if ((main_settings[i].page == page) && main_setting_changed(&main_settings[i])){ return TRUE; }
	}
	return FALSE;
}

void mainui_config_page_reset(auint page)
{
	app_config_t const* def = main_settings_defaults();
	auint spiram = main_cfg.spiram_pages_mode;
	auint i;
	main_cfg_capture_runtime();
#ifdef ENABLE_ESP
	if (page == 2U){
		mainui_set_serial_route(CU_ESP_SERIAL_UZE_HINT);
		mainui_set_serial_esp_model(1U);
	}
#endif
	if (page == 2U){ mainui_set_sd_timing_preset(def->sd_timing_preset); }
	for (i = 0U; i < MAIN_SETTINGS_COUNT; i++){
		if (main_settings[i].page != page){ continue; }
		memcpy((char*)&main_cfg + main_settings[i].off, (char const*)def + main_settings[i].off, main_settings[i].size);
	}
	if (page == 4U){ main_cfg.rom_browse_path[0] = 0; }
	main_speed_phase = 0U;
	if (page == 0U){
		/* The GUI is drawing into the screen these settings rebuild. */
		main_cfg_apply_runtime_later();
	}else{
		main_cfg_apply_runtime();
		main_cfg_mark_dirty();
	}
	if (page == 2U){ /* last: its setter reloads the game, but only on a change */
		main_cfg.spiram_pages_mode = spiram;
		mainui_set_spiram_pages_mode(def->spiram_pages_mode);
	}
	main_system_message("PAGE RESET TO DEFAULTS");
}

void mainui_config_defaults_now(void)
{
	appcfg_defaults(&main_cfg);
	strncpy(main_gui_theme_name, "BOOTLOADER", sizeof(main_gui_theme_name) - 1U);
	main_gui_theme_name[sizeof(main_gui_theme_name) - 1U] = 0;
	strncpy(main_gui_theme_file, "themes/bootloader.cfg", sizeof(main_gui_theme_file) - 1U);
	main_gui_theme_file[sizeof(main_gui_theme_file) - 1U] = 0;
#ifdef ENABLE_ESP
	mainui_set_serial_route(CU_ESP_SERIAL_UZE_HINT);
	mainui_set_serial_esp_model(1U);
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	mainui_set_host_serial_device_name("COM3");
	mainui_set_host_midi_port_name("");
	mainui_set_virtual_midi_port_name("CUzeboxEX MIDI");
#else
	mainui_set_host_serial_device_name("/dev/ttyUSB0");
	mainui_set_host_midi_port_name("CUzeboxEX MIDI");
	mainui_set_virtual_midi_port_name("CUzeboxEX MIDI");
#endif
	mainui_set_tcp_serial_host("127.0.0.1");
	mainui_set_tcp_serial_port(12001U);
	mainui_set_tcp_serial_auto_reconnect(TRUE);
	mainui_set_tcp_serial_mode(CU_ESP_TCP_SERIAL_MODE_AUTO);
	mainui_set_virtual_midi_mode(CU_ESP_VIRTUAL_MIDI_BIDIRECTIONAL);
#endif
	main_cfg_apply_runtime();
	main_cfg_mark_dirty();
	main_system_message("CONFIG DEFAULTS RESTORED");
}

void mainui_touch_gui_config(void)
{
	strncpy(main_gui_theme_name, "CUSTOM", sizeof(main_gui_theme_name) - 1U);
	main_gui_theme_name[sizeof(main_gui_theme_name) - 1U] = 0;
	main_cfg_mark_dirty();
}

void mainui_touch_config(void)
{
	main_cfg_mark_dirty();
	main_input_profile_dirty = TRUE;
}

boole mainui_multitap_select_slot(auint port, auint slot)
{
	if ((port >= 2U) || (slot >= 4U)){
		return FALSE;
	}
	if (main_netplay_submit_tap_select(port, slot)){
		return TRUE;
	}
	cu_multitap_set_active_slot(port, slot);
	cu_multitap_touch_activity(port, cu_avr_getcycle());
	main_input_trace_pushf("F%u LIVE EVT TAP_SELECT P%u S%u",
		(unsigned)main_frame_counter,
		(unsigned)(port + 1U),
		(unsigned)slot);
	mainui_touch_config();
	return TRUE;
}

boole mainui_multitap_probe_next_read(auint port)
{
	if (port >= 2U){
		return FALSE;
	}
	if (main_netplay_submit_tap_probe(port)){
		return TRUE;
	}
	cu_multitap_set_probe_pending(port, 1U);
	cu_multitap_touch_activity(port, cu_avr_getcycle());
	main_input_trace_pushf("F%u LIVE EVT TAP_PROBE P%u",
		(unsigned)main_frame_counter,
		(unsigned)(port + 1U));
	return TRUE;
}

static boole main_profile_file_exists(char const* path)
{
	FILE* f;
	if ((path == NULL) || (path[0] == 0)){ return FALSE; }
	f = fopen(path, "rb");
	if (f == NULL){ return FALSE; }
	fclose(f);
	return TRUE;
}

static void main_profile_sanitize_name(char* out, auint out_size, char const* text)
{
	auint i = 0U;
	if ((out == NULL) || (out_size == 0U)){ return; }
	if (text == NULL){ text = "rom"; }
	while ((i < (out_size - 1U)) && (text[i] != 0)){
		char c = text[i];
		if (!(isalnum((unsigned char)c) || (c == '_') || (c == '-'))){ c = '_'; }
		out[i] = c;
		i++;
	}
	if (i == 0U){
		main_copy_str(out, out_size, "rom");
	}else{
		out[i] = 0;
	}
}

static uint32 main_profile_current_crc32(void)
{
	cu_state_cpu_t const* cpu;
	if (main_rom_is_uze && (main_rom_head.crc32 != 0U)){
		return (uint32)main_rom_head.crc32;
	}
	cpu = cu_avr_get_state();
	if (cpu == NULL){ return 0U; }
	return cu_ufile_crc32(&(cpu->crom[0]), 65536U);
}

/* UART overrides are keyed by program CRC, independent of filename/header. */
static boole main_serial_profile_path(char *path, auint cap)
{
    if((!main_rom_is_uze && !main_rom_name[0]) || !strcmp(main_rom_name, "Built-in Bootloader")) return FALSE;
    snprintf(path, cap, "profiles/uart-%08X.cfg", (unsigned)main_profile_current_crc32());
    return TRUE;
}
boole mainui_serial_profile_active(void)
{
    return cu_esp_get_serial_override() < CU_ESP_SERIAL_INHERIT;
}
boole mainui_serial_profile_save(void)
{
    char path[APPCFG_PATH_MAX], temp[APPCFG_PATH_MAX];
    FILE *f;
    auint route = mainui_get_serial_route_selection();
    if(!main_serial_profile_path(path, sizeof(path)) || !main_mkdirs("profiles")) return FALSE;
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    f = fopen(temp, "wb");
    if(!f) return FALSE;
    boole ok = fprintf(f, "SerialRoute=%u\n", (unsigned)route) > 0;
    if(fclose(f)) ok = FALSE;
    if(!ok || configfile_replace(temp, path)){ remove(temp); return FALSE; }
    cu_esp_set_serial_override(route);
    return TRUE;
}
boole mainui_serial_profile_clear(void)
{
    char path[APPCFG_PATH_MAX];
    if(!main_serial_profile_path(path, sizeof(path))) return FALSE;
    if(main_profile_file_exists(path) && remove(path)) return FALSE;
    cu_esp_set_serial_override(CU_ESP_SERIAL_INHERIT);
    return TRUE;
}
static void main_serial_profile_load(void)
{
    char path[APPCFG_PATH_MAX];
    unsigned route = CU_ESP_SERIAL_INHERIT;
    FILE *f;
    if(main_serial_profile_path(path, sizeof(path)) && (f = fopen(path, "rb")) != NULL){
        if(fscanf(f, "SerialRoute=%u", &route) != 1 || route > CU_ESP_SERIAL_UZE_HINT)
            route = CU_ESP_SERIAL_INHERIT;
        fclose(f);
    }
    cu_esp_set_serial_override(route);
}

static void mainui_input_profile_status_set(char const* text)
{
	main_copy_str(main_input_profile_status, sizeof(main_input_profile_status), (text != NULL) ? text : "");
}

static boole mainui_input_profile_build_dir(char* out, auint out_size)
{
	char stem[96];
	char leaf[128];
	char const* romname;
	uint32 crc;
	if ((out == NULL) || (out_size == 0U)){ return FALSE; }
	out[0] = 0;
	romname = mainui_get_current_rom_name();
	if ((romname == NULL) || (romname[0] == 0) || (strcmp(romname, "(no ROM loaded)") == 0)){
		return FALSE;
	}
	main_profile_sanitize_name(stem, sizeof(stem), romname);
	crc = main_profile_current_crc32();
	snprintf(leaf, sizeof(leaf), "%s_%08X", stem, (unsigned)crc);
	main_join_path(out, out_size, "profiles", leaf);
	return TRUE;
}

static void mainui_input_profile_default_path(char const* dir, char* cfg_path, auint cfg_cap)
{
	if ((cfg_path != NULL) && (cfg_cap != 0U)){ main_join_path(cfg_path, cfg_cap, dir, "input.cfg"); }
}

static boole mainui_input_profile_save_current(void)
{
	char dir[APPCFG_PATH_MAX];
	char cfg_path[APPCFG_PATH_MAX];
	app_config_t tmp;
	if (!mainui_input_profile_build_dir(dir, sizeof(dir))){
		main_input_profile_dir[0] = 0;
		mainui_input_profile_status_set("No ROM-specific input profile available.");
		main_system_message("INPUT PROFILE UNAVAILABLE");
		return FALSE;
	}
	if (!main_mkdirs(dir)){
		mainui_input_profile_status_set("Failed to create input profile directory.");
		main_system_error("INPUT PROFILE SAVE FAILED");
		return FALSE;
	}
	mainui_input_profile_default_path(dir, cfg_path, sizeof(cfg_path));
	main_cfg_capture_runtime();
	appcfg_defaults(&tmp);
	main_cfg_copy_input_profile_fields(&tmp, &main_cfg);
	if (!appcfg_save(&tmp, cfg_path)){
		mainui_input_profile_status_set("Failed to write input profile.");
		main_system_error("INPUT PROFILE SAVE FAILED");
		return FALSE;
	}
	main_copy_str(main_input_profile_dir, sizeof(main_input_profile_dir), dir);
	mainui_input_profile_status_set("Input profile saved.");
	main_input_profile_dirty = FALSE;
	main_system_message("INPUT PROFILE SAVED");
	return TRUE;
}

static boole mainui_input_profile_load_current(void)
{
	char dir[APPCFG_PATH_MAX];
	char cfg_path[APPCFG_PATH_MAX];
	app_config_t tmp;
	if (!mainui_input_profile_build_dir(dir, sizeof(dir))){
		main_input_profile_dir[0] = 0;
		mainui_input_profile_status_set("No ROM-specific input profile available.");
		main_system_message("INPUT PROFILE UNAVAILABLE");
		return FALSE;
	}
	main_copy_str(main_input_profile_dir, sizeof(main_input_profile_dir), dir);
	mainui_input_profile_default_path(dir, cfg_path, sizeof(cfg_path));
	if (!main_profile_file_exists(cfg_path)){
		mainui_input_profile_status_set("No input profile yet for this ROM.");
		main_input_profile_dirty = FALSE;
#ifndef TARGET_EMSCRIPTEN
		main_system_message("NO INPUT PROFILE FOR THIS ROM");
#endif
		return FALSE;
	}
	if (!appcfg_load_or_create(&tmp, cfg_path)){
		mainui_input_profile_status_set("Failed to load input profile.");
		main_system_error("INPUT PROFILE LOAD FAILED");
		return FALSE;
	}
	main_cfg_copy_input_profile_fields(&main_cfg, &tmp);
	main_cfg_apply_runtime();
	mainui_input_profile_status_set("Input profile loaded.");
	main_input_profile_dirty = FALSE;
	main_system_message("INPUT PROFILE LOADED");
	return TRUE;
}

char const* mainui_input_profile_get_dir(void)
{
	return main_input_profile_dir;
}

char const* mainui_input_profile_get_status(void)
{
	return main_input_profile_status;
}

void mainui_input_profile_mark_dirty(void)
{
	main_input_profile_dirty = TRUE;
}

boole mainui_input_profile_save_now(void)
{
	return mainui_input_profile_save_current();
}

boole mainui_input_profile_reload(void)
{
	return mainui_input_profile_load_current();
}

#ifdef ENABLE_DEBUGGER
static void mainui_debug_symbol_status_set(char const* text)
{
	main_copy_str(main_dbg_symbol_status, sizeof(main_dbg_symbol_status), (text != NULL) ? text : "");
}

static void mainui_debug_symbol_trim(char* text)
{
	char* end;
	if (text == NULL){ return; }
	while ((*text != 0) && isspace((unsigned char)(*text))){ text++; }
	end = text + strlen(text);
	while ((end > text) && isspace((unsigned char)(end[-1]))){ end--; }
	*end = 0;
}

static boole mainui_debug_symbol_kind_parse(char const* text, auint* out_kind)
{
	char tmp[16];
	auint i;
	if ((text == NULL) || (out_kind == NULL)){ return FALSE; }
	for (i = 0U; (i < (sizeof(tmp) - 1U)) && (text[i] != 0); i++){
		char c = text[i];
		if ((c >= 'a') && (c <= 'z')){ c = (char)(c - ('a' - 'A')); }
		tmp[i] = c;
	}
	tmp[i] = 0;
	if ((strcmp(tmp, "PROG") == 0) || (strcmp(tmp, "CODE") == 0) || (strcmp(tmp, "FLASH") == 0) || (strcmp(tmp, "ROM") == 0) || (strcmp(tmp, "TEXT") == 0)){
		*out_kind = MAIN_DBG_SYMBOL_KIND_PROG;
		return TRUE;
	}
	if ((strcmp(tmp, "DATA") == 0) || (strcmp(tmp, "SRAM") == 0) || (strcmp(tmp, "RAM") == 0) || (strcmp(tmp, "IO") == 0) || (strcmp(tmp, "ABS") == 0)){
		*out_kind = MAIN_DBG_SYMBOL_KIND_DATA;
		return TRUE;
	}
	return FALSE;
}

static boole mainui_debug_symbol_add(auint kind, auint addr, char const* name)
{
	auint i;
	if ((name == NULL) || (name[0] == 0)){ return FALSE; }
	for (i = 0U; i < main_dbg_symbol_count; i++){
		if ((main_dbg_symbols[i].kind == (uint8)kind) && (main_dbg_symbols[i].addr == (uint16)(addr & 0xFFFFU))){
			main_copy_str(main_dbg_symbols[i].name, sizeof(main_dbg_symbols[i].name), name);
			return TRUE;
		}
	}
	if (main_dbg_symbol_count >= MAIN_DBG_SYMBOL_CAP){ return FALSE; }
	main_dbg_symbols[main_dbg_symbol_count].kind = (uint8)kind;
	main_dbg_symbols[main_dbg_symbol_count].addr = (uint16)(addr & 0xFFFFU);
	main_copy_str(main_dbg_symbols[main_dbg_symbol_count].name, sizeof(main_dbg_symbols[main_dbg_symbol_count].name), name);
	main_dbg_symbol_count++;
	return TRUE;
}

static char const* mainui_debug_symbol_find(auint kind, auint addr)
{
	auint i;
	for (i = 0U; i < main_dbg_symbol_count; i++){
		if ((main_dbg_symbols[i].kind == (uint8)kind) && (main_dbg_symbols[i].addr == (uint16)(addr & 0xFFFFU))){
			return main_dbg_symbols[i].name;
		}
	}
	return NULL;
}

static boole mainui_debug_symbol_find_name(char const* name, auint* out_kind, auint* out_addr)
{
	auint i;
	if ((name == NULL) || (name[0] == 0)){ return FALSE; }
	for (i = 0U; i < main_dbg_symbol_count; i++){
		if (strcmp(main_dbg_symbols[i].name, name) == 0){
			if (out_kind != NULL){ *out_kind = (auint)main_dbg_symbols[i].kind; }
			if (out_addr != NULL){ *out_addr = (auint)main_dbg_symbols[i].addr; }
			return TRUE;
		}
	}
	for (i = 0U; i < 0x100U; i++){
		char const* iname = mainui_debug_io_name(i);
		if ((iname != NULL) && (strcmp(iname, name) == 0)){
			if (out_kind != NULL){ *out_kind = MAINUI_DBG_SYMBOL_DATA; }
			if (out_addr != NULL){ *out_addr = i; }
			return TRUE;
		}
	}
	return FALSE;
}

static char const* mainui_debug_prog_label(auint word_addr)
{
	return mainui_debug_symbol_find(MAIN_DBG_SYMBOL_KIND_PROG, word_addr & 0x7FFFU);
}

static char const* mainui_debug_data_label(auint addr)
{
	return mainui_debug_symbol_find(MAIN_DBG_SYMBOL_KIND_DATA, addr & 0xFFFFU);
}

static auint mainui_debug_symbol_addr_parse(char const* text, boole* ok)
{
	char* endp;
	unsigned long v;
	if (ok != NULL){ *ok = FALSE; }
	if ((text == NULL) || (text[0] == 0)){ return 0U; }
	errno = 0;
	v = strtoul(text, &endp, 0);
	while ((endp != NULL) && (*endp != 0) && isspace((unsigned char)(*endp))){ endp++; }
	if ((errno != 0) || (endp == text) || ((endp != NULL) && (*endp != 0))){ return 0U; }
	if (ok != NULL){ *ok = TRUE; }
	return (auint)v;
}

static char const* mainui_debug_symbols_path_ext(char const* path)
{
	char const* dot = NULL;
	char const* p;
	if (path == NULL){ return NULL; }
	for (p = path; *p != 0; p++){
		if ((*p == '/') || (*p == '\\')){ dot = NULL; }
		else if (*p == '.'){ dot = p; }
	}
	return dot;
}

static boole mainui_debug_symbols_ext_eq(char const* path, char const* ext)
{
	char const* a = mainui_debug_symbols_path_ext(path);
	if ((a == NULL) || (ext == NULL)){ return FALSE; }
	while ((*a != 0) && (*ext != 0)){
		char ca = *a;
		char ce = *ext;
		if ((ca >= 'a') && (ca <= 'z')){ ca = (char)(ca - ('a' - 'A')); }
		if ((ce >= 'a') && (ce <= 'z')){ ce = (char)(ce - ('a' - 'A')); }
		if (ca != ce){ return FALSE; }
		a++;
		ext++;
	}
	return ((*a == 0) && (*ext == 0));
}

static uint16 mainui_debug_rd16le(uint8 const* p)
{
	return (uint16)(((uint16)p[0]) | (((uint16)p[1]) << 8));
}

static uint32 mainui_debug_rd32le(uint8 const* p)
{
	return ((uint32)p[0]) |
	       (((uint32)p[1]) << 8) |
	       (((uint32)p[2]) << 16) |
	       (((uint32)p[3]) << 24);
}

static boole mainui_debug_symbols_is_elf_file(char const* path)
{
	FILE* f;
	uint8 hdr[4];
	if ((path == NULL) || (path[0] == 0)){ return FALSE; }
	f = fopen(path, "rb");
	if (f == NULL){ return FALSE; }
	if (fread(hdr, 1U, sizeof(hdr), f) != sizeof(hdr)){
		fclose(f);
		return FALSE;
	}
	fclose(f);
	return ((hdr[0] == 0x7FU) && (hdr[1] == 'E') && (hdr[2] == 'L') && (hdr[3] == 'F'));
}

static boole mainui_debug_symbols_read_all(char const* path, uint8** out_buf, size_t* out_size)
{
	FILE* f;
	long  flen;
	uint8* buf;
	if (out_buf != NULL){ *out_buf = NULL; }
	if (out_size != NULL){ *out_size = 0U; }
	if ((path == NULL) || (path[0] == 0) || (out_buf == NULL) || (out_size == NULL)){ return FALSE; }
	f = fopen(path, "rb");
	if (f == NULL){ return FALSE; }
	if (fseek(f, 0L, SEEK_END) != 0){ fclose(f); return FALSE; }
	flen = ftell(f);
	if (flen < 0L){ fclose(f); return FALSE; }
	if (fseek(f, 0L, SEEK_SET) != 0){ fclose(f); return FALSE; }
	buf = (uint8*)malloc((size_t)flen + 1U);
	if (buf == NULL){ fclose(f); return FALSE; }
	if ((size_t)flen != fread(buf, 1U, (size_t)flen, f)){
		free(buf);
		fclose(f);
		return FALSE;
	}
	fclose(f);
	buf[(size_t)flen] = 0U;
	*out_buf = buf;
	*out_size = (size_t)flen;
	return TRUE;
}

static boole mainui_debug_symbols_prog_section_name(char const* name)
{
	if (name == NULL){ return FALSE; }
	return ((strncmp(name, ".text", 5) == 0) ||
	        (strncmp(name, ".init", 5) == 0) ||
	        (strncmp(name, ".fini", 5) == 0) ||
	        (strncmp(name, ".vectors", 8) == 0) ||
	        (strncmp(name, ".progmem", 8) == 0) ||
	        (strncmp(name, ".rodata", 7) == 0));
}

static boole mainui_debug_symbols_data_section_name(char const* name)
{
	if (name == NULL){ return FALSE; }
	return ((strncmp(name, ".data", 5) == 0) ||
	        (strncmp(name, ".bss", 4) == 0) ||
	        (strncmp(name, ".noinit", 7) == 0) ||
	        (strncmp(name, ".common", 7) == 0));
}

static boole mainui_debug_symbols_load_text_stream(FILE* f, char const* path, char* status, auint status_size)
{
	char  line[512];
	auint loaded = 0U;
	auint ignored = 0U;
	if (f == NULL){ return FALSE; }
	while (fgets(line, sizeof(line), f) != NULL){
		char* p = line;
		char* kindtok;
		char* addrtok;
		char* nametok;
		auint kind;
		auint addr;
		boole ok;
		while ((*p != 0) && isspace((unsigned char)(*p))){ p++; }
		if ((*p == 0) || (*p == '#') || (*p == ';') || (*p == '\n') || (*p == '\r')){ continue; }
		kindtok = p;
		while ((*p != 0) && (!isspace((unsigned char)(*p)))){ p++; }
		if (*p != 0){ *p++ = 0; }
		while ((*p != 0) && isspace((unsigned char)(*p))){ p++; }
		addrtok = p;
		while ((*p != 0) && (!isspace((unsigned char)(*p)))){ p++; }
		if (*p != 0){ *p++ = 0; }
		while ((*p != 0) && isspace((unsigned char)(*p))){ p++; }
		nametok = p;
		mainui_debug_symbol_trim(nametok);
		if ((!mainui_debug_symbol_kind_parse(kindtok, &kind)) || (nametok[0] == 0)){
			ignored++;
			continue;
		}
		addr = mainui_debug_symbol_addr_parse(addrtok, &ok);
		if (!ok){
			ignored++;
			continue;
		}
		if (kind == MAIN_DBG_SYMBOL_KIND_PROG){ addr &= 0x7FFFU; }
		else{ addr &= 0xFFFFU; }
		if (mainui_debug_symbol_add(kind, addr, nametok)){ loaded++; }
		else{ ignored++; }
	}
	if (status != NULL){
		snprintf(status, status_size, "Loaded %u symbol%s from %s%s [text]", (unsigned)main_dbg_symbol_count, (main_dbg_symbol_count == 1U) ? "" : "s", path, (ignored != 0U) ? " (some lines ignored)" : "");
	}
	return (loaded != 0U);
}

static boole mainui_debug_symbols_load_map_stream(FILE* f, char const* path, char* status, auint status_size)
{
	char  line[512];
	auint loaded = 0U;
	auint ignored = 0U;
	if (f == NULL){ return FALSE; }
	while (fgets(line, sizeof(line), f) != NULL){
		char* p = line;
		char* tok[6];
		int   ntok = 0;
		char  name[MAIN_DBG_SYMBOL_NAME_CAP];
		char const* sect = NULL;
		char const* nsrc = NULL;
		auint addr = 0U;
		auint kind = 0U;
		boole ok = FALSE;
		while ((*p != 0) && isspace((unsigned char)(*p))){ p++; }
		if ((*p == 0) || (*p == '#') || (*p == '\n') || (*p == '\r')){ continue; }
		while ((*p != 0) && (ntok < 6)){
			while ((*p != 0) && isspace((unsigned char)(*p))){ *p++ = 0; }
			if (*p == 0){ break; }
			tok[ntok++] = p;
			while ((*p != 0) && (!isspace((unsigned char)(*p)))){ p++; }
		}
		if (ntok < 2){ continue; }
		if (tok[0][0] == '.'){
			sect = tok[0];
			addr = mainui_debug_symbol_addr_parse(tok[1], &ok);
			if (!ok){ ignored++; continue; }
			if (mainui_debug_symbols_prog_section_name(sect)){
				kind = MAIN_DBG_SYMBOL_KIND_PROG;
			}else if (mainui_debug_symbols_data_section_name(sect)){
				kind = MAIN_DBG_SYMBOL_KIND_DATA;
			}else{
				continue;
			}
			if ((strncmp(sect, ".text.", 6) == 0) || (strncmp(sect, ".data.", 6) == 0) || (strncmp(sect, ".bss.", 5) == 0) || (strncmp(sect, ".rodata.", 8) == 0) || (strncmp(sect, ".progmem.", 9) == 0) || (strncmp(sect, ".noinit.", 8) == 0)){
				nsrc = strrchr(sect, '.');
				if ((nsrc != NULL) && (nsrc[1] != 0)){ nsrc++; }
			}
		}else{
			addr = mainui_debug_symbol_addr_parse(tok[0], &ok);
			if ((!ok) || (tok[1][0] == '.')){ continue; }
			nsrc = tok[1];
			if ((addr & 0xFF0000UL) != 0U){
				kind = MAIN_DBG_SYMBOL_KIND_DATA;
			}else if ((addr & 0xFFFFU) < 0x0200U){
				kind = MAIN_DBG_SYMBOL_KIND_DATA;
			}else{
				kind = MAIN_DBG_SYMBOL_KIND_PROG;
			}
		}
		if ((nsrc == NULL) || (nsrc[0] == 0) || (nsrc[0] == '.') || (strcmp(nsrc, "=") == 0) || (strcmp(nsrc, "*fill*") == 0)){ continue; }
		main_copy_str(name, sizeof(name), nsrc);
		if (kind == MAIN_DBG_SYMBOL_KIND_PROG){ addr = (addr >> 1) & 0x7FFFU; }
		else{ addr &= 0xFFFFU; }
		if (mainui_debug_symbol_add(kind, addr, name)){ loaded++; }
		else{ ignored++; }
	}
	if (status != NULL){
		snprintf(status, status_size, "Loaded %u symbol%s from %s%s [map]", (unsigned)main_dbg_symbol_count, (main_dbg_symbol_count == 1U) ? "" : "s", path, (ignored != 0U) ? " (some lines ignored)" : "");
	}
	return (loaded != 0U);
}

static boole mainui_debug_symbols_load_elf_file(char const* path, char* status, auint status_size)
{
	uint8* data = NULL;
	size_t size = 0U;
	uint32 shoff;
	uint16 shentsize;
	uint16 shnum;
	uint16 shstrndx;
	uint16 i;
	auint  loaded = 0U;
	auint  ignored = 0U;
	if (!mainui_debug_symbols_read_all(path, &data, &size)){
		if (status != NULL){ snprintf(status, status_size, "Symbol open failed: %s", path); }
		return FALSE;
	}
	if ((size < 52U) || (data[0] != 0x7FU) || (data[1] != 'E') || (data[2] != 'L') || (data[3] != 'F') || (data[4] != 1U) || (data[5] != 1U)){
		free(data);
		if (status != NULL){ snprintf(status, status_size, "Unsupported ELF format: %s", path); }
		return FALSE;
	}
	shoff = mainui_debug_rd32le(data + 32U);
	shentsize = mainui_debug_rd16le(data + 46U);
	shnum = mainui_debug_rd16le(data + 48U);
	shstrndx = mainui_debug_rd16le(data + 50U);
	if ((shoff >= size) || (shentsize < 40U) || (shnum == 0U) || (shstrndx >= shnum) || ((size_t)shoff + ((size_t)shentsize * (size_t)shnum) > size)){
		free(data);
		if (status != NULL){ snprintf(status, status_size, "Corrupt ELF sections: %s", path); }
		return FALSE;
	}
	for (i = 0U; i < shnum; i++){
		uint8 const* sh = data + shoff + ((size_t)i * (size_t)shentsize);
		uint32 shtype = mainui_debug_rd32le(sh + 4U);
		uint32 syoff;
		uint32 sysize;
		uint32 syentsize;
		uint32 strsec;
		uint32 j;
		if ((shtype != 2U) && (shtype != 11U)){ continue; }
		syoff = mainui_debug_rd32le(sh + 16U);
		sysize = mainui_debug_rd32le(sh + 20U);
		strsec = mainui_debug_rd32le(sh + 24U);
		syentsize = mainui_debug_rd32le(sh + 36U);
		if ((strsec >= shnum) || (syentsize < 16U) || (syoff >= size) || ((size_t)syoff + (size_t)sysize > size)){ ignored++; continue; }
		for (j = 0U; (j + syentsize) <= sysize; j += syentsize){
			uint8 const* sym = data + syoff + (size_t)j;
			uint32 st_name = mainui_debug_rd32le(sym + 0U);
			uint32 st_value = mainui_debug_rd32le(sym + 4U);
			uint8  st_info = sym[12U];
			uint16 st_shndx = mainui_debug_rd16le(sym + 14U);
			char const* sname = NULL;
			char const* secname = NULL;
			auint kind;
			auint addr;
			if ((st_name == 0U) || (st_shndx == 0U) || (st_shndx >= shnum)){ continue; }
			if (((st_info & 0x0FU) == 3U) || ((st_info & 0x0FU) == 4U)){ continue; }
			{
				uint8 const* strsh = data + shoff + ((size_t)strsec * (size_t)shentsize);
				uint32 stroff = mainui_debug_rd32le(strsh + 16U);
				uint32 strsize = mainui_debug_rd32le(strsh + 20U);
				uint8 const* secsh = data + shoff + ((size_t)st_shndx * (size_t)shentsize);
				uint32 secnameoff = mainui_debug_rd32le(secsh + 0U);
				uint8 const* shstr = data + shoff + ((size_t)shstrndx * (size_t)shentsize);
				uint32 shstroff = mainui_debug_rd32le(shstr + 16U);
				uint32 shstrsize = mainui_debug_rd32le(shstr + 20U);
				if (((size_t)stroff + (size_t)strsize > size) || ((size_t)shstroff + (size_t)shstrsize > size) || (st_name >= strsize) || (secnameoff >= shstrsize)){ ignored++; continue; }
				sname = (char const*)(data + stroff + st_name);
				secname = (char const*)(data + shstroff + secnameoff);
			}
			if ((sname == NULL) || (sname[0] == 0) || (sname[0] == '.')){ continue; }
			if (mainui_debug_symbols_prog_section_name(secname)){
				kind = MAIN_DBG_SYMBOL_KIND_PROG;
				addr = (auint)((st_value >> 1) & 0x7FFFU);
			}else if (mainui_debug_symbols_data_section_name(secname) || ((st_value & 0xFF0000UL) != 0U)){
				kind = MAIN_DBG_SYMBOL_KIND_DATA;
				addr = (auint)(st_value & 0xFFFFU);
			}else{
				continue;
			}
			if (mainui_debug_symbol_add(kind, addr, sname)){ loaded++; }
			else{ ignored++; }
		}
	}
	/* Source/line information is deliberately loaded into the emulator core as
	** part of the same ELF import.  The web debugger and other clients only
	** consume it through the public debugger/API interface. */
	(void)cu_debug_source_load_elf(path);
	free(data);
	if (status != NULL){
		snprintf(status, status_size, "Loaded %u symbol%s, %u DWARF variable%s, %u type%s from %s%s [elf]", (unsigned)main_dbg_symbol_count, (main_dbg_symbol_count == 1U) ? "" : "s", (unsigned)cu_debug_dwarf_variable_count(), (cu_debug_dwarf_variable_count() == 1U) ? "" : "s", (unsigned)cu_debug_dwarf_type_count(), (cu_debug_dwarf_type_count() == 1U) ? "" : "s", path, (ignored != 0U) ? " (some lines ignored)" : "");
	}
	return ((loaded != 0U) || (cu_debug_source_row_count() != 0U) || (cu_debug_dwarf_variable_count() != 0U));
}

static void mainui_debug_symbols_reset_runtime(void)
{
	main_dbg_symbol_count = 0U;
	cu_debug_source_reset();
}

static void mainui_debug_profile_status_set(char const* text)
{
	main_copy_str(main_dbg_profile_status, sizeof(main_dbg_profile_status), (text != NULL) ? text : "");
}

static boole mainui_debug_profile_build_dir(char* out, auint out_size)
{
	char stem[96];
	char leaf[128];
	char const* romname;
	uint32 crc;
	if ((out == NULL) || (out_size == 0U)){ return FALSE; }
	out[0] = 0;
	romname = mainui_get_current_rom_name();
	if ((romname == NULL) || (romname[0] == 0) || (strcmp(romname, "(no ROM loaded)") == 0)){
		return FALSE;
	}
	main_profile_sanitize_name(stem, sizeof(stem), romname);
	crc = main_profile_current_crc32();
	snprintf(leaf, sizeof(leaf), "%s_%08X", stem, (unsigned)crc);
	main_join_path(out, out_size, "debugger", leaf);
	return TRUE;
}

static void mainui_debug_profile_default_paths(char const* dir, char* cfg_path, auint cfg_cap, char* cache_path, auint cache_cap, char* labels_path, auint labels_cap)
{
	if ((cfg_path != NULL) && (cfg_cap != 0U)){ main_join_path(cfg_path, cfg_cap, dir, "debugger.cfg"); }
	if ((cache_path != NULL) && (cache_cap != 0U)){ main_join_path(cache_path, cache_cap, dir, "symbols.cache"); }
	if ((labels_path != NULL) && (labels_cap != 0U)){ main_join_path(labels_path, labels_cap, dir, "labels.txt"); }
}

static void mainui_debug_profile_ensure_labels_file(char const* path)
{
	FILE* f;
	if ((path == NULL) || (path[0] == 0) || main_profile_file_exists(path)){ return; }
	f = fopen(path, "w");
	if (f == NULL){ return; }
	fprintf(f, "# Manual debugger labels loaded after imported ELF/MAP/cache symbols.\n");
	fprintf(f, "# Format: prog 1234 LabelName\n");
	fprintf(f, "#         data 0152 player_x\n");
	fclose(f);
}

static boole mainui_debug_symbols_save_text_file(char const* path)
{
	FILE* f;
	auint i;
	if ((path == NULL) || (path[0] == 0)){ return FALSE; }
	f = fopen(path, "w");
	if (f == NULL){ return FALSE; }
	fprintf(f, "# CUzeboxEX debugger symbol cache\n");
	for (i = 0U; i < main_dbg_symbol_count; i++){
		fprintf(f, "%s %04X %s\n",
		        (main_dbg_symbols[i].kind == MAIN_DBG_SYMBOL_KIND_PROG) ? "prog" : "data",
		        (unsigned)main_dbg_symbols[i].addr,
		        main_dbg_symbols[i].name);
	}
	fclose(f);
	return TRUE;
}

static boole mainui_debug_symbols_load_cache_file(char const* path)
{
	FILE* f;
	char status[160];
	boole ok;
	if ((path == NULL) || (path[0] == 0)){ return FALSE; }
	f = fopen(path, "r");
	if (f == NULL){ return FALSE; }
	ok = mainui_debug_symbols_load_text_stream(f, path, status, sizeof(status));
	fclose(f);
	if (ok){ mainui_debug_symbol_status_set(status); }
	return ok;
}

static boole mainui_debug_symbols_merge_labels_file(char const* path)
{
	FILE* f;
	char status[160];
	boole ok;
	if ((path == NULL) || (path[0] == 0)){ return FALSE; }
	f = fopen(path, "r");
	if (f == NULL){ return FALSE; }
	ok = mainui_debug_symbols_load_text_stream(f, path, status, sizeof(status));
	fclose(f);
	if (ok){ mainui_debug_symbol_status_set(status); }
	return ok;
}

static boole mainui_debug_profile_save_current(void)
{
	char dir[APPCFG_PATH_MAX];
	char cfg_path[APPCFG_PATH_MAX];
	char cache_path[APPCFG_PATH_MAX];
	char labels_path[APPCFG_PATH_MAX];
	FILE* f;
	auint slot;
	auint addr;
	boole ok = FALSE;
	if (!mainui_debug_profile_build_dir(dir, sizeof(dir))){
		mainui_debug_profile_status_set("No ROM-specific debugger profile available.");
		main_system_message("DEBUGGER PROFILE UNAVAILABLE");
		return FALSE;
	}
	if (!main_mkdirs(dir)){
		mainui_debug_profile_status_set("Failed to create debugger profile directory.");
		main_system_error("DEBUGGER PROFILE SAVE FAILED");
		return FALSE;
	}
	mainui_debug_profile_default_paths(dir, cfg_path, sizeof(cfg_path), cache_path, sizeof(cache_path), labels_path, sizeof(labels_path));
	f = fopen(cfg_path, "w");
	if (f == NULL){
		mainui_debug_profile_status_set("Failed to write debugger profile config.");
		main_system_error("DEBUGGER PROFILE SAVE FAILED");
		return FALSE;
	}
	fprintf(f, "Version=1\n");
	fprintf(f, "RomName=%s\n", mainui_get_current_rom_name());
	fprintf(f, "RomCrc32=%08X\n", (unsigned)main_profile_current_crc32());
	fprintf(f, "SymbolsFile=%s\n", main_dbg_symbol_file);
	fprintf(f, "LabelsFile=labels.txt\n");
#ifdef ENABLE_MICROUI
	for (slot = 0U; slot < MAINUI_DBG_VALUE_WATCHES; slot++){
		boole wen = FALSE;
		auint wregion = 0U;
		char  waddr[32];
		waddr[0] = 0;
		if (mui_debug_value_watch_get(slot, &wen, &wregion, waddr, sizeof(waddr))){
			fprintf(f, "Watch%u=%u,%u,%s\n", (unsigned)slot, wen ? 1U : 0U, (unsigned)wregion, waddr);
		}
	}
#endif
	for (slot = 0U; slot < MAINUI_DBG_WATCH_SLOTS; slot++){
		boole wen = FALSE;
		auint wregion = 0U;
		auint wflags = 0U;
		auint wstart = 0U;
		auint wend = 0U;
		if (mainui_debug_watchpoint_get(slot, &wen, &wregion, &wflags, &wstart, &wend) && wen){
			fprintf(f, "Watchpoint%u=1,%u,%u,%X,%X\n", (unsigned)slot, (unsigned)wregion, (unsigned)wflags, (unsigned)wstart, (unsigned)wend);
		}
	}
	addr = 0U;
	while (mainui_debug_next_breakpoint(addr, &slot)){
		fprintf(f, "Breakpoint=%04X\n", (unsigned)(slot & 0x7FFFU));
		addr = (slot + 1U) & 0x7FFFU;
		if (addr == 0U){ break; }
	}
	fclose(f);
	if (main_dbg_symbol_count != 0U){
		ok = mainui_debug_symbols_save_text_file(cache_path);
	}else{
		remove(cache_path);
		ok = TRUE;
	}
	mainui_debug_profile_ensure_labels_file(labels_path);
	main_copy_str(main_dbg_profile_dir, sizeof(main_dbg_profile_dir), dir);
	mainui_debug_profile_status_set(ok ? "Debugger profile saved." : "Debugger profile saved, but symbol cache update failed.");
	main_dbg_profile_dirty = FALSE;
	main_dbg_profile_loaded = TRUE;
	main_system_message(ok ? "DEBUGGER PROFILE SAVED" : "DEBUGGER PROFILE SAVED (CACHE PARTIAL)");
	return TRUE;
}

static boole mainui_debug_profile_load_current(void)
{
	char dir[APPCFG_PATH_MAX];
	char cfg_path[APPCFG_PATH_MAX];
	char cache_path[APPCFG_PATH_MAX];
	char labels_path[APPCFG_PATH_MAX];
	FILE* f;
	char line[512];
	char symbols_file[APPCFG_PATH_MAX];
	boole had_cfg = FALSE;
	boole symbols_loaded = FALSE;
	boole labels_loaded = FALSE;
	if (!mainui_debug_profile_build_dir(dir, sizeof(dir))){
		main_dbg_profile_dir[0] = 0;
		mainui_debug_profile_status_set("No ROM-specific debugger profile available.");
		main_dbg_profile_loaded = TRUE;
		main_system_message("DEBUGGER PROFILE UNAVAILABLE");
		return FALSE;
	}
	main_copy_str(main_dbg_profile_dir, sizeof(main_dbg_profile_dir), dir);
	mainui_debug_profile_default_paths(dir, cfg_path, sizeof(cfg_path), cache_path, sizeof(cache_path), labels_path, sizeof(labels_path));
	mainui_debug_symbols_reset_runtime();
	mainui_debug_symbol_status_set("No symbols loaded.");
	mainui_debug_set_symbols_file("");
	cu_avr_breakpoints_clear();
	mainui_debug_nav_clear();
	main_suppress_watchpoint_system_messages = TRUE;
	cu_avr_watchpoints_clear();
#ifdef ENABLE_MICROUI
	mui_debug_value_watches_reset_defaults();
#endif
	symbols_file[0] = 0;
	f = fopen(cfg_path, "r");
	if (f != NULL){
		had_cfg = TRUE;
		while (fgets(line, sizeof(line), f) != NULL){
			char* p = line;
			char* eq;
			while ((*p != 0) && isspace((unsigned char)(*p))){ p++; }
			if ((*p == 0) || (*p == '#') || (*p == ';') || (*p == '\n') || (*p == '\r')){ continue; }
			eq = strchr(p, '=');
			if (eq == NULL){ continue; }
			*eq++ = 0;
			mainui_debug_symbol_trim(p);
			mainui_debug_symbol_trim(eq);
			if (strcmp(p, "SymbolsFile") == 0){
				main_copy_str(symbols_file, sizeof(symbols_file), eq);
			}else if (strncmp(p, "Watchpoint", 10) == 0){
				unsigned slotu, enu, regu, flagu, startu, endu;
				if ((sscanf(p, "Watchpoint%u", &slotu) == 1) && (slotu < MAINUI_DBG_WATCH_SLOTS) && (sscanf(eq, "%u,%u,%u,%x,%x", &enu, &regu, &flagu, &startu, &endu) == 5)){
					mainui_debug_watchpoint_set((auint)slotu, (enu != 0U), (auint)regu, (auint)flagu, (auint)startu, (auint)endu);
				}
			}else if (strncmp(p, "Watch", 5) == 0){
				unsigned slotu, enu, regu;
				char addrbuf[32];
				if ((sscanf(p, "Watch%u", &slotu) == 1) && (slotu < MAINUI_DBG_VALUE_WATCHES) && (sscanf(eq, "%u,%u,%31s", &enu, &regu, addrbuf) == 3)){
#ifdef ENABLE_MICROUI
					mui_debug_value_watch_set((auint)slotu, (enu != 0U), (auint)regu, addrbuf);
#endif
				}
			}else if (strcmp(p, "Breakpoint") == 0){
				boole ok;
				auint bp = mainui_debug_symbol_addr_parse(eq, &ok);
				if (ok){ cu_avr_breakpoint_set(bp & 0x7FFFU, TRUE); }
			}
		}
		fclose(f);
	}
	if (symbols_file[0] != 0){
		mainui_debug_set_symbols_file(symbols_file);
		symbols_loaded = mainui_debug_load_symbols_file(symbols_file);
	}
	if ((!symbols_loaded) && main_profile_file_exists(cache_path)){
		mainui_debug_symbols_reset_runtime();
		symbols_loaded = mainui_debug_symbols_load_cache_file(cache_path);
	}
	if (main_profile_file_exists(labels_path)){
		labels_loaded = mainui_debug_symbols_merge_labels_file(labels_path);
	}
	main_suppress_watchpoint_system_messages = FALSE;
	if (!had_cfg){
		mainui_debug_profile_status_set((symbols_loaded || labels_loaded) ? "Debugger profile labels/cache loaded." : "No debugger profile yet for this ROM.");
		main_system_message((symbols_loaded || labels_loaded) ? "DEBUGGER PROFILE LABELS/CACHE LOADED" : "NO DEBUGGER PROFILE FOR THIS ROM");
	}else{
		mainui_debug_profile_status_set((symbols_loaded || labels_loaded) ? "Debugger profile loaded." : "Debugger profile loaded (no symbols). ");
		main_system_message((symbols_loaded || labels_loaded) ? "DEBUGGER PROFILE LOADED" : "DEBUGGER PROFILE LOADED (NO SYMBOLS)");
	}
	main_dbg_profile_dirty = FALSE;
	return TRUE;
}

char const* mainui_debug_get_profile_dir(void)
{
	return main_dbg_profile_dir;
}

char const* mainui_debug_get_profile_status(void)
{
	return main_dbg_profile_status;
}

void mainui_debug_profile_mark_dirty(void)
{
	main_dbg_profile_dirty = TRUE;
}

boole mainui_debug_profile_save_now(void)
{
	return mainui_debug_profile_save_current();
}

boole mainui_debug_profile_reload(void)
{
	main_dbg_profile_loaded = FALSE;
	return mainui_debug_profile_load_current();
}

boole mainui_debug_profile_ensure_loaded(void)
{
	if (main_dbg_profile_loaded){ return TRUE; }
	return mainui_debug_profile_load_current();
}

char const* mainui_debug_get_symbols_file(void)
{
	return main_dbg_symbol_file;
}

char const* mainui_debug_get_symbols_status(void)
{
	return main_dbg_symbol_status;
}

auint mainui_debug_get_symbol_count(void)
{
	return main_dbg_symbol_count;
}

void mainui_debug_set_symbols_file(char const* path)
{
	main_copy_str(main_dbg_symbol_file, sizeof(main_dbg_symbol_file), (path != NULL) ? path : "");
}

void mainui_debug_clear_symbols(void)
{
	mainui_debug_symbols_reset_runtime();
	mainui_debug_symbol_status_set("No symbols loaded.");
	main_dbg_profile_dirty = TRUE;
	main_system_message("SYMBOLS CLEARED");
}

boole mainui_debug_load_symbols_file(char const* path)
{
	FILE* f;
	char  status[160];
	boole ok = FALSE;
	if ((path == NULL) || (path[0] == 0)){
		mainui_debug_symbol_status_set("No symbol file selected.");
		main_system_error("SYMBOL LOAD FAILED");
		return FALSE;
	}
	mainui_debug_set_symbols_file(path);
	mainui_debug_symbols_reset_runtime();
	status[0] = 0;
	if (mainui_debug_symbols_is_elf_file(path) || mainui_debug_symbols_ext_eq(path, ".elf")){
		ok = mainui_debug_symbols_load_elf_file(path, status, sizeof(status));
		mainui_debug_symbol_status_set(status);
		main_dbg_profile_dirty = TRUE;
		if (ok){ main_system_message("SYMBOLS LOADED: %s", main_path_basename(path)); }
		else{ main_system_error("SYMBOL LOAD FAILED: %s", main_path_basename(path)); }
		return ok;
	}
	f = fopen(path, "r");
	if (f == NULL){
		snprintf(status, sizeof(status), "Symbol open failed: %s", path);
		mainui_debug_symbol_status_set(status);
		main_system_error("SYMBOL LOAD FAILED: %s", main_path_basename(path));
		return FALSE;
	}
	if (mainui_debug_symbols_ext_eq(path, ".map")){
		ok = mainui_debug_symbols_load_map_stream(f, path, status, sizeof(status));
	}else{
		ok = mainui_debug_symbols_load_text_stream(f, path, status, sizeof(status));
		if (!ok){
			mainui_debug_symbols_reset_runtime();
			if (fseek(f, 0L, SEEK_SET) == 0){
				ok = mainui_debug_symbols_load_map_stream(f, path, status, sizeof(status));
			}
		}
	}
	fclose(f);
	mainui_debug_symbol_status_set(status);
	main_dbg_profile_dirty = TRUE;
	if (ok){ main_system_message("SYMBOLS LOADED: %s", main_path_basename(path)); }
	else{ main_system_error("SYMBOL LOAD FAILED: %s", main_path_basename(path)); }
	return ok;
}

static auint mainui_debug_get_prog_word_raw(auint word_addr);
static auint mainui_debug_disasm_word_count(auint opcode);

static void mainui_debug_run_status_set(char const* text)
{
	main_copy_str(main_dbg_run_status, sizeof(main_dbg_run_status), (text != NULL) ? text : "");
}

static void mainui_debug_report_break(auint addr)
{
	auint ws, wr, wf, wa, wv, wp;
	if (mainui_debug_get_last_watch_hit(&ws, &wr, &wf, &wa, &wv, &wp)){
		print_message("Watchpoint hit: slot %u %s %04X=%02X @ %04X\n",
		              (unsigned)(ws + 1U),
		              ((wf & MAINUI_DBG_WATCH_WRITE) != 0U) ? "W" : "R",
		              (unsigned)wa, (unsigned)(wv & 0xFFU), (unsigned)(wp & 0x7FFFU));
		return;
	}
#if (FLAG_SELFCONT == 0)
	{
	 cu_spisd_trace_event_t sd;
	 if (cu_spisd_trace_break_notice_get(TRUE, &sd)){
		mainui_debug_run_status_set("SD trace breakpoint.");
		if (sd.kind == CU_SPISD_TRACE_KIND_INIT_FAIL){
			print_message("SD trace break: initialization failure @ %04X (cycle %u)\n", (unsigned)(sd.pc & 0x7FFFU), (unsigned)sd.cycle);
		}else if (sd.kind == CU_SPISD_TRACE_KIND_DATA_CRC){
			print_message("SD trace break: write data CRC reject, sector %u @ %04X\n", (unsigned)sd.sector, (unsigned)(sd.pc & 0x7FFFU));
		}else if (sd.kind == CU_SPISD_TRACE_KIND_LATENCY){
			print_message("SD trace break: %sCMD%u response latency %u cycles @ %04X\n", sd.app ? "A" : "", (unsigned)sd.cmd, (unsigned)sd.latency_cycles, (unsigned)(sd.pc & 0x7FFFU));
		}else{
			print_message("SD trace break: %sCMD%u sector %u R1=%02X @ %04X\n", sd.app ? "A" : "", (unsigned)sd.cmd, (unsigned)sd.sector, (unsigned)sd.r1, (unsigned)(sd.pc & 0x7FFFU));
		}
		return;
	 }
	}
#endif
	print_message("Breakpoint hit at %04X\n", (unsigned)(addr & 0x7FFFU));
}

static void mainui_debug_nav_clear(void)
{
	cu_debug_source_step_clear();
	cu_avr_temp_break_clear();
	cu_avr_debug_step_clear();
	mainui_debug_run_status_set("Idle.");
}

static void mainui_debug_prepare_run_control(void)
{
	main_dbg_break_hit = FALSE;
	main_dbg_break_addr = 0U;
	(void)cu_avr_watchpoint_get_last(TRUE, NULL, NULL, NULL, NULL, NULL, NULL);
#if (FLAG_SELFCONT == 0)
	(void)cu_spisd_trace_break_notice_get(TRUE, NULL);
#endif
}

static boole mainui_debug_decode_prog(auint word_addr, auint* out_word0, auint* out_word1, auint* out_opcode, auint* out_opid, auint* out_arg1, auint* out_arg2, auint* out_disp, auint* out_words)
{
	auint word0 = mainui_debug_get_prog_word_raw(word_addr);
	auint word1 = mainui_debug_get_prog_word_raw((word_addr + 1U) & 0x7FFFU);
	auint opcode = cu_avrc_compile(word0, word1);
	if (out_word0 != NULL){ *out_word0 = word0; }
	if (out_word1 != NULL){ *out_word1 = word1; }
	if (out_opcode != NULL){ *out_opcode = opcode; }
	if (out_opid != NULL){ *out_opid = opcode & 0x7FU; }
	if (out_arg1 != NULL){ *out_arg1 = (opcode >> 8) & 0xFFU; }
	if (out_arg2 != NULL){ *out_arg2 = (opcode >> 16) & 0xFFFFU; }
	if (out_disp != NULL){ *out_disp = (opcode >> 24) & 0x3FU; }
	if (out_words != NULL){ *out_words = mainui_debug_disasm_word_count(opcode); }
	return TRUE;
}

static boole mainui_debug_is_call_like_opid(auint opid)
{
	switch (opid & 0x7FU){
		case 0x2DU: /* CALL */
		case 0x32U: /* ICALL */
		case 0x41U: /* RCALL */
			return TRUE;
		default:
			return FALSE;
	}
}

static boole mainui_debug_step_out_target(auint* out_word_addr)
{
	cu_state_cpu_t const* cpu = cu_avr_get_state();
	auint sp;
	auint hi;
	auint lo;
	if (cpu == NULL){ return FALSE; }
	sp = ((auint)(cpu->iors[CU_IO_SPL])) | (((auint)(cpu->iors[CU_IO_SPH])) << 8);
	/*
	** CALL/RCALL/ICALL push a 16-bit return address and leave SP two bytes
	** below the stored pair. RET/RETI then increment SP, read the high byte,
	** increment again, and read the low byte. So a paused frame's current
	** return target is best approximated from SP+1 / SP+2.
	*/
	if ((sp + 2U) >= 0x1100U){ return FALSE; }
	hi = cpu->sram[(sp + 1U) & 0x0FFFU];
	lo = cpu->sram[(sp + 2U) & 0x0FFFU];
	if (out_word_addr != NULL){ *out_word_addr = (((hi << 8) | lo) & 0x7FFFU); }
	return TRUE;
}

static auint mainui_debug_get_prog_word_raw(auint word_addr)
{
	cu_state_cpu_t const* cpu = cu_avr_get_state();
	auint byte_addr = (word_addr & 0x7FFFU) << 1;
	return ((auint)(cpu->crom[byte_addr + 1U]) << 8) | (auint)(cpu->crom[byte_addr + 0U]);
}

static auint mainui_debug_disasm_word_count(auint opcode)
{
	return ((opcode & 0x80U) != 0U) ? 2U : 1U;
}

static auint mainui_debug_mask_bit(auint mask)
{
	auint bit;
	for (bit = 0U; bit < 16U; bit++){
		if ((mask & ((auint)1U << bit)) != 0U){ return bit; }
	}
	return 0U;
}

static char const* mainui_debug_ptr_name(auint reg)
{
	switch (reg & 0xFFU){
		case 26U: return "X";
		case 28U: return "Y";
		case 30U: return "Z";
		default:  return "?";
	}
}

static void mainui_debug_reg_name(char* buf, auint size, auint reg)
{
	if ((buf == NULL) || (size == 0U)){ return; }
	snprintf(buf, size, "r%u", (unsigned)(reg & 0x1FU));
}

static void mainui_debug_regpair_name(char* buf, auint size, auint reg)
{
	if ((buf == NULL) || (size == 0U)){ return; }
	snprintf(buf, size, "r%u:r%u", (unsigned)(((reg & 0x1FU) + 1U) & 0x1FU), (unsigned)(reg & 0x1FU));
}

static void mainui_debug_rel_target(char* buf, auint size, auint word_addr, auint rel)
{
	sint32 offs;
	auint  dst;
	char const* label;
	if ((buf == NULL) || (size == 0U)){ return; }
	offs = (sint32)(sint16)(rel & 0xFFFFU);
	dst = (auint)(((sint32)(word_addr & 0x7FFFU) + 1 + offs) & 0x7FFF);
	label = mainui_debug_prog_label(dst);
	if ((label != NULL) && (label[0] != 0)){
		snprintf(buf, size, "%s", label);
	}else{
		snprintf(buf, size, "%04X", (unsigned)dst);
	}
}

static char const* mainui_debug_io_name(auint addr)
{
	switch (addr & 0xFFU){
		case CU_IO_PINA: return "PINA";
		case CU_IO_DDRA: return "DDRA";
		case CU_IO_PORTA: return "PORTA";
		case CU_IO_PINB: return "PINB";
		case CU_IO_DDRB: return "DDRB";
		case CU_IO_PORTB: return "PORTB";
		case CU_IO_PINC: return "PINC";
		case CU_IO_DDRC: return "DDRC";
		case CU_IO_PORTC: return "PORTC";
		case CU_IO_PIND: return "PIND";
		case CU_IO_DDRD: return "DDRD";
		case CU_IO_PORTD: return "PORTD";
		case CU_IO_TIFR0: return "TIFR0";
		case CU_IO_TIFR1: return "TIFR1";
		case CU_IO_TIFR2: return "TIFR2";
		case CU_IO_PCIFR: return "PCIFR";
		case CU_IO_EIFR: return "EIFR";
		case CU_IO_EIMSK: return "EIMSK";
		case CU_IO_GPIOR0: return "GPIOR0";
		case CU_IO_EECR: return "EECR";
		case CU_IO_EEDR: return "EEDR";
		case CU_IO_EEARL: return "EEARL";
		case CU_IO_EEARH: return "EEARH";
		case CU_IO_GTCCR: return "GTCCR";
		case CU_IO_TCCR0A: return "TCCR0A";
		case CU_IO_TCCR0B: return "TCCR0B";
		case CU_IO_TCNT0: return "TCNT0";
		case CU_IO_OCR0A: return "OCR0A";
		case CU_IO_OCR0B: return "OCR0B";
		case CU_IO_GPIOR1: return "GPIOR1";
		case CU_IO_GPIOR2: return "GPIOR2";
		case CU_IO_SPCR: return "SPCR";
		case CU_IO_SPSR: return "SPSR";
		case CU_IO_SPDR: return "SPDR";
		case CU_IO_ACSR: return "ACSR";
		case CU_IO_OCDR: return "OCDR";
		case CU_IO_SMCR: return "SMCR";
		case CU_IO_MCUSR: return "MCUSR";
		case CU_IO_MCUCR: return "MCUCR";
		case CU_IO_SPMCSR: return "SPMCSR";
		case CU_IO_SPL: return "SPL";
		case CU_IO_SPH: return "SPH";
		case CU_IO_SREG: return "SREG";
		case CU_IO_WDTCSR: return "WDTCSR";
		case CU_IO_CLKPR: return "CLKPR";
		case CU_IO_PRR: return "PRR";
		case CU_IO_OSCCAL: return "OSCCAL";
		case CU_IO_PCICR: return "PCICR";
		case CU_IO_EICRA: return "EICRA";
		case CU_IO_PCMSK0: return "PCMSK0";
		case CU_IO_PCMSK1: return "PCMSK1";
		case CU_IO_PCMSK2: return "PCMSK2";
		case CU_IO_TIMSK0: return "TIMSK0";
		case CU_IO_TIMSK1: return "TIMSK1";
		case CU_IO_TIMSK2: return "TIMSK2";
		case CU_IO_PCMSK3: return "PCMSK3";
		case CU_IO_ADCL: return "ADCL";
		case CU_IO_ADCH: return "ADCH";
		case CU_IO_ADCSRA: return "ADCSRA";
		case CU_IO_ADCSRB: return "ADCSRB";
		case CU_IO_ADMUX: return "ADMUX";
		case CU_IO_DIDR0: return "DIDR0";
		case CU_IO_DIDR1: return "DIDR1";
		case CU_IO_TCCR1A: return "TCCR1A";
		case CU_IO_TCCR1B: return "TCCR1B";
		case CU_IO_TCCR1C: return "TCCR1C";
		case CU_IO_TCNT1L: return "TCNT1L";
		case CU_IO_TCNT1H: return "TCNT1H";
		case CU_IO_ICR1L: return "ICR1L";
		case CU_IO_ICR1H: return "ICR1H";
		case CU_IO_OCR1AL: return "OCR1AL";
		case CU_IO_OCR1AH: return "OCR1AH";
		case CU_IO_OCR1BL: return "OCR1BL";
		case CU_IO_OCR1BH: return "OCR1BH";
		case CU_IO_TCCR2A: return "TCCR2A";
		case CU_IO_TCCR2B: return "TCCR2B";
		case CU_IO_TCNT2: return "TCNT2";
		case CU_IO_OCR2A: return "OCR2A";
		case CU_IO_OCR2B: return "OCR2B";
		case CU_IO_ASSR: return "ASSR";
		case CU_IO_TWBR: return "TWBR";
		case CU_IO_TWSR: return "TWSR";
		case CU_IO_TWAR: return "TWAR";
		case CU_IO_TWDR: return "TWDR";
		case CU_IO_TWCR: return "TWCR";
		case CU_IO_TWAMR: return "TWAMR";
		case CU_IO_UCSR0A: return "UCSR0A";
		case CU_IO_UCSR0B: return "UCSR0B";
		case CU_IO_UCSR0C: return "UCSR0C";
		case CU_IO_UBRR0L: return "UBRR0L";
		case CU_IO_UBRR0H: return "UBRR0H";
		case CU_IO_UDR0: return "UDR0";
		default: return NULL;
	}
}

static boole mainui_debug_data_addr_name(char* buf, auint size, auint addr)
{
	char const* iname;
	if ((buf == NULL) || (size == 0U)){ return FALSE; }
	if ((addr & 0xFFFFU) < 0x20U){
		snprintf(buf, size, "r%u", (unsigned)(addr & 0x1FU));
		return TRUE;
	}
	iname = mainui_debug_data_label(addr);
	if ((iname != NULL) && (iname[0] != 0)){
		snprintf(buf, size, "%s", iname);
		return TRUE;
	}
	if ((addr & 0xFFFFU) < 0x100U){
		iname = mainui_debug_io_name(addr);
		if (iname != NULL){
			snprintf(buf, size, "%s", iname);
			return TRUE;
		}
	}
	return FALSE;
}

static auint mainui_debug_reg_value(cu_state_cpu_t const* cpu, auint reg)
{
	if (cpu == NULL){ return 0U; }
	return cpu->iors[reg & 0x1FU];
}

static auint mainui_debug_regpair_value(cu_state_cpu_t const* cpu, auint reg)
{
	if (cpu == NULL){ return 0U; }
	return (((auint)cpu->iors[(reg + 1U) & 0x1FU]) << 8) | (auint)cpu->iors[reg & 0x1FU];
}

static auint mainui_debug_data_read_abs(cu_state_cpu_t const* cpu, auint addr)
{
	if (cpu == NULL){ return 0U; }
	if ((addr & 0xFFFFU) < 0x100U){
		return cpu->iors[addr & 0xFFU];
	}
	return cpu->sram[addr & 0x0FFFU];
}

static auint CU_UNUSED_FN mainui_debug_sreg_bit_index(auint mask)
{
	auint i;
	for (i = 0U; i < 8U; i++){
		if (((mask >> i) & 1U) != 0U){ return i; }
	}
	return 0U;
}

static void mainui_debug_append_comment(char* out, auint out_size, char const* text, char const* comment)
{
	if ((out == NULL) || (out_size == 0U)){ return; }
	if ((comment != NULL) && (comment[0] != 0)){
		snprintf(out, out_size, "%s  ; %s", text, comment);
	}else{
		snprintf(out, out_size, "%s", text);
	}
}

static void mainui_debug_build_annotation(auint word_addr, auint opid, auint arg1, auint arg2, auint disp, char* comment, auint comment_size)
{
	cu_state_cpu_t const* cpu;
	boole                 is_current;
	char                  label[32];
	auint                 a;
	auint                 v;
	auint                 ptr;
	auint                 dst;
	auint                 src;
	auint                 bit;
	if ((comment == NULL) || (comment_size == 0U)){ return; }
	comment[0] = 0;
	cpu = cu_avr_get_state();
	is_current = ((cpu != NULL) && (((cpu->pc) & 0x7FFFU) == (word_addr & 0x7FFFU)));
	switch (opid){
		case 0x48U:
			snprintf(comment, comment_size, "r%u=%02X", (unsigned)(arg1 & 0x1FU), (unsigned)(arg2 & 0xFFU));
			break;
		case 0x38U:
			if (mainui_debug_data_addr_name(label, sizeof(label), arg2 & 0xFFU)){
				if (is_current){
					v = mainui_debug_data_read_abs(cpu, arg2 & 0xFFU);
					snprintf(comment, comment_size, "r%u=%s(%02X)", (unsigned)(arg1 & 0x1FU), label, (unsigned)v);
				}else{
					snprintf(comment, comment_size, "%s", label);
				}
			}
			break;
		case 0x39U:
			if (mainui_debug_data_addr_name(label, sizeof(label), arg1 & 0xFFU)){
				if (is_current){
					v = mainui_debug_reg_value(cpu, arg2);
					snprintf(comment, comment_size, "%s=%02X", label, (unsigned)v);
				}else{
					snprintf(comment, comment_size, "%s", label);
				}
			}
			break;
		case 0x1CU:
			if (mainui_debug_data_addr_name(label, sizeof(label), arg2 & 0xFFFFU)){
				if (is_current){
					v = mainui_debug_reg_value(cpu, arg1);
					snprintf(comment, comment_size, "%s=%02X", label, (unsigned)v);
				}else{
					snprintf(comment, comment_size, "%s", label);
				}
			}else if (is_current){
				v = mainui_debug_reg_value(cpu, arg1);
				snprintf(comment, comment_size, "[%04X]=%02X", (unsigned)(arg2 & 0xFFFFU), (unsigned)v);
			}
			break;
		case 0x20U:
			if (is_current){
				v = mainui_debug_data_read_abs(cpu, arg2 & 0xFFFFU);
				if (mainui_debug_data_addr_name(label, sizeof(label), arg2 & 0xFFFFU)){
					snprintf(comment, comment_size, "r%u=%s(%02X)", (unsigned)(arg1 & 0x1FU), label, (unsigned)v);
				}else{
					snprintf(comment, comment_size, "r%u=[%04X]=%02X", (unsigned)(arg1 & 0x1FU), (unsigned)(arg2 & 0xFFFFU), (unsigned)v);
				}
			}else if (mainui_debug_data_addr_name(label, sizeof(label), arg2 & 0xFFFFU)){
				snprintf(comment, comment_size, "%s", label);
			}
			break;
		case 0x1DU:
		case 0x1EU:
		case 0x1FU:
			if (is_current){
				ptr = mainui_debug_regpair_value(cpu, arg2);
				a = ptr;
				if (opid == 0x1DU){ a = (ptr + disp) & 0xFFFFU; }
				if (opid == 0x1EU){ a = (ptr - 1U) & 0xFFFFU; }
				v = mainui_debug_reg_value(cpu, arg1);
				if (opid == 0x1FU){
					snprintf(comment, comment_size, "[%04X]=%02X, %s->%04X", (unsigned)a, (unsigned)v, mainui_debug_ptr_name(arg2), (unsigned)((ptr + 1U) & 0xFFFFU));
				}else if (opid == 0x1EU){
					snprintf(comment, comment_size, "%s->%04X, [%04X]=%02X", mainui_debug_ptr_name(arg2), (unsigned)a, (unsigned)a, (unsigned)v);
				}else{
					snprintf(comment, comment_size, "[%04X]=%02X", (unsigned)a, (unsigned)v);
				}
			}
			break;
		case 0x21U:
		case 0x22U:
		case 0x23U:
			if (is_current){
				ptr = mainui_debug_regpair_value(cpu, arg2);
				a = ptr;
				if (opid == 0x21U){ a = (ptr + disp) & 0xFFFFU; }
				if (opid == 0x22U){ a = (ptr - 1U) & 0xFFFFU; }
				v = mainui_debug_data_read_abs(cpu, a);
				if (opid == 0x23U){
					snprintf(comment, comment_size, "r%u=[%04X]=%02X, %s->%04X", (unsigned)(arg1 & 0x1FU), (unsigned)a, (unsigned)v, mainui_debug_ptr_name(arg2), (unsigned)((ptr + 1U) & 0xFFFFU));
				}else if (opid == 0x22U){
					snprintf(comment, comment_size, "%s->%04X, r%u=[%04X]=%02X", mainui_debug_ptr_name(arg2), (unsigned)a, (unsigned)(arg1 & 0x1FU), (unsigned)a, (unsigned)v);
				}else{
					snprintf(comment, comment_size, "r%u=[%04X]=%02X", (unsigned)(arg1 & 0x1FU), (unsigned)a, (unsigned)v);
				}
			}
			break;
		case 0x11U:
			if (is_current){
				v = mainui_debug_reg_value(cpu, arg2);
				snprintf(comment, comment_size, "r%u=%02X", (unsigned)(arg1 & 0x1FU), (unsigned)v);
			}
			break;
		case 0x01U:
			if (is_current){
				v = mainui_debug_regpair_value(cpu, arg2);
				snprintf(comment, comment_size, "r%u:r%u=%04X", (unsigned)(((arg1 + 1U) & 0x1FU)), (unsigned)(arg1 & 0x1FU), (unsigned)v);
			}
			break;
		case 0x15U:
		case 0x16U:
		case 0x14U:
		case 0x13U:
			if (is_current){
				dst = mainui_debug_reg_value(cpu, arg1);
				src = arg2 & 0xFFU;
				v = dst;
				if (opid == 0x15U){ v = dst | src; }
				if (opid == 0x16U){ v = dst & src; }
				if (opid == 0x14U){ v = (dst - src) & 0xFFU; }
				if (opid == 0x13U){ v = (dst - (src + (cpu->iors[CU_IO_SREG] & 1U))) & 0xFFU; }
				snprintf(comment, comment_size, "r%u=%02X", (unsigned)(arg1 & 0x1FU), (unsigned)v);
			}
			break;
		case 0x24U:
		case 0x25U:
		case 0x26U:
		case 0x27U:
		case 0x28U:
		case 0x29U:
		case 0x2AU:
		case 0x2BU:
			if (is_current){
				dst = mainui_debug_reg_value(cpu, arg1);
				v = dst;
				if (opid == 0x24U){ v = dst ^ 0xFFU; }
				if (opid == 0x25U){ v = (-((sint32)(dst & 0xFFU))) & 0xFFU; }
				if (opid == 0x26U){ v = ((dst >> 4) | (dst << 4)) & 0xFFU; }
				if (opid == 0x27U){ v = (dst + 1U) & 0xFFU; }
				if (opid == 0x28U){ v = ((dst & 0x80U) | (dst >> 1)) & 0xFFU; }
				if (opid == 0x29U){ v = (dst >> 1) & 0xFFU; }
				if (opid == 0x2AU){ v = (((cpu->iors[CU_IO_SREG] & 1U) << 7) | (dst >> 1)) & 0xFFU; }
				if (opid == 0x2BU){ v = (dst - 1U) & 0xFFU; }
				snprintf(comment, comment_size, "r%u=%02X", (unsigned)(arg1 & 0x1FU), (unsigned)v);
			}
			break;
		case 0x09U:
		case 0x0DU:
		case 0x0CU:
		case 0x08U:
		case 0x0EU:
		case 0x0FU:
		case 0x10U:
			if (is_current){
				dst = mainui_debug_reg_value(cpu, arg1);
				src = mainui_debug_reg_value(cpu, arg2);
				v = dst;
				if (opid == 0x09U){ v = (dst + src) & 0xFFU; }
				if (opid == 0x0DU){ v = (dst + src + (cpu->iors[CU_IO_SREG] & 1U)) & 0xFFU; }
				if (opid == 0x0CU){ v = (dst - src) & 0xFFU; }
				if (opid == 0x08U){ v = (dst - (src + (cpu->iors[CU_IO_SREG] & 1U))) & 0xFFU; }
				if (opid == 0x0EU){ v = dst & src; }
				if (opid == 0x0FU){ v = dst ^ src; }
				if (opid == 0x10U){ v = dst | src; }
				snprintf(comment, comment_size, "r%u=%02X", (unsigned)(arg1 & 0x1FU), (unsigned)v);
			}
			break;
		case 0x12U:
			if (is_current){
				dst = mainui_debug_reg_value(cpu, arg1);
				snprintf(comment, comment_size, "compare %02X vs %02X", (unsigned)dst, (unsigned)(arg2 & 0xFFU));
			}
			break;
		case 0x07U:
		case 0x0BU:
		case 0x0AU:
			if (is_current){
				dst = mainui_debug_reg_value(cpu, arg1);
				src = mainui_debug_reg_value(cpu, arg2);
				if (opid == 0x0AU){
					snprintf(comment, comment_size, "skip %s", (dst == src) ? "yes" : "no");
				}else if (opid == 0x07U){
					snprintf(comment, comment_size, "compare %02X vs %02X+C", (unsigned)dst, (unsigned)src);
				}else{
					snprintf(comment, comment_size, "compare %02X vs %02X", (unsigned)dst, (unsigned)src);
				}
			}
			break;
		case 0x3AU:
		case 0x3BU:
			if (is_current){
				dst = mainui_debug_regpair_value(cpu, arg1);
				v = (opid == 0x3AU) ? ((dst + (arg2 & 0xFFFFU)) & 0xFFFFU) : ((dst - (arg2 & 0xFFFFU)) & 0xFFFFU);
				snprintf(comment, comment_size, "r%u:r%u=%04X", (unsigned)(((arg1 + 1U) & 0x1FU)), (unsigned)(arg1 & 0x1FU), (unsigned)v);
			}
			break;
		case 0x3CU:
		case 0x3EU:
		case 0x3DU:
		case 0x3FU:
			bit = mainui_debug_mask_bit(arg2);
			a = arg1 & 0xFFU;
			if (mainui_debug_data_addr_name(label, sizeof(label), a)){
				if (is_current){
					v = mainui_debug_data_read_abs(cpu, a);
					if (opid == 0x3CU){
						snprintf(comment, comment_size, "%s=%02X", label, (unsigned)(v & (~(1U << bit))));
					}else if (opid == 0x3EU){
						snprintf(comment, comment_size, "%s=%02X", label, (unsigned)(v | (1U << bit)));
					}else if (opid == 0x3DU){
						snprintf(comment, comment_size, "%s bit%u %s", label, (unsigned)bit, ((v & (1U << bit)) == 0U) ? "clear -> skip" : "set");
					}else{
						snprintf(comment, comment_size, "%s bit%u %s", label, (unsigned)bit, ((v & (1U << bit)) != 0U) ? "set -> skip" : "clear");
					}
				}else{
					snprintf(comment, comment_size, "%s", label);
				}
			}
			break;
		case 0x46U:
		case 0x47U:
			if (is_current){
				v = mainui_debug_reg_value(cpu, arg1);
				bit = mainui_debug_mask_bit(arg2);
				snprintf(comment, comment_size, "skip %s", ((opid == 0x46U) ? ((v & (1U << bit)) == 0U) : ((v & (1U << bit)) != 0U)) ? "yes" : "no");
			}
			break;
		case 0x4BU: /* Speed whisper retains RJMP disassembly. */
		case 0x40U:
			mainui_debug_rel_target(label, sizeof(label), word_addr, arg2);
			snprintf(comment, comment_size, "->%s", label);
			break;
		case 0x41U:
			mainui_debug_rel_target(label, sizeof(label), word_addr, arg2);
			snprintf(comment, comment_size, "call %s", label);
			break;
		case 0x42U:
		case 0x43U:
			mainui_debug_rel_target(label, sizeof(label), word_addr, arg2);
			if (is_current){
				v = cpu->iors[CU_IO_SREG] & arg1;
				snprintf(comment, comment_size, "%s -> %s", ((opid == 0x42U) ? (v != 0U) : (v == 0U)) ? "taken" : "not taken", label);
			}else{
				snprintf(comment, comment_size, "->%s", label);
			}
			break;
		case 0x1AU:
			if (is_current){
				v = mainui_debug_reg_value(cpu, arg1);
				snprintf(comment, comment_size, "push %02X", (unsigned)v);
			}
			break;
		case 0x1BU:
			if (is_current){
				v = cpu->sram[(cpu->iors[CU_IO_SPL] | ((auint)cpu->iors[CU_IO_SPH] << 8)) & 0x0FFFU];
				snprintf(comment, comment_size, "r%u<=%02X", (unsigned)(arg1 & 0x1FU), (unsigned)v);
			}
			break;
		default:
			break;
	}
}

boole mainui_debug_get_disasm(auint word_addr, char* out, auint out_size, auint* out_words)
{
	auint word0;
	auint word1;
	auint opcode;
	auint opid;
	auint arg1;
	auint arg2;
	auint disp;
	char  ra[16];
	char  rb[16];
	char  rc[16];
	char  text[160];
	char  comment[192];

	if ((out == NULL) || (out_size == 0U)){ return FALSE; }
	mainui_debug_decode_prog(word_addr, &word0, &word1, &opcode, &opid, &arg1, &arg2, &disp, out_words);
	mainui_debug_reg_name(ra, sizeof(ra), arg1);
	mainui_debug_reg_name(rb, sizeof(rb), arg2);
	mainui_debug_regpair_name(rc, sizeof(rc), arg1);
	text[0] = 0;
	comment[0] = 0;

	switch (opid){
		case 0x00U: snprintf(text, sizeof(text), "NOP"); break;
		case 0x01U: snprintf(text, sizeof(text), "MOVW %s,%s", rc, rb); break;
		case 0x02U: snprintf(text, sizeof(text), "MULS %s,%s", ra, rb); break;
		case 0x03U: snprintf(text, sizeof(text), "MULSU %s,%s", ra, rb); break;
		case 0x04U: snprintf(text, sizeof(text), "FMUL %s,%s", ra, rb); break;
		case 0x05U: snprintf(text, sizeof(text), "FMULS %s,%s", ra, rb); break;
		case 0x06U: snprintf(text, sizeof(text), "FMULSU %s,%s", ra, rb); break;
		case 0x07U: snprintf(text, sizeof(text), "CPC %s,%s", ra, rb); break;
		case 0x08U: snprintf(text, sizeof(text), "SBC %s,%s", ra, rb); break;
		case 0x09U: snprintf(text, sizeof(text), "ADD %s,%s", ra, rb); break;
		case 0x0AU: snprintf(text, sizeof(text), "CPSE %s,%s", ra, rb); break;
		case 0x0BU: snprintf(text, sizeof(text), "CP %s,%s", ra, rb); break;
		case 0x0CU: snprintf(text, sizeof(text), "SUB %s,%s", ra, rb); break;
		case 0x0DU: snprintf(text, sizeof(text), "ADC %s,%s", ra, rb); break;
		case 0x0EU: snprintf(text, sizeof(text), "AND %s,%s", ra, rb); break;
		case 0x0FU: snprintf(text, sizeof(text), "EOR %s,%s", ra, rb); break;
		case 0x10U: snprintf(text, sizeof(text), "OR %s,%s", ra, rb); break;
		case 0x11U: snprintf(text, sizeof(text), "MOV %s,%s", ra, rb); break;
		case 0x12U: snprintf(text, sizeof(text), "CPI %s,%02X", ra, (unsigned)(arg2 & 0xFFU)); break;
		case 0x13U: snprintf(text, sizeof(text), "SBCI %s,%02X", ra, (unsigned)(arg2 & 0xFFU)); break;
		case 0x14U: snprintf(text, sizeof(text), "SUBI %s,%02X", ra, (unsigned)(arg2 & 0xFFU)); break;
		case 0x15U: snprintf(text, sizeof(text), "ORI %s,%02X", ra, (unsigned)(arg2 & 0xFFU)); break;
		case 0x16U: snprintf(text, sizeof(text), "ANDI %s,%02X", ra, (unsigned)(arg2 & 0xFFU)); break;
		case 0x17U: snprintf(text, sizeof(text), "SPM"); break;
		case 0x18U: snprintf(text, sizeof(text), "LPM %s,Z", ra); break;
		case 0x19U: snprintf(text, sizeof(text), "LPM %s,Z+", ra); break;
		case 0x1AU: snprintf(text, sizeof(text), "PUSH %s", ra); break;
		case 0x1BU: snprintf(text, sizeof(text), "POP %s", ra); break;
		case 0x1CU: snprintf(text, sizeof(text), "STS %04X,%s", (unsigned)(arg2 & 0xFFFFU), ra); break;
		case 0x1DU: snprintf(text, sizeof(text), "ST %s+%u,%s", mainui_debug_ptr_name(arg2), (unsigned)disp, ra); break;
		case 0x1EU: snprintf(text, sizeof(text), "ST -%s,%s", mainui_debug_ptr_name(arg2), ra); break;
		case 0x1FU: snprintf(text, sizeof(text), "ST %s+,%s", mainui_debug_ptr_name(arg2), ra); break;
		case 0x20U: snprintf(text, sizeof(text), "LDS %s,%04X", ra, (unsigned)(arg2 & 0xFFFFU)); break;
		case 0x21U: snprintf(text, sizeof(text), "LD %s,%s+%u", ra, mainui_debug_ptr_name(arg2), (unsigned)disp); break;
		case 0x22U: snprintf(text, sizeof(text), "LD %s,-%s", ra, mainui_debug_ptr_name(arg2)); break;
		case 0x23U: snprintf(text, sizeof(text), "LD %s,%s+", ra, mainui_debug_ptr_name(arg2)); break;
		case 0x24U: snprintf(text, sizeof(text), "COM %s", ra); break;
		case 0x25U: snprintf(text, sizeof(text), "NEG %s", ra); break;
		case 0x26U: snprintf(text, sizeof(text), "SWAP %s", ra); break;
		case 0x27U: snprintf(text, sizeof(text), "INC %s", ra); break;
		case 0x28U: snprintf(text, sizeof(text), "ASR %s", ra); break;
		case 0x29U: snprintf(text, sizeof(text), "LSR %s", ra); break;
		case 0x2AU: snprintf(text, sizeof(text), "ROR %s", ra); break;
		case 0x2BU: snprintf(text, sizeof(text), "DEC %s", ra); break;
		case 0x2CU: snprintf(text, sizeof(text), "JMP %04X", (unsigned)(arg2 & 0xFFFFU)); break;
		case 0x2DU: snprintf(text, sizeof(text), "CALL %04X", (unsigned)(arg2 & 0xFFFFU)); break;
		case 0x2EU: snprintf(text, sizeof(text), "BSET %u", (unsigned)mainui_debug_mask_bit(arg1)); break;
		case 0x2FU: snprintf(text, sizeof(text), "BCLR %u", (unsigned)mainui_debug_mask_bit(arg1)); break;
		case 0x30U: snprintf(text, sizeof(text), "IJMP"); break;
		case 0x31U: snprintf(text, sizeof(text), "RET"); break;
		case 0x32U: snprintf(text, sizeof(text), "ICALL"); break;
		case 0x33U: snprintf(text, sizeof(text), "RETI"); break;
		case 0x34U: snprintf(text, sizeof(text), "SLEEP"); break;
		case 0x35U: snprintf(text, sizeof(text), "BREAK"); break;
		case 0x36U: snprintf(text, sizeof(text), "WDR"); break;
		case 0x37U: snprintf(text, sizeof(text), "MUL %s,%s", ra, rb); break;
		case 0x38U: snprintf(text, sizeof(text), "IN %s,%02X", ra, (unsigned)(arg2 & 0xFFU)); break;
		case 0x39U: snprintf(text, sizeof(text), "OUT %02X,%s", (unsigned)(arg1 & 0xFFU), rb); break;
		case 0x3AU: snprintf(text, sizeof(text), "ADIW %s,%u", rc, (unsigned)(arg2 & 0xFFFFU)); break;
		case 0x3BU: snprintf(text, sizeof(text), "SBIW %s,%u", rc, (unsigned)(arg2 & 0xFFFFU)); break;
		case 0x3CU: snprintf(text, sizeof(text), "CBI %02X,%u", (unsigned)(arg1 & 0xFFU), (unsigned)mainui_debug_mask_bit(arg2)); break;
		case 0x3DU: snprintf(text, sizeof(text), "SBIC %02X,%u", (unsigned)(arg1 & 0xFFU), (unsigned)mainui_debug_mask_bit(arg2)); break;
		case 0x3EU: snprintf(text, sizeof(text), "SBI %02X,%u", (unsigned)(arg1 & 0xFFU), (unsigned)mainui_debug_mask_bit(arg2)); break;
		case 0x3FU: snprintf(text, sizeof(text), "SBIS %02X,%u", (unsigned)(arg1 & 0xFFU), (unsigned)mainui_debug_mask_bit(arg2)); break;
		case 0x4BU: /* Speed whisper retains RJMP disassembly. */
		case 0x40U:
			mainui_debug_rel_target(rb, sizeof(rb), word_addr, arg2);
			snprintf(text, sizeof(text), "RJMP %s", rb);
			break;
		case 0x41U:
			mainui_debug_rel_target(rb, sizeof(rb), word_addr, arg2);
			snprintf(text, sizeof(text), "RCALL %s", rb);
			break;
		case 0x42U:
			mainui_debug_rel_target(rb, sizeof(rb), word_addr, arg2);
			snprintf(text, sizeof(text), "BRBS %u,%s", (unsigned)mainui_debug_mask_bit(arg1), rb);
			break;
		case 0x43U:
			mainui_debug_rel_target(rb, sizeof(rb), word_addr, arg2);
			snprintf(text, sizeof(text), "BRBC %u,%s", (unsigned)mainui_debug_mask_bit(arg1), rb);
			break;
		case 0x44U: snprintf(text, sizeof(text), "BLD %s,%u", ra, (unsigned)(arg2 & 0x7U)); break;
		case 0x45U: snprintf(text, sizeof(text), "BST %s,%u", ra, (unsigned)(arg2 & 0x7U)); break;
		case 0x46U: snprintf(text, sizeof(text), "SBRC %s,%u", ra, (unsigned)mainui_debug_mask_bit(arg2)); break;
		case 0x47U: snprintf(text, sizeof(text), "SBRS %s,%u", ra, (unsigned)mainui_debug_mask_bit(arg2)); break;
		case 0x48U: snprintf(text, sizeof(text), "LDI %s,%02X", ra, (unsigned)(arg2 & 0xFFU)); break;
		case 0x49U: snprintf(text, sizeof(text), "PIXEL %s", rb); break;
		default:
			snprintf(text, sizeof(text), "UNDEF");
			break;
	}
	mainui_debug_build_annotation(word_addr, opid, arg1, arg2, disp, comment, sizeof(comment));
	mainui_debug_append_comment(out, out_size, text, comment);
	{
		char const* plabel = mainui_debug_prog_label(word_addr);
		if ((plabel != NULL) && (plabel[0] != 0)){
			char tmp[384];
			snprintf(tmp, sizeof(tmp), "%s: %s", plabel, out);
			main_copy_str(out, out_size, tmp);
		}
	}
	return TRUE;
}

boole mainui_debug_is_paused(void)
{
	return main_ispause;
}

void mainui_debug_set_paused(boole paused)
{
	boole was_paused = main_ispause;
	if (cu_debug_source_step_active){ mainui_debug_run_status_set("Source step cancelled."); }
	cu_debug_source_step_clear();
	main_ispause = paused;
	if (!paused){
		main_isadvfr = FALSE;
		main_dbg_break_hit = FALSE;
		main_dbg_break_addr = 0U;
	}
	if (was_paused != main_ispause){
		main_system_message(main_ispause ? "EMULATION PAUSED" : "EMULATION RESUMED");
	}
}

void mainui_debug_step_frame(void)
{
	mainui_debug_nav_clear();
	mainui_debug_prepare_run_control();
	main_isadvfr = TRUE;
	main_system_message("DEBUGGER STEP FRAME");
}

void mainui_debug_step_instruction(void)
{
	mainui_debug_nav_clear();
	mainui_debug_prepare_run_control();
	cu_avr_debug_step_instructions(1U);
	mainui_debug_run_status_set("Step instruction armed.");
	main_ispause = FALSE;
	main_isadvfr = FALSE;
	main_system_message("DEBUGGER STEP INSTRUCTION");
}

boole mainui_debug_step_source(auint mode, auint instruction_limit)
{
	if (!main_ispause || !cu_debug_source_row_count() || mode < CU_SOURCE_STEP_INTO || mode > CU_SOURCE_STEP_OUT){ return FALSE; }
	if (!instruction_limit || instruction_limit > 1000000U){ return FALSE; }
	mainui_debug_nav_clear();
	mainui_debug_prepare_run_control();
	if (!cu_debug_source_step_begin(cu_avr_get_state()->pc, mode, instruction_limit)){ return FALSE; }
	main_ispause = FALSE;
	main_isadvfr = FALSE;
	return TRUE;
}

boole mainui_debug_step_over(void)
{
	cu_state_cpu_t const* cpu = cu_avr_get_state();
	auint opid;
	auint words;
	auint target;
	if (cpu == NULL){ return FALSE; }
	mainui_debug_decode_prog(cpu->pc & 0x7FFFU, NULL, NULL, NULL, &opid, NULL, NULL, NULL, &words);
	if (!mainui_debug_is_call_like_opid(opid)){
		mainui_debug_step_instruction();
		mainui_debug_run_status_set("Step-over fell back to single-instruction step.");
		return TRUE;
	}
	target = (cpu->pc + ((words == 0U) ? 1U : words)) & 0x7FFFU;
	mainui_debug_nav_clear();
	mainui_debug_prepare_run_control();
	cu_avr_temp_break_set(target, TRUE);
	snprintf(main_dbg_run_status, sizeof(main_dbg_run_status), "Step-over armed for %04X.", (unsigned)target);
	main_ispause = FALSE;
	main_isadvfr = FALSE;
	main_system_message("DEBUGGER STEP OVER: %04X", (unsigned)target);
	return TRUE;
}

boole mainui_debug_step_out(void)
{
	auint target;
	if (!mainui_debug_step_out_target(&target)){
		mainui_debug_run_status_set("Step-out unavailable (no return target found).");
		return FALSE;
	}
	mainui_debug_nav_clear();
	mainui_debug_prepare_run_control();
	cu_avr_temp_break_set(target, TRUE);
	snprintf(main_dbg_run_status, sizeof(main_dbg_run_status), "Step-out armed for %04X.", (unsigned)target);
	main_ispause = FALSE;
	main_isadvfr = FALSE;
	main_system_message("DEBUGGER STEP OUT: %04X", (unsigned)target);
	return TRUE;
}

boole mainui_debug_run_to_word(auint word_addr)
{
	auint target = word_addr & 0x7FFFU;
	mainui_debug_nav_clear();
	mainui_debug_prepare_run_control();
	cu_avr_temp_break_set(target, TRUE);
	snprintf(main_dbg_run_status, sizeof(main_dbg_run_status), "Run-to armed for %04X.", (unsigned)target);
	main_ispause = FALSE;
	main_isadvfr = FALSE;
	main_system_message("DEBUGGER RUN TO: %04X", (unsigned)target);
	return TRUE;
}

boole mainui_debug_get_run_target(auint* out_word_addr)
{
	return cu_avr_temp_break_get(out_word_addr);
}

char const* mainui_debug_get_run_control_status(void)
{
	if (cu_debug_source_step_status()[0]){ return cu_debug_source_step_status(); }
	return main_dbg_run_status;
}

void mainui_debug_get_cpu(mainui_debug_cpu_t* out)
{
	cu_state_cpu_t const* cpu;
	cu_row_t const* row;
	auint i;
	if (out == NULL){ return; }
	memset(out, 0, sizeof(*out));
	cpu = cu_avr_get_state();
	row = cu_avr_get_row();
	out->pc = cpu->pc;
	out->cycle = cpu->cycle;
	out->sp = ((auint)(cpu->iors[CU_IO_SPH]) << 8) | (auint)(cpu->iors[CU_IO_SPL]);
	out->row_pulse = row->pno;
	out->sreg = cpu->iors[CU_IO_SREG];
	for (i = 0U; i < 32U; i++){
		out->regs[i] = cpu->iors[i];
	}
}

auint mainui_debug_get_sram_byte(auint addr)
{
	cu_state_cpu_t const* cpu = cu_avr_get_state();
	if (cpu == NULL){ return 0U; }
	return cpu->sram[addr & 0x0FFFU];
}

auint mainui_debug_get_io_byte(auint addr)
{
	cu_state_cpu_t const* cpu = cu_avr_get_state();
	if (cpu == NULL){ return 0U; }
	return cpu->iors[addr & 0x00FFU];
}

auint mainui_debug_get_mem_region_size(auint region)
{
	cu_state_cpu_t const*  cpu;
	cu_state_spir_t const* spir;
	auint                 i;
	boole                 has_flash = FALSE;
	if ((main_loaded_rom_path[0] == 0) && (main_rom_name[0] == 0)){
		return 0U;
	}
	switch (region){
		case MAINUI_DBG_MEM_SRAM:
			return (cu_avr_get_state() == NULL) ? 0U : 0x1000U;
		case MAINUI_DBG_MEM_SPIRAM:
			spir = cu_spir_get_state();
			return (spir == NULL) ? 0U : spir->size;
		case MAINUI_DBG_MEM_EEPROM:
			return (cu_avr_get_state() == NULL) ? 0U : 0x0800U;
		case MAINUI_DBG_MEM_FLASH:
			cpu = cu_avr_get_state();
			if (cpu == NULL){ return 0U; }
			for (i = 0U; i < 16U; ++i){
				if ((cpu->crom[i] != 0x00U) && (cpu->crom[i] != 0xFFU)){
					has_flash = TRUE;
					break;
				}
			}
			return has_flash ? 0x10000U : 0U;
		default:
			return 0U;
	}
}

auint mainui_debug_get_mem_region_byte(auint region, auint addr)
{
	cu_state_cpu_t const*  cpu;
	cu_state_spir_t const* spir;
	if ((main_loaded_rom_path[0] == 0) && (main_rom_name[0] == 0)){
		return 0U;
	}
	switch (region){
		case MAINUI_DBG_MEM_SRAM:
			cpu = cu_avr_get_state();
			return (cpu == NULL) ? 0U : cpu->sram[addr & 0x0FFFU];
		case MAINUI_DBG_MEM_SPIRAM:
			spir = cu_spir_get_state();
			if ((spir == NULL) || (spir->ram == NULL) || (spir->size == 0U)){ return 0U; }
			if (addr >= spir->size){ return 0U; }
			return spir->ram[addr];
		case MAINUI_DBG_MEM_EEPROM:
			cpu = cu_avr_get_state();
			return (cpu == NULL) ? 0U : cpu->eepr[addr & 0x07FFU];
		case MAINUI_DBG_MEM_FLASH:
			cpu = cu_avr_get_state();
			return (cpu == NULL) ? 0U : cpu->crom[addr & 0xFFFFU];
		default:
			return 0U;
	}
}

auint mainui_debug_get_prog_word(auint word_addr)
{
	return mainui_debug_get_prog_word_raw(word_addr);
}

void mainui_debug_set_reg_byte(auint reg, auint value)
{
	cu_state_cpu_t* cpu = cu_avr_get_state();
	if (cpu == NULL){ return; }
	cpu->iors[reg & 0x1FU] = (uint8)(value & 0xFFU);
}

void mainui_debug_set_sram_byte(auint addr, auint value)
{
	cu_state_cpu_t* cpu = cu_avr_get_state();
	if (cpu == NULL){ return; }
	cpu->sram[addr & 0x0FFFU] = (uint8)(value & 0xFFU);
}

void mainui_debug_set_io_byte(auint addr, auint value)
{
	cu_state_cpu_t* cpu = cu_avr_get_state();
	if (cpu == NULL){ return; }
	cpu->iors[addr & 0x00FFU] = (uint8)(value & 0xFFU);
	cu_avr_io_update();
}

void mainui_debug_set_mem_region_byte(auint region, auint addr, auint value)
{
	cu_state_spir_t* spir;
	if ((main_loaded_rom_path[0] == 0) && (main_rom_name[0] == 0)){
		return;
	}
	switch (region){
		case MAINUI_DBG_MEM_SRAM:
			mainui_debug_set_sram_byte(addr, value);
			break;
		case MAINUI_DBG_MEM_SPIRAM:
			spir = cu_spir_get_state();
			if ((spir != NULL) && (spir->ram != NULL) && (addr < spir->size)){
				spir->ram[addr] = (uint8)(value & 0xFFU);
			}
			break;
		case MAINUI_DBG_MEM_EEPROM:
			{
				cu_state_cpu_t* cpu = cu_avr_get_state();
				if (cpu == NULL){ break; }
				cpu->eepr[addr & 0x07FFU] = (uint8)(value & 0xFFU);
				main_peepch = TRUE;
			}
			break;
		default:
			break;
	}
}

boole mainui_debug_get_breakpoint(auint word_addr)
{
	return cu_avr_breakpoint_get(word_addr & 0x7FFFU);
}

void mainui_debug_set_breakpoint(auint word_addr, boole enable)
{
	cu_avr_breakpoint_set(word_addr & 0x7FFFU, enable);
	main_dbg_profile_dirty = TRUE;
	main_system_message(enable ? "BREAKPOINT %04X SET" : "BREAKPOINT %04X CLEARED", (unsigned)(word_addr & 0x7FFFU));
}

void mainui_debug_clear_breakpoints(void)
{
	cu_avr_breakpoints_clear();
	main_dbg_profile_dirty = TRUE;
	main_system_message("ALL BREAKPOINTS CLEARED");
}

boole mainui_debug_next_breakpoint(auint start_word_addr, auint* out_word_addr)
{
	return cu_avr_breakpoint_next(start_word_addr & 0x7FFFU, out_word_addr);
}

boole mainui_debug_get_last_break_hit(auint* out_word_addr)
{
	if (out_word_addr != NULL){ *out_word_addr = main_dbg_break_addr; }
	return main_dbg_break_hit;
}

void mainui_debug_clear_last_break_hit(void)
{
	main_dbg_break_hit = FALSE;
	main_dbg_break_addr = 0U;
}

void mainui_debug_watchpoint_set(auint slot, boole enable, auint region, auint flags, auint start_addr, auint end_addr)
{
	boole prev_enable = FALSE;
	auint prev_region = 0U;
	auint prev_flags = 0U;
	auint prev_start = 0U;
	auint prev_end = 0U;
	boole prev_active;
	boole new_active;

	cu_avr_watchpoint_get(slot, &prev_enable, &prev_region, &prev_flags, &prev_start, &prev_end);
	prev_active = prev_enable && ((prev_flags & (MAINUI_DBG_WATCH_READ | MAINUI_DBG_WATCH_WRITE)) != 0U);
	new_active = enable && ((flags & (MAINUI_DBG_WATCH_READ | MAINUI_DBG_WATCH_WRITE)) != 0U);
	cu_avr_watchpoint_set(slot, enable, region, flags, start_addr, end_addr);
	main_dbg_profile_dirty = TRUE;
	if (main_suppress_watchpoint_system_messages){ return; }
	if (prev_active != new_active){
		if (new_active){
			main_system_message("WATCHPOINT %u SET: %s %s %0*X..%0*X",
					(unsigned)(slot + 1U),
					main_watchpoint_region_name(region),
					main_watchpoint_mode_name(flags),
					(int)main_watchpoint_digits(region), (unsigned)start_addr,
					(int)main_watchpoint_digits(region), (unsigned)end_addr);
		}else{
			main_system_message("WATCHPOINT %u CLEARED", (unsigned)(slot + 1U));
		}
	}else if (new_active && ((prev_region != region) || (prev_flags != flags) || (prev_start != start_addr) || (prev_end != end_addr))){
		main_system_message("WATCHPOINT %u UPDATED: %s %s %0*X..%0*X",
				(unsigned)(slot + 1U),
				main_watchpoint_region_name(region),
				main_watchpoint_mode_name(flags),
				(int)main_watchpoint_digits(region), (unsigned)start_addr,
				(int)main_watchpoint_digits(region), (unsigned)end_addr);
	}
}

boole mainui_debug_watchpoint_get(auint slot, boole* out_enable, auint* out_region, auint* out_flags, auint* out_start_addr, auint* out_end_addr)
{
	return cu_avr_watchpoint_get(slot, out_enable, out_region, out_flags, out_start_addr, out_end_addr);
}

boole mainui_debug_watchpoint_next(auint start_slot, auint* out_slot)
{
	return cu_avr_watchpoint_next(start_slot, out_slot);
}

void mainui_debug_clear_watchpoints(void)
{
	auint slot;
	boole had_any = cu_avr_watchpoint_next(0U, &slot);
	cu_avr_watchpoints_clear();
	main_dbg_profile_dirty = TRUE;
	if ((!main_suppress_watchpoint_system_messages) && had_any){
		main_system_message("ALL WATCHPOINTS CLEARED");
	}
}

boole mainui_debug_get_last_watch_hit(auint* out_slot, auint* out_region, auint* out_flags, auint* out_addr, auint* out_value, auint* out_pc)
{
	return cu_avr_watchpoint_get_last(FALSE, out_slot, out_region, out_flags, out_addr, out_value, out_pc);
}

char const* mainui_debug_get_data_label(auint addr)
{
	char const* label = mainui_debug_data_label(addr);
	if ((label != NULL) && (label[0] != 0)){
		return label;
	}
	if (mainui_debug_data_addr_name(main_dbg_label_temp, sizeof(main_dbg_label_temp), addr)){
		return main_dbg_label_temp;
	}
	return "";
}

boole mainui_debug_find_symbol(char const* name, auint* out_kind, auint* out_addr)
{
	return mainui_debug_symbol_find_name(name, out_kind, out_addr);
}

char const* mainui_debug_get_source_status(void)
{
	return cu_debug_source_status();
}

auint mainui_debug_get_source_file_count(void)
{
	return (auint)cu_debug_source_file_count();
}

auint mainui_debug_get_source_row_count(void)
{
	return (auint)cu_debug_source_row_count();
}

char const* mainui_debug_get_source_file(auint index)
{
	return cu_debug_source_file_path((uint32_t)index);
}

boole mainui_debug_source_lookup(auint word_addr, mainui_debug_source_t* out)
{
	cu_debug_source_location_t loc;
	if (!cu_debug_source_lookup((uint32_t)(word_addr & 0x7FFFU), &loc)){ return FALSE; }
	if (out != NULL){
		out->file_index = (auint)loc.file_index;
		out->line = (auint)loc.line;
		out->column = (auint)loc.column;
		out->word_addr = (auint)loc.word_addr;
		out->end_word_addr = (auint)loc.end_word_addr;
	}
	return TRUE;
}

boole mainui_debug_source_resolve_line(auint file_index, auint line, mainui_debug_source_t* out)
{
	cu_debug_source_location_t loc;
	if (!cu_debug_source_resolve_line((uint32_t)file_index, (uint32_t)line, &loc)){ return FALSE; }
	if (out != NULL){
		out->file_index = (auint)loc.file_index;
		out->line = (auint)loc.line;
		out->column = (auint)loc.column;
		out->word_addr = (auint)loc.word_addr;
		out->end_word_addr = (auint)loc.end_word_addr;
	}
	return TRUE;
}

#else
boole mainui_debug_get_disasm(auint word_addr, char* out, auint out_size, auint* out_words)
{
 (void)word_addr;
 if ((out != NULL) && (out_size > 0U)){ out[0] = 0; }
 if (out_words != NULL){ *out_words = 0U; }
 return FALSE;
}

char const* mainui_debug_get_symbols_file(void)
{
 return "";
}

char const* mainui_debug_get_symbols_status(void)
{
 return "Debugger disabled.";
}

auint mainui_debug_get_symbol_count(void)
{
 return 0U;
}

void mainui_debug_set_symbols_file(char const* path)
{
 (void)path;
}

boole mainui_debug_load_symbols_file(char const* path)
{
 (void)path;
 return FALSE;
}

void mainui_debug_clear_symbols(void)
{
}

boole mainui_debug_is_paused(void)
{
 return main_ispause;
}

void mainui_debug_set_paused(boole paused)
{
 boole was_paused = main_ispause;
 main_ispause = paused;
 if (!paused){
  main_isadvfr = FALSE;
 }
 if (was_paused != main_ispause){
  main_system_message(main_ispause ? "EMULATION PAUSED" : "EMULATION RESUMED");
 }
}

void mainui_debug_step_frame(void)
{
 main_isadvfr = TRUE;
 main_system_message("DEBUGGER STEP FRAME");
}

void mainui_debug_step_instruction(void)
{
}

boole mainui_debug_step_source(auint mode, auint instruction_limit)
{
 (void)mode; (void)instruction_limit;
 return FALSE;
}

boole mainui_debug_step_over(void)
{
 return FALSE;
}

boole mainui_debug_step_out(void)
{
 return FALSE;
}

boole mainui_debug_run_to_word(auint word_addr)
{
 (void)word_addr;
 return FALSE;
}

boole mainui_debug_get_run_target(auint* out_word_addr)
{
 if (out_word_addr != NULL){ *out_word_addr = 0U; }
 return FALSE;
}

char const* mainui_debug_get_run_control_status(void)
{
 return "Debugger disabled.";
}

void mainui_debug_get_cpu(mainui_debug_cpu_t* out)
{
 if (out != NULL){ memset(out, 0, sizeof(*out)); }
}

auint mainui_debug_get_sram_byte(auint addr)
{
 (void)addr;
 return 0U;
}

auint mainui_debug_get_io_byte(auint addr)
{
 (void)addr;
 return 0U;
}

auint mainui_debug_get_mem_region_size(auint region)
{
 cu_state_cpu_t const*  cpu;
 cu_state_spir_t const* spir;
 auint                 i;
 boole                 has_flash = FALSE;
 if ((main_loaded_rom_path[0] == 0) && (main_rom_name[0] == 0)){
  return 0U;
 }
 switch (region){
  case MAINUI_DBG_MEM_SRAM:
   return (cu_avr_get_state() == NULL) ? 0U : 0x1000U;
  case MAINUI_DBG_MEM_SPIRAM:
   spir = cu_spir_get_state();
   return (spir == NULL) ? 0U : spir->size;
  case MAINUI_DBG_MEM_EEPROM:
   return (cu_avr_get_state() == NULL) ? 0U : 0x0800U;
  case MAINUI_DBG_MEM_FLASH:
   cpu = cu_avr_get_state();
   if (cpu == NULL){ return 0U; }
   for (i = 0U; i < 16U; ++i){
    if ((cpu->crom[i] != 0x00U) && (cpu->crom[i] != 0xFFU)){
     has_flash = TRUE;
     break;
    }
   }
   return has_flash ? 0x10000U : 0U;
  default:
   return 0U;
 }
}

auint mainui_debug_get_mem_region_byte(auint region, auint addr)
{
 cu_state_cpu_t const* cpu;
 cu_state_spir_t const* spir;
 if ((main_loaded_rom_path[0] == 0) && (main_rom_name[0] == 0)){
  return 0U;
 }
 switch (region){
  case MAINUI_DBG_MEM_SRAM:
   cpu = cu_avr_get_state();
   return (cpu == NULL) ? 0U : cpu->sram[addr & 0x0FFFU];
  case MAINUI_DBG_MEM_SPIRAM:
   spir = cu_spir_get_state();
   if ((spir == NULL) || (spir->ram == NULL) || (spir->size == 0U) || (addr >= spir->size)){ return 0U; }
   return spir->ram[addr];
  case MAINUI_DBG_MEM_EEPROM:
   cpu = cu_avr_get_state();
   return (cpu == NULL) ? 0U : cpu->eepr[addr & 0x07FFU];
  case MAINUI_DBG_MEM_FLASH:
   cpu = cu_avr_get_state();
   return (cpu == NULL) ? 0U : cpu->crom[addr & 0xFFFFU];
  default:
   return 0U;
 }
}

auint mainui_debug_get_prog_word(auint word_addr)
{
 (void)word_addr;
 return 0U;
}

void mainui_debug_set_reg_byte(auint reg, auint value)
{
 (void)reg;
 (void)value;
}

void mainui_debug_set_sram_byte(auint addr, auint value)
{
 cu_state_cpu_t* cpu = cu_avr_get_state();
 if (cpu == NULL){ return; }
 cpu->sram[addr & 0x0FFFU] = (uint8)(value & 0xFFU);
}

void mainui_debug_set_io_byte(auint addr, auint value)
{
 (void)addr;
 (void)value;
}

void mainui_debug_set_mem_region_byte(auint region, auint addr, auint value)
{
 cu_state_spir_t* spir;
 if ((main_loaded_rom_path[0] == 0) && (main_rom_name[0] == 0)){
  return;
 }
 switch (region){
  case MAINUI_DBG_MEM_SRAM:
   mainui_debug_set_sram_byte(addr, value);
   break;
  case MAINUI_DBG_MEM_SPIRAM:
   spir = cu_spir_get_state();
   if ((spir != NULL) && (spir->ram != NULL) && (addr < spir->size)){
    spir->ram[addr] = (uint8)(value & 0xFFU);
   }
   break;
  case MAINUI_DBG_MEM_EEPROM:
   {
    cu_state_cpu_t* cpu = cu_avr_get_state();
    if (cpu == NULL){ break; }
    cpu->eepr[addr & 0x07FFU] = (uint8)(value & 0xFFU);
    main_peepch = TRUE;
   }
   break;
  default:
   break;
 }
}

boole mainui_debug_get_breakpoint(auint word_addr)
{
 (void)word_addr;
 return FALSE;
}

void mainui_debug_set_breakpoint(auint word_addr, boole enable)
{
 (void)word_addr;
 (void)enable;
}

void mainui_debug_clear_breakpoints(void)
{
}

boole mainui_debug_next_breakpoint(auint start_word_addr, auint* out_word_addr)
{
 (void)start_word_addr;
 if (out_word_addr != NULL){ *out_word_addr = 0U; }
 return FALSE;
}

boole mainui_debug_get_last_break_hit(auint* out_word_addr)
{
 if (out_word_addr != NULL){ *out_word_addr = 0U; }
 return FALSE;
}

void mainui_debug_clear_last_break_hit(void)
{
}

void mainui_debug_watchpoint_set(auint slot, boole enable, auint region, auint flags, auint start_addr, auint end_addr)
{
 (void)slot; (void)enable; (void)region; (void)flags; (void)start_addr; (void)end_addr;
}

boole mainui_debug_watchpoint_get(auint slot, boole* out_enable, auint* out_region, auint* out_flags, auint* out_start_addr, auint* out_end_addr)
{
 (void)slot;
 if (out_enable != NULL){ *out_enable = FALSE; }
 if (out_region != NULL){ *out_region = 0U; }
 if (out_flags != NULL){ *out_flags = 0U; }
 if (out_start_addr != NULL){ *out_start_addr = 0U; }
 if (out_end_addr != NULL){ *out_end_addr = 0U; }
 return FALSE;
}

boole mainui_debug_watchpoint_next(auint start_slot, auint* out_slot)
{
 (void)start_slot;
 if (out_slot != NULL){ *out_slot = 0U; }
 return FALSE;
}

void mainui_debug_clear_watchpoints(void)
{
}

boole mainui_debug_get_last_watch_hit(auint* out_slot, auint* out_region, auint* out_flags, auint* out_addr, auint* out_value, auint* out_pc)
{
 if (out_slot != NULL){ *out_slot = 0U; }
 if (out_region != NULL){ *out_region = 0U; }
 if (out_flags != NULL){ *out_flags = 0U; }
 if (out_addr != NULL){ *out_addr = 0U; }
 if (out_value != NULL){ *out_value = 0U; }
 if (out_pc != NULL){ *out_pc = 0U; }
 return FALSE;
}

char const* mainui_debug_get_data_label(auint addr)
{
 (void)addr;
 return "";
}

boole mainui_debug_find_symbol(char const* name, auint* out_kind, auint* out_addr)
{
 (void)name;
 if (out_kind != NULL){ *out_kind = 0U; }
 if (out_addr != NULL){ *out_addr = 0U; }
 return FALSE;
}

char const* mainui_debug_get_source_status(void)
{
 return "Debugger disabled.";
}

auint mainui_debug_get_source_file_count(void)
{
 return 0U;
}

auint mainui_debug_get_source_row_count(void)
{
 return 0U;
}

char const* mainui_debug_get_source_file(auint index)
{
 (void)index;
 return NULL;
}

boole mainui_debug_source_lookup(auint word_addr, mainui_debug_source_t* out)
{
 (void)word_addr; (void)out; return FALSE;
}

boole mainui_debug_source_resolve_line(auint file_index, auint line, mainui_debug_source_t* out)
{
 (void)file_index; (void)line; (void)out; return FALSE;
}

char const* mainui_debug_get_profile_dir(void)
{
 return "";
}

char const* mainui_debug_get_profile_status(void)
{
 return "Debugger disabled.";
}

void mainui_debug_profile_mark_dirty(void)
{
}

boole mainui_debug_profile_save_now(void)
{
 return FALSE;
}

boole mainui_debug_profile_reload(void)
{
 return FALSE;
}
#endif

auint mainui_get_cheat_count(void)
{
	return cheats_get_count();
}

boole mainui_get_cheat_entry(auint idx, cheat_entry_t* out)
{
	return cheats_get_entry(idx, out);
}

char const* mainui_get_cheat_path(void)
{
	return cheats_get_current_path();
}

boole mainui_get_cheat_dirty(void)
{
	return cheats_is_dirty();
}

boole mainui_get_cheats_enabled(void)
{
	if (main_netplay_cheats_blocked()){
		return FALSE;
	}
	return cheats_get_master_enabled();
}

boole mainui_get_cheats_autoloadsave(void)
{
	return cheats_get_autoloadsave();
}

boole mainui_add_cheat_entry(auint* out_idx)
{
	return cheats_add_entry(out_idx);
}

boole mainui_set_cheat_entry(auint idx, cheat_entry_t const* in)
{
	cheat_entry_t prev;
	cheat_entry_t cur;
	boole         had_prev = FALSE;
	boole         ok;
	char          title[CHEAT_DESC_MAX + 16U];

	if ((in != NULL) && cheats_get_entry(idx, &prev) && prev.used){
		had_prev = TRUE;
	}
	ok = cheats_set_entry(idx, in);
	if ((!ok) || (in == NULL)){ return ok; }
	if (!cheats_get_entry(idx, &cur)){ return ok; }
	if (!cur.used){ return ok; }
	if ((!had_prev) || (!main_cheat_entry_equal(&prev, &cur))){
		main_system_message("CHEAT %u %s: %s",
				(unsigned)(idx + 1U),
				had_prev ? "UPDATED" : "ADDED",
				main_cheat_entry_title(&cur, title, sizeof(title)));
	}
	return ok;
}

void mainui_remove_cheat_entry(auint idx)
{
	cheat_entry_t prev;
	char          title[CHEAT_DESC_MAX + 16U];
	boole         had_prev = cheats_get_entry(idx, &prev) && prev.used;
	cheats_remove_entry(idx);
	if (had_prev){
		main_system_message("CHEAT %u REMOVED: %s",
				(unsigned)(idx + 1U),
				main_cheat_entry_title(&prev, title, sizeof(title)));
	}
}

void mainui_clear_cheats(void)
{
	cheats_clear_all();
	main_system_message("ALL CHEATS CLEARED");
}

void mainui_cheats_save_now(void)
{
	if (cheats_save_file(NULL)){ main_system_message("CHEATS SAVED"); }
	else{ main_system_error("CHEATS SAVE FAILED"); }
}

void mainui_cheats_reload_now(void)
{
	if (cheats_load_file(cheats_get_current_path())){ main_system_message("CHEATS RELOADED"); }
	else{ main_system_error("CHEATS RELOAD FAILED"); }
}

void mainui_set_cheats_enabled(boole enable)
{
	boole prev = cheats_get_master_enabled();
	cheats_set_master_enabled(enable);
	main_cfg.cheats_enabled = enable ? TRUE : FALSE;
	main_cfg_mark_dirty();
	if (prev != (enable ? TRUE : FALSE)){
		main_system_message(enable ? "CHEATS ENABLED" : "CHEATS DISABLED");
	}
}

void mainui_set_cheats_autoloadsave(boole enable)
{
	boole prev = cheats_get_autoloadsave();
	cheats_set_autoloadsave(enable);
	main_cfg.cheats_autoloadsave = enable ? TRUE : FALSE;
	main_cfg_mark_dirty();
	if (prev != (enable ? TRUE : FALSE)){
		main_system_message(enable ? "CHEAT AUTOLOAD/SAVE ENABLED" : "CHEAT AUTOLOAD/SAVE DISABLED");
	}
}

static void main_build_cheatfile_path(char const* game)
{
	char raw[128];
	char name[128];
	char const* base;
	char* dot;
	auint i;
	if ((game == NULL) || (game[0] == 0)){
		game = main_rom_name[0] ? main_rom_name : "default";
	}
	base = strrchr(game, '/');
	if (base != NULL){ base++; }
	else{
		base = strrchr(game, '\\');
		if (base != NULL){ base++; }
		else{ base = game; }
	}
	strncpy(raw, base, sizeof(raw) - 1U);
	raw[sizeof(raw) - 1U] = 0;
	dot = strrchr(raw, '.');
	if (dot != NULL){ *dot = 0; }
	if (raw[0] == 0){ strncpy(raw, "default", sizeof(raw) - 1U); raw[sizeof(raw) - 1U] = 0; }
	for (i = 0U; raw[i] != 0; i++){
		unsigned char c = (unsigned char)raw[i];
		if (isalnum(c) || (c == '_') || (c == '-')){ name[i] = (char)c; }
		else{ name[i] = '_'; }
	}
	name[i] = 0;
	(void)main_mkdirs("cheats");
	snprintf(main_cheatfile, sizeof(main_cheatfile), "cheats/cheats_%s.cfg", name[0] ? name : "default");
	cheats_set_current_path(main_cheatfile);
}

static boole main_try_load_cheats(void)
{
	char legacy[CHEAT_PATH_MAX];
	char const* leaf;
	if (cheats_load_file(main_cheatfile)){
		cheats_set_current_path(main_cheatfile);
		return TRUE;
	}
	leaf = strrchr(main_cheatfile, '/');
	if (leaf == NULL){ leaf = main_cheatfile; }
	else{ leaf++; }
	main_copy_str(legacy, sizeof(legacy), leaf);
	if (cheats_load_file(legacy)){
		cheats_set_current_path(main_cheatfile);
		return TRUE;
	}
	cheats_set_current_path(main_cheatfile);
	return FALSE;
}

static auint main_resolve_spiram_banks(boole is_uze, auint hint_banks)
{
	switch (main_cfg.spiram_pages_mode){
		case 1U: return 0U;
		case 2U: return 1U;
		case 3U: return 2U;
		case 4U: return 4U;
		case 5U: return 8U;
		case 6U: return 16U;
		case 7U: return 32U;
		case 8U: return 64U;
		case 9U: return 128U;
		default: break;
	}
	if (is_uze){
		if (hint_banks == 0U){ return 2U; }
		return hint_banks;
	}
	return main_hex_spiram_set ? main_hex_spiram : 2U;
}

static void main_apply_spiram_policy(boole is_uze, auint hint_banks)
{
	cu_spir_set_size(main_resolve_spiram_banks(is_uze, hint_banks));
}

static void main_hex_hint(auint command, auint value)
{
 if (command == 0xFFU){
  main_hex_video = 0U;
  main_hex_spiram_set = FALSE;
  main_hex_spiram = 0U;
  main_hex_esp8266 = FALSE;
  main_hex_esp8266_ap = FALSE;
  main_hex_uzelink = FALSE;
  main_hex_sd_timing = 0U;
  main_sd_apply_policy();
  main_interlace_apply_policy();
  main_apply_spiram_policy(main_rom_is_uze, main_rom_head.spiram_banks);
  main_apply_rom_peripheral_policy(main_rom_is_uze, main_rom_is_uze ? &main_rom_head : NULL);
  return;
 }
 /* Match results come from UZE games too. */
 if (command == 0x87U){ main_res_hint(value); return; }
 if (main_rom_is_uze) return;
 if (command > 0U && command <= 7U){
  main_hex_video = (main_hex_video & ~command) | (value & command);
  main_interlace_apply_policy();
 }else if (command == 0x81U && value <= 1U){
  main_hex_esp8266 = value != 0U;
  main_apply_rom_peripheral_policy(FALSE, NULL);
 }else if (command == 0x83U && value <= CU_SPISD_PRESET_FAST){
  main_hex_sd_timing = value;
  main_sd_apply_policy();
 }else if (command == 0x84U && value <= 1U){
  main_hex_uzelink = value != 0U;
  main_apply_rom_peripheral_policy(FALSE, NULL);
 }else if (command == 0x85U && value <= 1U){
  main_hex_esp8266_ap = value != 0U;
  main_apply_rom_peripheral_policy(FALSE, NULL);
 }else if (command == 0x80U && value <= 128U && (value & (value - 1U)) == 0U){
  main_hex_spiram = value;
  main_hex_spiram_set = TRUE;
  if (main_cfg.spiram_pages_mode == 0U){
   cu_spir_reset(cu_avr_getcycle());
   main_apply_spiram_policy(FALSE, 0U);
  }
 }
}

static void main_apply_rom_peripheral_policy(boole is_uze, cu_ufile_header_t const* ufhead)
{
    auint route = CU_ESP_SERIAL_DISCONNECTED;
    boole esp_default = FALSE;
    boole link_default = FALSE;
    boole ap_default = FALSE;
    boole mouse_hint = FALSE;
    boole mouse_default = FALSE;
    boole mic_hint = FALSE;
    boole mic_default = FALSE;
    if(is_uze && ufhead != NULL){
        ap_default = (ufhead->pdefault & PERIPHERAL_ESP8266_AP) != 0U;
        esp_default = (ufhead->pdefault & PERIPHERAL_ESP8266) != 0U || ap_default;
        link_default = (ufhead->uart & UART_UZELINK_DEFAULT) != 0U;
        mouse_default = (ufhead->pdefault & PERIPHERAL_MOUSE) != 0U;
        mouse_hint = mouse_default || ((ufhead->psupport & PERIPHERAL_MOUSE) != 0U);
        mic_default = (ufhead->pdefault & PERIPHERAL_MIC) != 0U;
        mic_hint = mic_default || ((ufhead->psupport & PERIPHERAL_MIC) != 0U);
    }else if(!is_uze){
        ap_default = main_hex_esp8266_ap;
        esp_default = main_hex_esp8266 || ap_default;
        link_default = main_hex_uzelink;
        if (strcmp(main_rom_name, "Built-in Bootloader") == 0 &&
            main_active_bootloader_version() == CU_BOOTLOADER_VERSION_V6){
            if (!esp_default && !link_default){ esp_default = TRUE; }
            mouse_hint = TRUE;
        }
    }
    cu_mouse_set_rom_hint(mouse_hint);
    if (mouse_default){
        main_rom_mouse_auto = TRUE;
        if (!main_rom_mouse_user_override){
            cu_mouse_set_enabled(1U);
            if (cu_mouse_get_scale() == 0U){ cu_mouse_set_scale(1U); }
        }
    }else if (main_rom_mouse_auto){
        main_rom_mouse_auto = FALSE;
        cu_mouse_set_enabled(main_cfg.mouse_enable ? 1U : 0U);
        cu_mouse_set_scale((uint8)main_cfg.mouse_scale);
    }
    /* Conflicting defaults resolve to disconnected, regardless of hint order. */
    if(esp_default && !link_default) route = CU_ESP_SERIAL_ESP_MODULE;
    if(link_default && !esp_default) route = CU_ESP_SERIAL_TCP_SERIAL;
    cu_esp_set_serial_hint(route);

	boole enable = FALSE;
	switch (mainui_get_esp_softap_mode()){
		case MAINUI_ESP_SOFTAP_MODE_ENABLE:
			enable = TRUE;
			break;
		case MAINUI_ESP_SOFTAP_MODE_DISABLE:
			enable = FALSE;
			break;
		default:
			enable = ap_default;
			break;
	}
	cu_esp_set_softap_enabled(enable);
	main_rom_mic_default = mic_default;
	main_rom_mic_hint = mic_hint;
	main_mic_apply_policy();
}

static void main_apply_loaded_uzerom(cu_ufile_header_t const* ufhead)
{
	textgui_struct_t* tgui;
	cu_state_cpu_t*   ecpu;
	auint             np_player;
	auint             np_max;
	uint32            np_rom;
	uint32            np_build;
	uint32            np_features;

	if (ufhead == NULL){
		return;
	}

	main_rom_head = *ufhead;
	main_rom_is_uze = TRUE;
	main_rom_mouse_user_override = FALSE;
	main_sd_apply_policy();
	main_interlace_apply_policy();
	strncpy(main_rom_name, (char const*)(&(ufhead->name[0])), sizeof(main_rom_name) - 1U);
	main_rom_name[sizeof(main_rom_name) - 1U] = 0;
	if (main_rom_head.spiram_banks == 0U){
		main_rom_head.spiram_banks = 2U;
	}
	main_apply_spiram_policy(TRUE, main_rom_head.spiram_banks);
	cu_spir_reset(0U);
	guicore_seticon_uze(&(main_rom_head.icon[0]));
	guicore_set_jamma(main_rom_head.jamma);

	ecpu = cu_avr_get_state();
	cu_avr_autofuse(main_resident_bootloader_boot_priority(&(ecpu->crom[0])));
	main_avr_reset();
	main_netplay_runtime_reset();
	main_t5_cc = cu_avr_getcycle();
	audio_reset();
	textgui_reset();
	tgui = textgui_getelementptr();
	strncpy((char*)(&(tgui->game[0])), (char const*)(&(main_rom_head.name[0])), TEXTGUI_STR_MAX);
	strncpy((char*)(&(tgui->auth[0])), (char const*)(&(main_rom_head.author[0])), TEXTGUI_STR_MAX);
	main_peepch = FALSE;
	main_promch = FALSE;
	ecpu = cu_avr_get_state();
	ecpu->wd_seed = rand();

	netplay_get_local_identity(&np_rom, &np_build, &np_features, &np_player, &np_max);
	if (np_features == 0U){ np_features = (uint32)NETPLAY_FEATURES_DEFAULT; }
	netplay_set_local_identity(main_rom_head.crc32, netplay_build_id(), np_features, np_player, np_max);
	main_serial_profile_load();
	main_mic_reset_for_rom();
	main_apply_rom_peripheral_policy(TRUE, ufhead);
}

boole main_get_loaded_rom_info(uint32 *crc32, uint32 *size, char *name, auint name_cap, boole *sendable)
{
	if (crc32 != NULL){
		*crc32 = main_rom_is_uze ? main_rom_head.crc32 : 0U;
	}
	if (size != NULL){
		*size = main_rom_is_uze ? (uint32)(512U + main_rom_head.pmemsize) : 0U;
	}
	if (sendable != NULL){
		*sendable = main_rom_is_uze;
	}
	if ((name != NULL) && (name_cap != 0U)){
		if (main_rom_is_uze){
			strncpy(name, main_rom_name, name_cap - 1U);
			name[name_cap - 1U] = 0;
		}else{
			name[0] = 0;
		}
	}
	return main_rom_is_uze;
}

boole main_get_loaded_rom_image(uint8 **data_out, uint32 *size_out, uint32 *crc32_out, char *name, auint name_cap)
{
	cu_state_cpu_t* ecpu;
	uint8*          buf;
	auint           size;

	if ((data_out == NULL) || (!main_rom_is_uze)){
		return FALSE;
	}
	ecpu = cu_avr_get_state();
	size = 512U + main_rom_head.pmemsize;
	buf = (uint8*)malloc(size);
	if (buf == NULL){
		return FALSE;
	}
	if (cu_ufile_build_image(buf, size, &(ecpu->crom[0]), &main_rom_head) == 0U){
		free(buf);
		return FALSE;
	}
	*data_out = buf;
	if (size_out != NULL){
		*size_out = (uint32)size;
	}
	if (crc32_out != NULL){
		*crc32_out = main_rom_head.crc32;
	}
	if ((name != NULL) && (name_cap != 0U)){
		strncpy(name, main_rom_name, name_cap - 1U);
		name[name_cap - 1U] = 0;
	}
	return TRUE;
}

boole main_load_rom_from_memory(uint8 const *data, uint32 size, char const *name)
{
#ifdef ENABLE_DEBUGGER
 logical_test_reset();
#endif
	cu_state_cpu_t*   ecpu;
#ifdef ENABLE_DEBUGGER
	if (main_dbg_profile_dirty && main_dbg_profile_loaded){ (void)mainui_debug_profile_save_current(); }
#endif
	cu_ufile_header_t ufhead;

	if (data == NULL){
		return FALSE;
	}
	ecpu = cu_avr_get_state();
	memset(&(ecpu->crom[0]), 0xFF, sizeof(ecpu->crom));
	if (main_cfg.resident_bootloader_enable){
		main_seed_builtin_bootloader(&(ecpu->crom[0]));
		(void)main_try_external_bootloader_override(&(ecpu->crom[0]));
	}
	memset(&ufhead, 0, sizeof(ufhead));
	if (!cu_ufile_load_buf(data, (auint)size, &(ecpu->crom[0]), &ufhead)){
		return FALSE;
	}
	main_apply_loaded_uzerom(&ufhead);
	main_loaded_rom_path[0] = 0;
	main_frame_counter = 0U;
	api_server_notify_rom_loaded();
	(void)mainui_input_profile_load_current();
#ifdef ENABLE_DEBUGGER
	main_dbg_profile_loaded = FALSE;
	main_dbg_profile_dir[0] = 0;
	mainui_debug_profile_status_set("Debugger profile pending.");
#endif
	print_message("Netplay ROM sync loaded %s from memory.\n", (name != NULL) ? name : main_rom_name);
	main_system_alert("ROM SYNC LOADED: %s", (name != NULL) ? name : main_rom_name);
	return TRUE;
}

static char const* main_path_basename(char const* path)
{
	char const* base;
	char const* p;
	if ((path == NULL) || (path[0] == 0)){ return ""; }
	base = path;
	for (p = path; *p != 0; ++p){
		if ((*p == '/') || (*p == '\\')){ base = p + 1; }
	}
	return base;
}

static void main_system_message_v(char const* fmt, va_list ap)
{
	char buf[128];

	vsnprintf(buf, sizeof(buf), fmt, ap);
	textgui_log_add(&(buf[0]));
}

static void main_system_error(char const* fmt, ...)
{
 char buf[256];
 va_list ap;
 va_start(ap, fmt);
 vsnprintf(buf, sizeof(buf), fmt, ap);
 va_end(ap);
 cu_error("%s\n", buf);
}

static void main_system_message(char const* fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	main_system_message_v(fmt, ap);
	va_end(ap);
}

static void main_system_alert(char const* fmt, ...)
{
	char buf[128];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	textgui_log_add_alert(buf);
}

void mainui_system_message(char const* fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	main_system_message_v(fmt, ap);
	va_end(ap);
}

boole mainui_open_web_tool(char const* section)
{
	char url[256];
	if ((section == NULL) || (section[0] == 0)){ section = ""; }
	snprintf(url, sizeof(url), "http://127.0.0.1:%u/%s", (unsigned)web_server_get_port(), section);
	return mainui_open_url(url);
}

/* Opens a fixed http(s) address (never text from a game or the network) in the browser. */
boole mainui_open_url(char const* url)
{
	char cmd[384];
	int rc;
	if ((url == NULL) || (strncmp(url, "http://", 7) && strncmp(url, "https://", 8)) || strchr(url, '"')){ return FALSE; }
#if SDL_VERSION_ATLEAST(2,0,14)
	if (SDL_OpenURL(url) == 0){
		main_system_message("WEB: %s", url);
		return TRUE;
	}
#endif
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	snprintf(cmd, sizeof(cmd), "start \"\" \"%s\"", url);
#elif defined(__APPLE__)
	snprintf(cmd, sizeof(cmd), "open \"%s\" >/dev/null 2>&1 &", url);
#else
	snprintf(cmd, sizeof(cmd), "xdg-open \"%s\" >/dev/null 2>&1 &", url);
#endif
	rc = system(cmd);
	if (rc == 0){
		main_system_message("WEB: %s", url);
		return TRUE;
	}
	main_system_error("WEB OPEN FAILED: %s", url);
	return FALSE;
}

static boole main_cheat_entry_equal(cheat_entry_t const* a, cheat_entry_t const* b)
{
	if ((a == NULL) || (b == NULL)){ return FALSE; }
	if (a->used != b->used){ return FALSE; }
	if (a->enabled != b->enabled){ return FALSE; }
	if (a->compare_used != b->compare_used){ return FALSE; }
	if (a->signed_value != b->signed_value){ return FALSE; }
	if (a->width_bytes != b->width_bytes){ return FALSE; }
	if (a->addr != b->addr){ return FALSE; }
	if (a->value != b->value){ return FALSE; }
	if (a->compare != b->compare){ return FALSE; }
	return (strcmp(a->desc, b->desc) == 0);
}

static char const* main_cheat_entry_title(cheat_entry_t const* ent, char* buf, auint size)
{
	if (buf == NULL){ return ""; }
	buf[0] = 0;
	if (ent == NULL){ return buf; }
	if (ent->desc[0] != 0){
		main_copy_str(buf, size, ent->desc);
	}else{
		snprintf(buf, size, "SRAM $%03X", (unsigned)(ent->addr & 0x0FFFU));
	}
	return buf;
}

static char const* main_watchpoint_region_name(auint region)
{
	return (region == MAINUI_DBG_WATCH_REGION_IO) ? "I/O" : "SRAM";
}

static char const* main_watchpoint_mode_name(auint flags)
{
	if ((flags & MAINUI_DBG_WATCH_READ) && (flags & MAINUI_DBG_WATCH_WRITE)){ return "RW"; }
	if ((flags & MAINUI_DBG_WATCH_READ) != 0U){ return "R"; }
	if ((flags & MAINUI_DBG_WATCH_WRITE) != 0U){ return "W"; }
	return "-";
}

static auint main_watchpoint_digits(auint region)
{
	return (region == MAINUI_DBG_WATCH_REGION_IO) ? 2U : 3U;
}

static void main_copy_str(char* dst, auint cap, char const* src)
{
	if ((dst == NULL) || (cap == 0U)){ return; }
	if (src == NULL){ src = ""; }
	strncpy(dst, src, cap - 1U);
	dst[cap - 1U] = 0;
}

static void main_join_path(char* dst, auint cap, char const* a, char const* b)
{
	if ((dst == NULL) || (cap == 0U)){ return; }
	if ((a == NULL) || (a[0] == 0)){
		main_copy_str(dst, cap, (b == NULL) ? "" : b);
		return;
	}
	if ((b == NULL) || (b[0] == 0)){
		main_copy_str(dst, cap, a);
		return;
	}
	if ((a[strlen(a) - 1U] == '/') || (a[strlen(a) - 1U] == '\\')){
		snprintf(dst, cap, "%s%s", a, b);
	}else{
		snprintf(dst, cap, "%s/%s", a, b);
	}
	dst[cap - 1U] = 0;
}

static boole main_mkdirs(char const* path)
{
	char tmp[1024];
	auint i;
	auint len;
	int rc;
	if ((path == NULL) || (path[0] == 0)){ return FALSE; }
	main_copy_str(tmp, sizeof(tmp), path);
	len = (auint)strlen(tmp);
	if ((len > 0U) && ((tmp[len - 1U] == '/') || (tmp[len - 1U] == '\\'))){
		tmp[len - 1U] = 0;
	}
	for (i = 1U; tmp[i] != 0; i++){
		if ((tmp[i] == '/') || (tmp[i] == '\\')){
			char hold = tmp[i];
			tmp[i] = 0;
			rc = MAIN_MKDIR(tmp);
			if ((rc != 0) && (errno != EEXIST)){
				tmp[i] = hold;
				return FALSE;
			}
			tmp[i] = hold;
		}
	}
	rc = MAIN_MKDIR(tmp);
	if ((rc != 0) && (errno != EEXIST)){ return FALSE; }
	return TRUE;
}

/* Remember where the ROM picker was. The ROM library (rom_path) is also where
** downloads go, so loading a game must not move it. */
static void main_cfg_set_rom_browse_from_file(char const* path)
{
	char* dir = main_cfg.rom_browse_path;
	size_t i;
	if (path == NULL){ return; }
	i = strlen(path);
	while ((i != 0U) && (path[i - 1U] != '/') && (path[i - 1U] != '\\')){ i--; }
	if (i >= APPCFG_PATH_MAX){ return; }
	if (i == 0U){ strcpy(dir, "."); return; }
	memcpy(dir, path, i);
	dir[i] = 0;
	/* Drop the separator, except in "/" and "C:\" */
	if ((i > 1U) && (dir[i - 2U] != ':')){ dir[i - 1U] = 0; }
}

static boole main_boot_image_has_game_or_boot(uint8 const* crom, boole* hasgame, boole* hasboot)
{
	boole hg = FALSE;
	boole hb = FALSE;
	if (crom == NULL){
		if (hasgame != NULL){ *hasgame = FALSE; }
		if (hasboot != NULL){ *hasboot = FALSE; }
		return FALSE;
	}
	hg = !(((crom[0U] == 0x00U) && (crom[1U] == 0x00U)) ||
	       ((crom[0U] == 0xFFU) && (crom[1U] == 0xFFU)));
	hb = !(((crom[(0x7800U * 2U) + 0U] == 0x00U) && (crom[(0x7800U * 2U) + 1U] == 0x00U)) ||
	       ((crom[(0x7800U * 2U) + 0U] == 0xFFU) && (crom[(0x7800U * 2U) + 1U] == 0xFFU)));
	if (hasgame != NULL){ *hasgame = hg; }
	if (hasboot != NULL){ *hasboot = hb; }
	return (hg || hb);
}

static boole main_boot_section_has_data(uint8 const* crom)
{
	auint i;
	if (crom == NULL){ return FALSE; }
	for (i = 0U; i < CU_BUILTIN_BOOTLOADER_SIZE; i++){
		if (crom[CU_BUILTIN_BOOTLOADER_ORIGIN + i] != 0xFFU){ return TRUE; }
	}
	return FALSE;
}

static uint8 const* main_builtin_bootloader_image(void)
{
#ifdef CU_BUILTIN_BOOTLOADER_V5_CRC32
	if (main_active_bootloader_version() == CU_BOOTLOADER_VERSION_V5){
		return &(cu_builtin_bootloader_v5[0]);
	}
	return &(cu_builtin_bootloader_v6[0]);
#else
	return &(cu_builtin_bootloader[0]);
#endif
}

static void main_seed_builtin_bootloader(uint8* crom)
{
	if (crom == NULL){ return; }
	memcpy(&(crom[CU_BUILTIN_BOOTLOADER_ORIGIN]), main_builtin_bootloader_image(), CU_BUILTIN_BOOTLOADER_SIZE);
}

/*
** Attempts to load the configured resident-bootloader file as an override.
** Missing files are intentionally silent: the compiled-in Bootloader v6/v5
** image is the normal source. A present but invalid image is reported and
** ignored. Only the AVR boot section is copied, so an override can never seed
** or replace application flash as a side effect.
*/
static boole main_try_external_bootloader_override(uint8* crom)
{
	char              tstr[128];
	uint8             probe[65536];
	cu_ufile_header_t ufhead;
	boole             ok;

	if ((crom == NULL) || (main_cfg.resident_bootloader_file[0] == 0)){ return FALSE; }
	filesys_setpath(main_cfg.resident_bootloader_file, &(tstr[0]), 100U);

	/* Probe existence without making a missing optional override noisy. */
	if (!filesys_open(FILESYS_CH_EMU, &(tstr[0]))){ return FALSE; }
	filesys_flush(FILESYS_CH_EMU);

	memset(&(probe[0]), 0xFF, sizeof(probe));
	memset(&ufhead, 0, sizeof(ufhead));
	ok = cu_hfile_load(&(tstr[0]), &(probe[0]));
	if (!ok){
		memset(&(probe[0]), 0xFF, sizeof(probe));
		ok = cu_ufile_load(&(tstr[0]), &(probe[0]), &ufhead);
	}
	if ((!ok) || (!main_boot_section_has_data(&(probe[0])))){
		print_message("Resident bootloader override invalid; using built-in image: %s\n", main_cfg.resident_bootloader_file);
		return FALSE;
	}

#ifdef CU_BUILTIN_BOOTLOADER_V5_CRC32
	/* Do not let the repo/legacy default Bootloader.hex (stock v5) silently
	** clobber the built-in Bootloader 6 selection. A customized Bootloader.hex
	** or any explicitly named override file still takes precedence. */
	if (main_active_bootloader_version() == CU_BOOTLOADER_VERSION_V6 &&
	    SDL_strcasecmp(main_cfg.resident_bootloader_file, "Bootloader.hex") == 0 &&
	    memcmp(&(probe[CU_BUILTIN_BOOTLOADER_ORIGIN]), &(cu_builtin_bootloader_v5[0]), CU_BUILTIN_BOOTLOADER_SIZE) == 0){
		return FALSE;
	}
#endif

	memcpy(&(crom[CU_BUILTIN_BOOTLOADER_ORIGIN]),
	       &(probe[CU_BUILTIN_BOOTLOADER_ORIGIN]),
	       CU_BUILTIN_BOOTLOADER_SIZE);
	print_message("Resident bootloader override loaded: %s\n", main_cfg.resident_bootloader_file);
	return TRUE;
}

static boole main_load_resident_bootloader_image(uint8* crom)
{
	if ((crom == NULL) || (!main_cfg.resident_bootloader_enable)){ return FALSE; }
	main_seed_builtin_bootloader(crom);
	(void)main_try_external_bootloader_override(crom);
	return TRUE;
}

static boole main_resident_bootloader_boot_priority(uint8 const* crom)
{
	boole hasgame;
	boole hasboot;
	if (!main_cfg.resident_bootloader_enable){ return FALSE; }
	(void)main_boot_image_has_game_or_boot(crom, &hasgame, &hasboot);
	(void)hasgame;
	return hasboot;
}

static boole main_seed_code_rom_image(uint8* crom, boole allow_romdump_fallback)
{
	if (crom == NULL){ return FALSE; }
	memset(crom, 0, 65536U);
	if (main_load_resident_bootloader_image(crom)){
		return TRUE;
	}
	if (allow_romdump_fallback){
		return romdump_load(crom);
	}
	return FALSE;
}

/* UZE installs an application beside the resident bootloader. HEX models
** ISP chip erase/programming: only bytes supplied by the file survive, and
** application images start at address zero even if they occupy boot flash.
** Stage both formats so a failed load cannot damage the current image. */
static boole main_load_code_rom_file(char const* path, uint8* crom,
                                    cu_ufile_header_t* head, boole* uzefile,
                                    boole* bootpri)
{
	uint8 image[65536];
	uint8 magic[6];
	char fname[128];
	asint magic_len;
	boole hasgame, hasboot;
	*uzefile = FALSE;
	*bootpri = FALSE;
	memset(head, 0, sizeof(*head));
	filesys_setpath(path, fname, sizeof(fname));
	if (!filesys_open(FILESYS_CH_EMU, fname)){ return FALSE; }
	magic_len = filesys_read(FILESYS_CH_EMU, magic, sizeof(magic));
	filesys_flush(FILESYS_CH_EMU);
	if ((magic_len == sizeof(magic)) && !memcmp(magic, "UZEBOX", sizeof(magic))){
		(void)main_seed_code_rom_image(image, TRUE);
		/* Optional bootloader overrides temporarily select their own directory. */
		filesys_setpath(path, fname, sizeof(fname));
		if (!cu_ufile_load(fname, image, head)){ return FALSE; }
		*uzefile = TRUE;
		*bootpri = main_resident_bootloader_boot_priority(image);
	}else{
		memset(image, 0xFF, sizeof(image));
		memset(head, 0, sizeof(*head));
		if (!cu_hfile_load(fname, image)){ return FALSE; }
		(void)main_boot_image_has_game_or_boot(image, &hasgame, &hasboot);
		*bootpri = (boole)(hasboot && !hasgame);
	}
	memcpy(crom, image, sizeof(image));
	return TRUE;
}


#ifdef TARGET_EMSCRIPTEN
#include "browser_profiles.inc"
#endif

static boole main_load_rom_file_internal(char const* path)
{
#ifdef ENABLE_DEBUGGER
 logical_test_reset();
#endif
	cu_state_cpu_t*   ecpu;
	cu_ufile_header_t ufhead;
	uint8             new_crom[65536];
	uint8             new_eepr[2048];
	char              tstr[128];
	char              game_name[64];
	boole             uzefile;
	boole             bootpri;
	uint32            np_rom;
	uint32            np_build;
	uint32            np_features;
	auint             np_player;
	auint             np_max;
	if ((path == NULL) || (path[0] == 0)){ return FALSE; }
#ifdef ENABLE_ICAP
 if (capture_is_active()){ mainui_set_input_capture_active(FALSE); }
#endif
	if (!main_rpl_loading){ main_rpl_stop("REPLAY STOPPED: ANOTHER GAME WAS LOADED"); }
if (main_input_profile_dirty){ (void)mainui_input_profile_save_current(); }
#ifdef ENABLE_DEBUGGER
	if (main_dbg_profile_dirty && main_dbg_profile_loaded){ (void)mainui_debug_profile_save_current(); }
#endif
	ecpu = cu_avr_get_state();
	if ((main_promch) || (cu_avr_crom_ischanged(TRUE))){ if (!main_input_private_storage){ romdump_save(&(ecpu->crom[0])); } }
	if ((main_peepch) || (cu_avr_eeprom_ischanged(TRUE))){ if (!main_input_private_storage){ eepdump_save(&(ecpu->eepr[0])); } }
	if (cheats_is_dirty() && cheats_get_autoloadsave()){ cheats_save_file(NULL); }
	main_promch = FALSE;
	main_peepch = FALSE;
	memset(&ufhead, 0, sizeof(ufhead));
	filesys_setpath(path, &(tstr[0]), 100U);
	if (!main_load_code_rom_file(path, new_crom, &ufhead, &uzefile, &bootpri)){
		print_error("Failed to load ROM: %s\n", path);
		main_system_error("ROM LOAD FAILED: %s", main_path_basename(path));
		if (main_loaded_rom_path[0] != 0){ filesys_setpath(main_loaded_rom_path, NULL, 0U); }
		return FALSE;
	}
#ifdef TARGET_EMSCRIPTEN
 if (!main_web_select_rom_profile(new_crom, sizeof(new_crom))){
  main_system_error("ROM CONFIG LOAD FAILED");
  if (main_loaded_rom_path[0]){ filesys_setpath(main_loaded_rom_path, NULL, 0U); }
  return FALSE;
 }
#endif
	eepdump_load(&(new_eepr[0]));
	cu_sdb_setgame(path); /* The card follows the game to its directory */
	cu_gdbmon_setgame(path);
	snprintf(&(main_caption[0]), sizeof(main_caption), "%s - %s", main_title, main_path_basename(path));
	memcpy(&(ecpu->crom[0]), &(new_crom[0]), sizeof(new_crom));
	memcpy(&(ecpu->eepr[0]), &(new_eepr[0]), sizeof(new_eepr));
	cu_avr_autofuse(bootpri);
	main_rom_is_uze = uzefile;
	main_rom_head = ufhead;
	main_apply_spiram_policy(uzefile ? TRUE : FALSE, uzefile ? ufhead.spiram_banks : 0U);
	cu_spir_reset(0U);
	main_avr_reset();
	main_netplay_runtime_reset();
	cu_avr_breakpoints_clear();
	main_t5_cc = cu_avr_getcycle();
	audio_reset();
	textgui_reset();
	ecpu->wd_seed = rand();
	main_ispause = FALSE;
	main_isadvfr = FALSE;
#ifdef ENABLE_DEBUGGER
	main_dbg_break_hit = FALSE;
	main_dbg_break_addr = 0U;
#endif
	if (uzefile){
		main_apply_loaded_uzerom(&ufhead);
	}else{
		memset(&main_rom_head, 0, sizeof(main_rom_head));
		main_rom_is_uze = FALSE;
		main_sd_apply_policy();
	main_interlace_apply_policy();
		guicore_seticon_uze(NULL);
		guicore_set_jamma(0U);
		strncpy(main_rom_name, main_path_basename(path), sizeof(main_rom_name) - 1U);
		main_rom_name[sizeof(main_rom_name) - 1U] = 0;
		strncpy((char*)(&(textgui_getelementptr()->game[0])), main_rom_name, TEXTGUI_STR_MAX);
		((char*)(&(textgui_getelementptr()->auth[0])))[0] = 0;
		main_serial_profile_load();
		main_mic_reset_for_rom();
  main_apply_rom_peripheral_policy(FALSE, NULL);
		netplay_get_local_identity(&np_rom, &np_build, &np_features, &np_player, &np_max);
		if (np_features == 0U){ np_features = (uint32)NETPLAY_FEATURES_DEFAULT; }
		netplay_set_local_identity(0U, netplay_build_id(), np_features, np_player, np_max);
	}
	main_build_cheatfile_path(path);
	cheats_reset();
	cheats_set_master_enabled(main_cfg.cheats_enabled);
	cheats_set_autoloadsave(main_cfg.cheats_autoloadsave);
	if (cheats_get_autoloadsave()){
		main_try_load_cheats();
	}else{
		cheats_set_current_path(main_cheatfile);
	}
	main_cfg_set_rom_browse_from_file(path);
	if (path != main_loaded_rom_path) strncpy(main_loaded_rom_path, path, sizeof(main_loaded_rom_path) - 1U);
	main_loaded_rom_path[sizeof(main_loaded_rom_path) - 1U] = 0;
	main_frame_counter = 0U;
	api_server_notify_rom_loaded();
	main_recent_rom_add(path);
	(void)mainui_input_profile_load_current();
#ifdef ENABLE_DEBUGGER
	main_dbg_profile_loaded = FALSE;
	main_dbg_profile_dir[0] = 0;
	mainui_debug_profile_status_set("Debugger profile pending.");
#endif
	main_cfg_dirty = FALSE;
	strncpy(game_name, main_path_basename(path), sizeof(game_name) - 1U);
	game_name[sizeof(game_name) - 1U] = 0;
	print_message("Loaded ROM: %s\n", game_name);
	if (!main_suppress_rom_load_system_message){
		main_system_message("ROM LOADED: %s", game_name);
	}
	main_input_private_storage = FALSE;
	return TRUE;
}

boole mainui_load_rom_file(char const* path)
{
	return main_load_rom_file_internal(path);
}


/* Flash events are latched by the AVR core, so a complete page operation
** between frame boundaries is visible here. Never infer activity from ROM
** modifications (loading a ROM or debugger patches also modify it). */
static void main_acceleration_tick(auint tick)
{
 boole active = cu_avr_flash_active(TRUE);
 auint route = cu_esp_get_serial_route();
 active = ((active && !main_headless && main_cfg.fast_flash) || cu_avr_speed_requested() || main_spec_catchup) &&
          (!main_ispause) && (!main_isadvfr) &&
          (!netplay_is_connected()) && (!main_np_session_active) &&
          ((route == CU_ESP_SERIAL_DISCONNECTED) ||
           (route == CU_ESP_SERIAL_ESP_MODULE) || (route == CU_ESP_SERIAL_LOOPBACK));
#ifdef ENABLE_VCAP
 if (main_isvcap){ active = FALSE; }
#endif
 if (active != main_acceleration_active){
  audio_flush(); /* Do not queue accelerated audio or replay stale samples. */
  main_tdrift = 0U;
  main_acceleration_present_tick = tick;
 }
 main_acceleration_active = active;
}

#ifdef CU_GDB
/*
** What has to go on living while a GDB client holds the CPU, when main_loop()
** does not run: the API and web servers, so the web debugger and scripts can
** look at the halted machine, and the serial link's keepalives.
*/
static void main_gdb_idle(void)
{
 api_server_tick();
 web_server_set_api_port(api_server_get_port());
#ifdef ENABLE_ESP
 cu_esp_endpoint_host_tick();
#endif
}
#endif



/*
** Main loop body
*/
static uint32 main_shortcut_held[GINPUT_MAX_CONTROLLERS];
static sint32 main_shortcut_keys[SHORTCUT_COUNT];

static void main_shortcut_reset(void)
{
 memset(main_shortcut_held, 0xFF, sizeof(main_shortcut_held));
}

void mainui_get_shortcuts(shortcut_binding_t out[SHORTCUT_COUNT])
{
 memcpy(out, main_cfg.shortcuts, sizeof(main_cfg.shortcuts));
}

boole mainui_set_shortcuts(shortcut_binding_t const bindings[SHORTCUT_COUNT])
{
 shortcut_binding_t clean[SHORTCUT_COUNT]; auint a, b;
 memcpy(clean, bindings, sizeof(clean));
 for (auint i = 0; i < SHORTCUT_COUNT; ++i){ shortcuts_sanitize(&clean[i]); }
 if (shortcuts_conflict(clean, &a, &b)){ return FALSE; }
 memcpy(main_cfg.shortcuts, clean, sizeof(clean));
 memset(main_shortcut_held, 0xFF, sizeof(main_shortcut_held));
 main_cfg_mark_dirty();
 return TRUE;
}

static void main_shortcut_execute(auint action, auint controller)
{
 switch (action){
  case SHORTCUT_QUIT: mainui_request_quit(); break;
  case SHORTCUT_KEYBOARD:
   cu_kbd_bypassed = 0U; print_unf("KEYBOARD PASSTHROUGH DISABLED\n"); break;
  case SHORTCUT_DISPLAY_SIZE:
   if (!guicore_init(guicore_getflags() ^ GUICORE_SMALL, main_title)){ main_exit = TRUE; }
   main_cfg_mark_dirty(); break;
  case SHORTCUT_GAMEONLY: mainui_set_display_gameonly(!mainui_get_display_gameonly()); break;
  case SHORTCUT_LIMITER: mainui_set_frame_rate_limiter(!mainui_get_frame_rate_limiter()); break;
#ifdef ENABLE_VCAP
  case SHORTCUT_VIDEO: mainui_set_video_dump_active(!mainui_get_video_dump_active()); break;
#endif
  case SHORTCUT_MOUSE:
   cu_mouse_scale++;
   if (cu_mouse_scale == 1U){ cu_mouse_enabled = 1U; print_unf("SNES Mouse Enabled(overriding P1)\n"); }
   else if (cu_mouse_scale == 6U){ cu_mouse_enabled = 0U; cu_mouse_scale = 0U; print_unf("SNES Mouse Disabled(P1 restored)\n"); }
   else { print_message("SNES Mouse Sensitivity: %d\n", cu_mouse_scale); }
   main_cfg_mark_dirty(); break;
  case SHORTCUT_LIGHTGUN:
   cu_gun_set_enabled(!cu_gun_get_enabled(0U), 0U); main_cfg_mark_dirty(); break;
  case SHORTCUT_MERGE: mainui_set_frame_merge(!mainui_get_frame_merge()); break;
  case SHORTCUT_TAP1: case SHORTCUT_TAP2: {
   auint port = action == SHORTCUT_TAP1 ? 0U : 1U;
   cu_multitap_set_tap_present(port, !cu_multitap_get_tap_present(port)); main_cfg_mark_dirty(); break;
  }
  case SHORTCUT_LAYOUT: mainui_set_input_kbuzem(!mainui_get_input_kbuzem()); break;
  case SHORTCUT_PAUSE: mainui_debug_set_paused(!mainui_debug_is_paused()); break;
  case SHORTCUT_NEXT1: case SHORTCUT_NEXT2: {
   auint port = action == SHORTCUT_NEXT1 ? 0U : 1U;
   (void)mainui_multitap_select_slot(port, (cu_multitap_get_active_slot(port) + 1U) & 3U); break;
  }
  case SHORTCUT_FRAME: mainui_debug_step_frame(); break;
  case SHORTCUT_FULLSCREEN: mainui_set_display_fullscreen(!mainui_get_display_fullscreen()); break;
  case SHORTCUT_ALLOC: ginput_set2palloc(!ginput_is2palloc()); main_cfg_mark_dirty(); break;
#ifdef ENABLE_MICROUI
  case SHORTCUT_GUI: mui_toggle_gui_shortcut(controller); break;
#endif
  case SHORTCUT_RESET: mainui_reset_rom(); break;
#ifndef TARGET_EMSCRIPTEN
  case SHORTCUT_SCREENSHOT: { char path[512]; (void)mainui_save_screenshot_auto(path, sizeof(path)); break; }
#endif
  case SHORTCUT_SAVE:
   main_system_message(savestate_save_slot(savestate_get_slot()) ? "STATE SAVED" : "STATE SAVE FAILED"); break;
  case SHORTCUT_LOAD:
   main_system_message(savestate_load_slot(savestate_get_slot()) ? "STATE LOADED" : "STATE LOAD FAILED"); break;
  default: break;
 }
 (void)controller;
}

/* Called before guest keyboard routing. GUI-owned keys never arrive here. */
static boole main_shortcut_key(SDL_Event const* event)
{
 if (event->type != SDL_KEYDOWN && event->type != SDL_KEYUP){ return FALSE; }
 if (!event->key.keysym.sym){ return FALSE; }
 if (event->type == SDL_KEYUP){
  for (auint i = 0; i < SHORTCUT_COUNT; ++i){
   if (main_shortcut_keys[i] == (sint32)event->key.keysym.sym){
    main_shortcut_keys[i] = 0; ginput_sendevent(event); return TRUE;
   }
  }
  return FALSE;
 }
 if (cu_kbd_capture_active()){ return FALSE; }
 int action = shortcuts_key_action(main_cfg.shortcuts, event->key.keysym.sym, shortcuts_modifiers(event->key.keysym.mod));
 if (action < 0){ return FALSE; }
#ifndef USE_SDL1
 if (event->key.repeat){ return TRUE; }
#endif
 main_shortcut_keys[action] = (sint32)event->key.keysym.sym;
 main_shortcut_execute((auint)action, SHORTCUT_ANY_CONTROLLER);
 return TRUE;
}

static void main_shortcut_pad_tick(void)
{
 if (main_headless){ return; }
 boole blocked = ginput_mapping_capture_active();
 boole gui_open = FALSE;
#ifdef ENABLE_MICROUI
 blocked = blocked || mui_shortcuts_capture_active();
 gui_open = mui_is_open();
#endif
 shortcut_binding_t bindings[SHORTCUT_COUNT];
 memcpy(bindings, main_cfg.shortcuts, sizeof(bindings));
 if (!mainui_get_gui_gamepad_enable()){ bindings[SHORTCUT_GUI].buttons = 0U; }
 uint32 dispatched = 0U;
 for (auint slot = 0; slot < GINPUT_MAX_CONTROLLERS; ++slot){
  auint buttons = 0U, suppress = 0U;
  (void)ginput_host_get_controller_buttons(slot, &buttons);
#ifdef HANDHELD_GUIDE_MENU
  {
   static boole guide_held[GINPUT_MAX_CONTROLLERS];
   boole guide = ginput_host_get_controller_guide(slot);
   if (guide && !guide_held[slot] && !blocked && mainui_get_gui_gamepad_enable() &&
       !(dispatched & ((uint32)1U << SHORTCUT_GUI))){
    dispatched |= (uint32)1U << SHORTCUT_GUI;
    main_shortcut_execute(SHORTCUT_GUI, slot);
   }
   guide_held[slot] = guide;
  }
#endif
  if (blocked){ main_shortcut_held[slot] = 0xFFFFFFFFU; ginput_set_controller_shortcut_mask(slot, 0U); continue; }
  int action = shortcuts_pad_action(bindings, slot, buttons, &main_shortcut_held[slot], &suppress);
  ginput_set_controller_shortcut_mask(slot, suppress);
  if (action >= 0 && (!gui_open || action == SHORTCUT_GUI) && !(dispatched & ((uint32)1U << action))){
   dispatched |= (uint32)1U << action;
   if (action != SHORTCUT_GUI || mainui_get_gui_gamepad_enable()){ main_shortcut_execute((auint)action, slot); }
  }
 }
}

#ifdef __EMSCRIPTEN__
/* Browser tabs do not leave the main loop to run the native exit saves. */
static void main_web_flush(boole force_config)
{
 cu_state_cpu_t* cpu = cu_avr_get_state();
 if (force_config || main_cfg_dirty){ main_cfg_save_immediate(); }
 if (main_promch || cu_avr_crom_ischanged(TRUE)){
  if (!main_input_private_storage){ romdump_save(&(cpu->crom[0])); } main_promch = FALSE;
 }
 if (main_peepch || cu_avr_eeprom_ischanged(TRUE)){
  if (!main_input_private_storage){ eepdump_save(&(cpu->eepr[0])); } main_peepch = FALSE;
 }
 if (cheats_is_dirty() && cheats_get_autoloadsave()){ cheats_save_file(NULL); }
 if (main_input_profile_dirty){ (void)mainui_input_profile_save_current(); }
 filesys_flushall();
}

void main_web_save(void) { main_web_flush(TRUE); }

uint32 main_web_frame_count(void) { return main_frame_counter; }
auint main_web_speed_state(void) {
 return (cu_avr_speed_requested() ? 1U : 0U) | (main_acceleration_active ? 2U : 0U);
}
#endif

static void main_loop(void)
{
 auint ctick = SDL_GetTicks();
 auint tdif  = ctick - main_ptick;
 auint drift = main_tdrift;
 auint favg;
 auint ccur;
 auint cdif;
 auint fdtmp = main_fdrop;
 auint afreq;
 boole fdrop = FALSE;
 boole eepch;
 boole romch;
 SDL_Event sdlevent;
 cu_state_cpu_t* ecpu;
 textgui_struct_t* tgui;

#ifdef __EMSCRIPTEN__
 {
  static auint saved_tick = 0U;
  if (main_exit || ctick - saved_tick >= 2000U){
   main_web_flush(main_exit);
   EM_ASM({ if (Module.flushStorage) Module.flushStorage().catch(console.error); });
   saved_tick = ctick;
  }
  if (main_exit){ emscripten_cancel_main_loop(); return; }
 }
#endif

 /* Service the GDB stub. While a GDB client holds the CPU this does not
 ** return, keeping the window, the audio and (main_gdb_idle()) the API and web
 ** servers alive but running no emulation, so the emulated clock is frozen
 ** for as long as the halt lasts. */

 if (cu_gdb_hold()){ main_exit = TRUE; return; }

 /* The client resumed from a stop the debugger here had made (its breakpoint
 ** or step, which the client was shown as a halt): its pause goes with it */
 if (cu_gdb_foreignresumed()){ mainui_debug_set_paused(FALSE); }

 /* "monitor speed": the frame limiter, where F4 cannot reach (a dongle ROM
 ** has the keyboard, or nobody is at it) */
 if (cu_gdbmon_nolimit_sync(main_nolimit) != main_nolimit){
  mainui_set_frame_rate_limiter(main_nolimit); /* (the limiter on is what "no limit" now is not) */
 }

#ifdef ENABLE_MICROUI
 if (netplay_is_connected() || mui_netplay_ui_active() || ((main_frc & 3U) == 0U)){
  netplay_poll();
 }
#else
 if (netplay_is_connected() || ((main_frc & 3U) == 0U)){
  netplay_poll();
 }
#endif
 netplay_quick_tick();
 update_check_tick();
 main_netplay_sync_runtime_state();
 main_acceleration_tick(ctick);
 drift = main_tdrift;

 /* First "sandbox" the drift to silently skip main loops if the emulator is
 ** running too fast */

 /* Calculate drift from perfect 60Hz */

 if (main_tfrac >= 2U){ drift += 16U; }
 else{                  drift += 17U; }
 drift -= tdif;

 /* Check for possible total CPU starvation. When such a situation arises (a
 ** huge difference in prev. and current tick), throw drift away. */

 if (tdif > 100U){
  drift = 0U;
  tdif  = 16U;
 }

 /* Handle divergences */

 if (drift >= 0x80000000U){   /* Possibly too slow */
  if ((drift + 8U) >= 0x80000000U){   /* Transient problem (late by at least 1 frame) */
   if ((drift + 58U) >= 0x80000000U){ /* Permanent problem (late by several frames) */
    if ((drift + 225U) >= 0x80000000U){
     drift = (auint)(0U) - 225U;      /* Limit (throw away memory) */
    }
    if (fdtmp < 160U){ fdtmp = 160U; }   /* Semi-permanently limit frame rate */
   }
   if (fdtmp < 240U){ fdtmp ++; }     /* Push frame drop request */
  }
 }else{                       /* Possibly too fast */
  if (fdtmp != 0U){ fdtmp --; }  /* Eat away frame drop request */
  if (drift > 75U){           /* Limit drift (to not let it accumulating for a nolimit run) */
   drift = 75U;
  }
  if ( ((drift > 25U)) &&     /* Waste away time by dropping main loops */
       (!main_nolimit) && (!main_acceleration_active) ){
#ifndef __EMSCRIPTEN__
   SDL_Delay(5);              /* Emscripten doesn't need this since the loop is a callback */
#endif
   return;
  }
 }
 if ( (fdtmp != 0U) &&
      ((main_frc & 1U) != 0U) ){ fdrop = TRUE; } /* Skip every second frame if necessary */

 if (main_acceleration_active){
  /* Keep the GUI responsive at host display speed without allowing vsync
  ** to cap every emulated frame. AVR cycles and SPM busy timing stay intact. */
  fdrop = ((ctick - main_acceleration_present_tick) < 16U);
  if (!fdrop){ main_acceleration_present_tick = ctick; }
  drift = 0U;
  fdtmp = 0U;
 }

 /* Now the drift can be saved */

 /* Keep the guest framebuffer current even when no host display is present. */
 if (main_headless){ fdrop = FALSE; }

 main_tdrift = drift;
 if (main_np_session_active && (!main_np_last_stalled)){
  main_tdrift += netplay_pace(main_np_frame); /* Wait for a peer who is behind */
 }
 main_ptick  = ctick;
 main_fdrop  = fdtmp;
 main_frc   ++;
 if (main_tfrac >= 2U){ main_tfrac = 0U; }
 else{                  main_tfrac ++;   }

 /* Tolerate some divergence from perfect 60Hz (1.5%) */

 if ((main_frc & 0x3U) == 0U){
  if       (main_tdrift > 0x80000000U){
   main_tdrift ++;
  }else if (main_tdrift != 0U){
   main_tdrift --;
  }else{}
 }

 /* Check for EEPROM & Code ROM changes and save as needed */

 ecpu = cu_avr_get_state(); /* Also needed by emulator whisper ports */

 eepch = cu_avr_eeprom_ischanged(TRUE);
 if ( (main_peepch) &&
      (!eepch) ){ /* End of EEPROM write burst */
  if (!main_input_private_storage){ eepdump_save(&(ecpu->eepr[0])); }
 }
 main_peepch = eepch;

 romch = cu_avr_crom_ischanged(TRUE);
 if ( (main_promch) &&
      (!romch) ){ /* End of Code ROM write burst */
  if (!main_input_private_storage){ romdump_save(&(ecpu->crom[0])); }
 }
 main_promch = romch;

 cu_sdb_frametick(); /* Likewise lets the SD backend settle its host files */

 /* Generate various emulator info for the GUI */

 main_t500 += tdif;
 if (!fdrop){ main_t5_frc ++; }

 tgui = textgui_getelementptr();

 tgui->merge   = main_fmerge;
 tgui->kbuzem  = ginput_iskbuzem();
 tgui->player2 = ginput_is2palloc();
#ifdef ENABLE_VCAP
 tgui->capture = main_isvcap;
#else
 tgui->capture = FALSE;
#endif

 tgui->ports[0] = ecpu->iors[0x39U];
 tgui->ports[1] = ecpu->iors[0x3AU];
 /* The physical Uzebox status LED is active-high on ATmega644 PD4.
 ** Requiring DDRD bit 4 as well makes the HUD match whether the pin is
 ** actually being driven, rather than merely showing the PORT latch. */
 tgui->led = (boole)(((ecpu->iors[CU_IO_DDRD] & ecpu->iors[CU_IO_PORTD] & 0x10U) != 0U) ? TRUE : FALSE);
 /* The LED is a host-side HUD indicator, so composite it after the normal
 ** 1bpp-style text/game image has been rendered into the final texture. */
 guicore_set_status_led(tgui->led);
 tgui->wdrint = cu_avr_get_lastwdrinterval(&(tgui->wdrbeg), &(tgui->wdrend));

 if (main_t500 >= 500U){
  main_t500 -= 500U;

  favg = main_t5_frc + main_t5_frp;
  main_t5_frp = main_t5_frc;
  main_t5_frc = 0U;

  ccur       = cu_avr_getcycle();
  cdif       = WRAP32(ccur - main_t5_cc);
  main_t5_cc = ccur;

  afreq = audio_getfreq();

  tgui->cpufreq  = cdif * 2U;
  tgui->aufreq   = afreq;
  tgui->dispfreq = favg * 1000U;
 }

 api_server_tick();
#ifdef ENABLE_DEBUGGER
 diagnostics_service();
#endif
 web_server_set_api_port(api_server_get_port());
#ifdef ENABLE_ESP
 cu_esp_link_set_rom_id(mainui_get_current_rom_crc32());
 /* frame_run() normally services the serial link. While emulation is paused
 ** (debugger, or the GUI being open) keep servicing it here so pairing,
 ** keepalives and the relay heartbeat continue and the peer does not drop. */
 if (mainui_debug_is_paused()){ cu_esp_endpoint_host_tick(); }
#endif

 /* Process events */

 while (!main_headless && SDL_PollEvent(&sdlevent) != 0){
#if defined(HANDHELD_VOLUME_DOWN) && defined(HANDHELD_VOLUME_UP)
  /* Handheld volume keys arrive as raw buttons outside the pad mapping. */
  if (sdlevent.type == SDL_JOYBUTTONDOWN &&
      (sdlevent.jbutton.button == HANDHELD_VOLUME_DOWN || sdlevent.jbutton.button == HANDHELD_VOLUME_UP)){
   auint volume = mainui_get_audio_master_volume();
   char text[24];
   if (sdlevent.jbutton.button == HANDHELD_VOLUME_UP){ volume += 10U; }
   else{ volume = (volume > 10U) ? (volume - 10U) : 0U; }
   mainui_set_audio_master_volume(volume);
   snprintf(text, sizeof(text), "VOLUME %u%%", (unsigned)mainui_get_audio_master_volume());
   main_system_message(text);
   continue;
  }
#endif
#ifdef ENABLE_MICROUI
  boole gui_consumed = (mui_handle_event(&sdlevent) != 0);
  if (!gui_consumed && main_shortcut_key(&sdlevent)){ continue; }
  if (!gui_consumed){
   ginput_sendevent(&sdlevent);
  }
#else
  if (main_shortcut_key(&sdlevent)){ continue; }
  ginput_sendevent(&sdlevent);
#endif

  if (sdlevent.type == SDL_QUIT){ main_exit = TRUE; }
#ifdef ENABLE_MICROUI
  if (gui_consumed){
   /* Clear keys held before opening the GUI; menu key presses stay private. */
   if (sdlevent.type == SDL_KEYUP){ ginput_sendevent(&sdlevent); }
   continue;
  }
#endif

  /* Ctrl+Q force-quits even when a ROM has the keyboard dongle capturing all
  ** input (below), so there is always a way out without first hunting for
  ** Left Ctrl+F1. Not Ctrl+ESC: Windows keeps that for the Start menu. */
  if ( ((sdlevent.type) == SDL_KEYDOWN) &&
       ((sdlevent.key.keysym.sym) == SDLK_q) &&
       (((sdlevent.key.keysym.mod) & KMOD_CTRL) != 0) ){
   main_exit = TRUE;
  }

  if(cu_kbd_capture_active()){ continue; }
  if(cu_kbd_bypassed == 255){ cu_kbd_bypassed = 1; continue; } /* incase it was just disabled in ginput_sendevent(), eat F1 keypress */

 }

 main_shortcut_pad_tick();

 main_gui_pause_tick();

 main_spec_tick();


 /* Go on with the frame's logic. Does it here so the SDL_GetTicks() on the
 ** top of the loop is as close to the render's end as reasonably possible. */

 if (main_isadvfr){
  main_ispause = FALSE;
 }

 if (!main_ispause){
  auint play_speed = mainui_get_effective_emulation_speed_pct();
  /* The outer loop stays at 60 Hz for GUI/input handling. Only emulated
   * frames are gated; skipped host ticks never enter input/video capture. */
  main_speed_phase += play_speed;
  if (!main_isadvfr && main_speed_phase < 100U){
   audio_sendframe(NULL,262U);
   guicore_update(FALSE);
   main_cfg_apply_runtime_pending();
   return;
  }
  main_speed_phase %= 100U;

  /* API inputs first: in a netplay match they are this player's pads. */
  api_server_frame_begin();
  if (main_np_session_active || main_rpl_active()){
   main_netplay_capture_physical_inputs();
  }

#ifdef ENABLE_ICAP
  /* Once a frame: not again for a frame a debugger halted, which this pass
  ** goes on with. Its inputs were taken already, and an entry of the capture
  ** or of the replay spent on it again would shift every frame after it. */
  if (main_input_capture_active && (!frame_iscut())){
   if (capture_is_replaying()){
    if (capture_replay()){
     main_input_movie_finished();
     audio_sendframe(NULL, 262U);
     guicore_update(FALSE);
     main_cfg_apply_runtime_pending();
     return; /* EOF must not add an unrecorded frame to video or emulation. */
    }
   }else{
    capture_inputs();
    if (!capture_is_active()){
     main_input_capture_active = FALSE;
     main_system_error("%s", capture_get_status());
    }
   }
  }
#endif

  if (main_np_session_active){
   if (!main_netplay_prepare_live_frame()){
    main_netplay_restore_physical_inputs();
    audio_sendframe(NULL, 262U);
    guicore_update(FALSE);
	 main_cfg_apply_runtime_pending();
    return;
   }
  }else if (main_rpl_active()){
   if (!main_rpl_prepare_frame()){
    main_netplay_restore_physical_inputs();
    audio_sendframe(NULL, 262U);
    guicore_update(FALSE);
    main_cfg_apply_runtime_pending();
    return;
   }
  }

	  main_input_trace_ctx_valid = TRUE;
	  main_input_trace_ctx_frame = main_np_session_active ? main_np_frame : (auint)main_frame_counter;
	  main_input_trace_ctx_phase = "LIVE";
	  cu_kbd_frame_boundary();
	  cu_mic_frame_boundary();
	  main_input_trace_ctx_valid = FALSE;
	  if (!main_np_session_active){
		  main_input_trace_log_frame_summary((auint)main_frame_counter, "LIVE");
	  }
  if (!main_netplay_cheats_blocked()){ cheats_apply(); }
#ifdef ENABLE_VCAP
  cu_avr_flash_rd_resume();  /* SPM fuse / signature read in progress */
  (void)frame_run(fdrop && (!main_isvcap), main_fmerge && !mainui_get_input_capture_active());
  cu_avr_flash_rd_suspend(); /* Real Code ROM between frames */
  DIAG_CALL(diagnostics_service());
#ifdef ENABLE_ICAP
  if (main_input_capture_active && (!frame_iscut()) && !capture_frame_end()){
   main_input_movie_finished(); audio_sendframe(NULL,262U); guicore_update(FALSE); return;
  }
#endif
#ifdef ENABLE_DEBUGGER
  if (frame_breakpoint_hit(TRUE, &main_dbg_break_addr)){
   main_dbg_break_hit = TRUE;
   main_ispause = TRUE;
   main_isadvfr = FALSE;
   if ((!cu_avr_temp_break_get(NULL)) && (!cu_avr_debug_step_active())){
    mainui_debug_run_status_set("Idle.");
   }
   mainui_debug_report_break(main_dbg_break_addr);
  }
#endif
  if (audio_capture_armed){ /* AUDIO_CAPTURE: every emulated frame, gapless */
   audio_capture_guest_frame(frame_getaudio(), frame_getaudio_count(),
                             cu_avr_audio_multiplier(), (uint32)main_frame_counter);
  }
  if (!main_acceleration_active){
   audio_source_multiplier_set(cu_avr_audio_multiplier());
   audio_sendframe((!main_headless && play_speed < 100U) ? NULL : frame_getaudio(), frame_getaudio_count());
  }
  guicore_update(fdrop);
  main_cfg_apply_runtime_pending();
  if (main_isvcap){
   avconv_push(frame_getaudio(), frame_getaudio_count());
  }
  if (main_np_session_active){
   main_netplay_restore_physical_inputs();
   main_np_frame++;
  }else if (main_rpl_playing){
   main_netplay_restore_physical_inputs();
   main_rpl_frame++;
  }
  main_frame_counter++;
  api_server_frame_end();
#else
  cu_avr_flash_rd_resume();  /* SPM fuse / signature read in progress */
  (void)frame_run(fdrop, main_fmerge && !mainui_get_input_capture_active());
  cu_avr_flash_rd_suspend(); /* Real Code ROM between frames */
  DIAG_CALL(diagnostics_service());
#ifdef ENABLE_ICAP
  if (main_input_capture_active && (!frame_iscut()) && !capture_frame_end()){
   main_input_movie_finished(); audio_sendframe(NULL,262U); guicore_update(FALSE); return;
  }
#endif
#ifdef ENABLE_DEBUGGER
  if (frame_breakpoint_hit(TRUE, &main_dbg_break_addr)){
   main_dbg_break_hit = TRUE;
   main_ispause = TRUE;
   main_isadvfr = FALSE;
   if ((!cu_avr_temp_break_get(NULL)) && (!cu_avr_debug_step_active())){
    mainui_debug_run_status_set("Idle.");
   }
   mainui_debug_report_break(main_dbg_break_addr);
  }
#endif
  if (audio_capture_armed){ /* AUDIO_CAPTURE: every emulated frame, gapless */
   audio_capture_guest_frame(frame_getaudio(), frame_getaudio_count(),
                             cu_avr_audio_multiplier(), (uint32)main_frame_counter);
  }
  if (!main_acceleration_active){
   audio_source_multiplier_set(cu_avr_audio_multiplier());
   audio_sendframe((!main_headless && play_speed < 100U) ? NULL : frame_getaudio(), frame_getaudio_count());
  }
  guicore_update(fdrop);
  main_cfg_apply_runtime_pending();
  if (main_np_session_active){
   main_netplay_restore_physical_inputs();
   main_np_frame++;
  }else if (main_rpl_playing){
   main_netplay_restore_physical_inputs();
   main_rpl_frame++;
  }
  main_frame_counter++;
  api_server_frame_end();
#endif

 }else{

  main_speed_phase = 0U;
  audio_sendframe(NULL, 262U);
  guicore_update(FALSE);
	 main_cfg_apply_runtime_pending();

 }

#ifdef ENABLE_VCAP
 main_video_dump_tick();
#endif

 if (main_isadvfr){
  main_isadvfr = FALSE;
  main_ispause = TRUE;
 }
}



/*
** Main entry point
*/
#ifdef __EMSCRIPTEN__
static void main_web_loop(void)
{
 auint start = SDL_GetTicks();
 unsigned count = 0U;
 do {
  main_loop();
  count++;
 }while (!main_exit && main_acceleration_active && cu_avr_speed_requested() &&
          count < 8U && (SDL_GetTicks() - start) < 8U);
}
#endif

static void main_gui_pause_tick(void)
{
 if (main_headless){ return; }
#ifdef ENABLE_MICROUI
	boole gui_open = mui_is_open();
	boole mic_prompt = mui_mic_consent_open();
	if (main_gui_pause_owned && (!mainui_debug_is_paused())){
		main_gui_pause_owned = FALSE;
	}
	if ((!mic_prompt && !main_cfg.gui_pause_while_open && !ginput_mapping_capture_active() && !mui_shortcuts_capture_active()) || (!gui_open)){
		if (main_gui_pause_owned){
			main_gui_pause_owned = FALSE;
			mainui_debug_set_paused(FALSE);
		}
		cu_mic_set_paused(mainui_debug_is_paused());
		return;
	}
	if ((!mainui_debug_is_paused()) && (!main_gui_pause_owned)){
		mainui_debug_set_paused(TRUE);
		main_gui_pause_owned = TRUE;
	}
	cu_mic_set_paused(mainui_debug_is_paused());
#else
	main_gui_pause_owned = FALSE;
	cu_mic_set_paused(mainui_debug_is_paused());
#endif
}

int main (int argc, char** argv)
{
 cu_ufile_header_t ufhead;
 cu_state_cpu_t*   ecpu;
 char              tstr[128];
 char              startup_game[APPCFG_PATH_MAX] = "";
 auint             flg;
 boole             uzefile = FALSE;
 boole             hasrom = FALSE;
 boole             bootpri = FALSE;
 boole             startup_builtin_bootloader = FALSE;
 boole             startup_has_path = FALSE;
 boole             startup_paused = FALSE;
 int               startup_path_mode = RP_AUTO;
 char const*       startup_data_dir = NULL;
 char const*       startup_resource_dir = NULL;
 boole             startup_print_paths = FALSE;
 boole             startup_no_update_check = FALSE;
 int               arg;

 argc = (int)(cu_gdb_parseargs(argc, argv)); /* Strips the --gdb* options */
 argc = (int)(cu_sdb_parseargs(argc, argv)); /* Strips the --sdhost options */

 /* Parse before config, devices, or server initialization. These overrides
 ** belong to this process only and must not become saved preferences. */
 for (arg = 1; arg < argc; ++arg){
  char const* value = argv[arg];
  if (!strcmp(value, "--headless")){ main_headless = TRUE; }
  else if (!strcmp(value, "--paused")){ startup_paused = TRUE; }
  else if (!strcmp(value, "--unthrottled")){ main_unthrottled = TRUE; }
  else if (!strcmp(value, "--no-update-check")){ startup_no_update_check = TRUE; }
  else if (!strcmp(value, "--spm-boot-only")){ main_cli_spm_boot_only = 1; }
  else if (!strcmp(value, "--mic-p2")){ main_cli_mic_p2 = TRUE; }
  else if (!strcmp(value, "--mic-ptt")){ main_cli_mic_ptt = 1; }
  else if (!strcmp(value, "--mic-source")){
   if (++arg >= argc || !argv[arg][0]){
    fprintf(stderr, "--mic-source requires host|sine|wav|silence\n"); return 1;
   }
   if (!strcmp(argv[arg], "host")){ main_cli_mic_source = (int)CU_MIC_SRC_HOST; }
   else if (!strcmp(argv[arg], "sine")){ main_cli_mic_source = (int)CU_MIC_SRC_SINE; }
   else if (!strcmp(argv[arg], "wav")){ main_cli_mic_source = (int)CU_MIC_SRC_WAV; }
   else if (!strcmp(argv[arg], "silence")){ main_cli_mic_source = (int)CU_MIC_SRC_SILENCE; }
   else { fprintf(stderr, "Invalid --mic-source %s (expected host|sine|wav|silence)\n", argv[arg]); return 1; }
  }
  else if (!strcmp(value, "--mic-wav")){
   if (++arg >= argc || !argv[arg][0]){
    fprintf(stderr, "--mic-wav requires a path\n"); return 1;
   }
   main_cli_mic_wav = argv[arg];
   if (main_cli_mic_source < 0){ main_cli_mic_source = (int)CU_MIC_SRC_WAV; }
  }
  else if (!strcmp(value, "--mic-device")){
   if (++arg >= argc || !argv[arg][0]){
    fprintf(stderr, "--mic-device requires a device name\n"); return 1;
   }
   main_cli_mic_device = argv[arg];
   if (main_cli_mic_source < 0){ main_cli_mic_source = (int)CU_MIC_SRC_HOST; }
  }
  else if (!strcmp(value, "--mic-list")){
   cu_mic_init(TRUE);
   auint cnt = cu_mic_get_host_device_count();
   printf("SDL2 host capture devices (%u):\n", (unsigned)cnt);
   for (auint di = 0U; di < cnt; ++di){
    char const* nm = cu_mic_get_host_device_name(di);
    printf("  [%u] %s\n", (unsigned)di, nm ? nm : "(unnamed)");
   }
   cu_mic_quit();
   return 0;
  }
  else if (!strcmp(value, "--bootloader")){
   char const* bval;
   if (++arg >= argc || !argv[arg][0]){
    fprintf(stderr, "--bootloader requires v5 or v6\n"); return 1;
   }
   bval = argv[arg];
   if (!strcmp(bval, "5") || !strcmp(bval, "v5") || !strcmp(bval, "V5")){
    main_cli_bootloader_version = (int)CU_BOOTLOADER_VERSION_V5;
   }else if (!strcmp(bval, "6") || !strcmp(bval, "v6") || !strcmp(bval, "V6")){
    main_cli_bootloader_version = (int)CU_BOOTLOADER_VERSION_V6;
   }else{
    fprintf(stderr, "Invalid --bootloader %s (expected v5 or v6)\n", bval); return 1;
   }
  }
  else if (!strcmp(value, "--fuse")){
   static char const* const names[4] = {"low", "high", "ext", "lock"};
   char const* eq;
   auint i;
   int v;
   if (++arg >= argc || (eq = strchr(argv[arg], '=')) == NULL){
    fprintf(stderr, "--fuse requires low|high|ext|lock=VALUE (a byte or auto)\n"); return 1;
   }
   for (i = 0U; i < 4U; i++){
    if (((size_t)(eq - argv[arg]) == strlen(names[i])) && !strncmp(argv[arg], names[i], strlen(names[i]))){ break; }
   }
   v = appcfg_parse_fuse(eq + 1, -2);
   if (i >= 4U || v == -2){ fprintf(stderr, "Invalid --fuse %s\n", argv[arg]); return 1; }
   main_cli_fuse[i] = v;
  }
  else if (!strcmp(value,"--user-data")||!strcmp(value,"--portable")){
   int wanted=!strcmp(value,"--user-data")?RP_USER:RP_PORTABLE;
   if(startup_path_mode!=RP_AUTO&&startup_path_mode!=wanted){fprintf(stderr,"Choose --user-data or --portable\n");return 1;}
   startup_path_mode=wanted;
  }
  else if(!strcmp(value,"--data-dir")||!strcmp(value,"--resource-dir")){
   boole data=!strcmp(value,"--data-dir");
   if(++arg>=argc||!argv[arg][0]){fprintf(stderr,"%s requires a directory\n",value);return 1;}
   if(data)startup_data_dir=argv[arg];else startup_resource_dir=argv[arg];
  }
  else if(!strcmp(value,"--print-paths")){startup_print_paths=TRUE;}
  else if (!strcmp(value, "--config")){
   if (++arg >= argc || !argv[arg][0] || strlen(argv[arg]) >= APPCFG_PATH_MAX){
    fprintf(stderr, "--config requires a path shorter than %u bytes\n", (unsigned)APPCFG_PATH_MAX); return 1;
   }
   main_cfgfile = argv[arg];
   main_cfg_explicit = TRUE;
   cu_esp_set_config_path(main_cfgfile);
   cu_uzenet_set_config_path(main_cfgfile);
  }
  else if (!strcmp(value, "--api-port")){
   char* end;
   unsigned long port;
   if (++arg >= argc){ fprintf(stderr, "--api-port requires a port (1..65535)\n"); return 1; }
   port = strtoul(argv[arg], &end, 10);
   if (!argv[arg][0] || *end || port == 0UL || port > 65535UL){
    fprintf(stderr, "Invalid API port\n"); return 1;
   }
   main_cli_api_port = (auint)port;
  }else if (!strcmp(value, "--help") || !strcmp(value, "-h")){
   printf("Usage: cuzebox [--headless] [--paused] [--api-port PORT] [--config PATH] [--unthrottled] [--no-update-check]\n"
          "               [--fuse NAME=VALUE]... [--spm-boot-only] [ROM]\n"
          "  --headless      No window, GUI, controllers, or speakers; enable TCP API\n"
          "  --paused        Start paused for API-controlled tests\n"
          "  --config PATH   Load/save this config instead of the default config.cfg\n"
          "  --user-data     Keep writable files in the per-user cuzebox-ex directory\n"
          "  --portable      Keep writable files beside the executable\n"
          "  --data-dir DIR  Override the user-data directory (implies --user-data)\n"
          "  --resource-dir DIR  Override the packaged resource directory\n"
          "  --print-paths   Initialize and print resolved paths, then exit\n"
          "  --api-port PORT Override the TCP API port for this process\n"
          "  --unthrottled   Run headless emulation without the default 60 Hz limit\n"
          "  --no-update-check  Don't ask GitHub for a newer release this run\n"
          "                  (the saved CheckForUpdates setting is unchanged)\n"
          "  --fuse NAME=VALUE  Set an ATmega644 fuse for this run: low, high, ext or\n"
          "                  lock, to a byte (0xD2) or auto. Repeat for several\n"
          "  --spm-boot-only SPM only works from the boot section, as on hardware\n"
#ifdef CU_GDB
          "  --gdb[=PORT]    Let avr-gdb attach, on this computer only (default 1234);\n"
          "                  see documentation/gdb-stub.md for the --gdb-* options\n"
#endif
#ifdef CU_VFAT2
          "  --sdhost[=DIR]  Use a folder beside the ROM as the SD card (default uzedisk);\n"
          "                  see documentation/sd-host-directory.md for the rest\n"
#endif
          "  --mic-p2        Attach a virtual UzeMic device to Player 2 for this run\n"
          "  --mic-source S  Select UzeMic audio source: host, sine, wav, or silence\n"
          "  --mic-wav PATH  Load a looping PCM WAV file as the UzeMic test source\n"
          "  --mic-device N  Select a specific host microphone capture device by name\n"
          "  --mic-list      List available SDL2 host microphone devices and exit\n"
          "  --mic-ptt       Require Push-to-Talk (Right Ctrl) to stream UzeMic audio\n");
   return 0;
  }else if (value[0] == '-' || startup_has_path){
   fprintf(stderr, "Unknown argument or extra ROM: %s\n", value); return 1;
  }else{
   if(strlen(value)>=sizeof(startup_game)){fprintf(stderr,"ROM path is too long\n");return 1;}
   main_copy_str(startup_game, sizeof(startup_game), value);
   startup_has_path = TRUE;
  }
 }
 if(startup_data_dir&&startup_path_mode==RP_PORTABLE){fprintf(stderr,"--data-dir conflicts with --portable\n");return 1;}
 if(!runtime_paths_prepare(startup_path_mode,main_headless||main_cfg_explicit,startup_data_dir,startup_resource_dir,
     main_cfg_explicit?main_cfgfile:NULL,startup_has_path?startup_game:NULL,sizeof(startup_game))){
  fprintf(stderr,"Unable to initialize CUEX paths (directory inaccessible or path too long): %s\n",strerror(errno));return 1;
 }
 main_cfgfile=runtime_paths.config;
 cu_esp_set_config_path(main_cfgfile);cu_uzenet_set_config_path(main_cfgfile);
 if(startup_print_paths){runtime_paths_print();return 0;}
 if (main_unthrottled && !main_headless){ fprintf(stderr, "--unthrottled requires --headless\n"); return 1; }
#ifndef ENABLE_API_SERVER
 if (main_headless || main_cli_api_port){ fprintf(stderr, "This build has no API server support\n"); return 1; }
#endif
 audio_set_headless(main_headless);

 memset(&ufhead, 0, sizeof(ufhead));
 memset(&main_rom_head, 0, sizeof(main_rom_head));
 main_rom_is_uze = FALSE;
 main_rom_name[0] = 0;
 cheats_reset();
	main_loaded_rom_path[0] = 0;

 print_unf(main_title);
 print_message(" %s (%08X)\n", VER_NAME, VER_DATE);
 print_message("Data folder: %s\n", runtime_paths.data);

 if(!appcfg_load_or_create(&main_cfg, main_cfgfile) && main_cfg_explicit){
  fprintf(stderr,"Cannot load/create config: %s\n", main_cfgfile); return 1;
 }
 main_apply_fuse_settings();
 textgui_log_set_enabled(main_cfg.display_system_messages);
 textgui_log_set_level(main_cfg.log_verbosity);
 main_cfg_dirty = FALSE;
 api_server_configure(main_headless || main_cli_api_port || main_cfg.api_server,
                      main_cli_api_port ? main_cli_api_port : main_cfg.api_server_port);
 web_server_configure(!main_headless && main_cfg.api_server, WEB_SERVER_DEFAULT_PORT, api_server_get_port());
 main_fmerge = (main_cfg.frame_merge && main_cfg_render_allows_frame_merge());
 main_nolimit = main_headless ? main_unthrottled : (!main_cfg.frame_rate_limiter && main_cfg.emulation_speed_pct == 100U);
 main_audio_freqscale = (main_cfg.audio_freqscale && main_cfg.frame_rate_limiter);
 audio_output_rate_set(main_cfg.audio_output_rate);
 audio_latency_set(main_cfg.audio_latency);
 audio_output_s16_ena(main_cfg.audio_s16);
 audio_resampler_set(main_cfg.audio_resampler);
 audio_dcblock_ena(main_cfg.audio_dcblock);
 audio_lowpass_set(main_cfg.audio_lowpass);
 audio_lowpass_quality_set(main_cfg.audio_lowpass_quality);
 audio_monitor_mode_set(main_cfg.audio_monitor_mode);
 audio_monitor_width_set(main_cfg.audio_monitor_width);
 audio_reverb_set(main_cfg.audio_reverb);
 audio_master_volume_set(main_cfg.audio_master_volume);
 audio_freqscale_ena(main_audio_freqscale);
 mainui_set_netplay_rollback_window(main_cfg.netplay_rollback_window);
 mainui_set_netplay_input_delay(main_cfg.netplay_input_delay);

 netplay_init();
 main_apply_netplay_config_runtime();
 savestate_init();
 remote_roms_init();
 remote_roms_set_host(main_cfg.remote_roms_host[0] ? main_cfg.remote_roms_host : "uzenet.us");
 cu_gdb_focus_capture(); /* Before guicore_init(), or it captures our own window */
 if (cu_gdb_startnolimit()){ /* --gdb-nolimit: full speed from the first frame */
  main_cfg.frame_rate_limiter = FALSE;
  main_nolimit = TRUE;
  main_audio_freqscale = FALSE;
  audio_freqscale_ena(FALSE);
 }

 /* Headless runs (tests, recording) and --no-update-check runs never ask. */
 if (startup_no_update_check){ update_check_stop(); }
 update_check_start(main_cfg.check_for_updates && !main_headless);
 update_install_set_args(argc, argv);
 update_install_cleanup();	/* what an earlier update left behind */

 if (!startup_has_path){
  strncpy(startup_game, runtime_paths.mode!=RP_LEGACY?"roms/Bootloader.hex":"Bootloader.hex", sizeof(startup_game) - 1U);
  startup_game[sizeof(startup_game) - 1U] = 0;
  startup_builtin_bootloader = TRUE;
 }

 filesys_setpath(&(startup_game[0]), &(tstr[0]), 100U); /* Locate everything beside the game */
 cu_sdb_init(&(startup_game[0])); /* The SD card is built from there too */
 cu_gdbmon_setgame(&(startup_game[0])); /* The screenshots' name */
 if (startup_has_path){
  snprintf(&(main_caption[0]), sizeof(main_caption), "%s - %s", main_title, main_path_basename(&(startup_game[0])));
 }

 ecpu = cu_avr_get_state();
 if (startup_has_path){
  hasrom = main_seed_code_rom_image(&(ecpu->crom[0]), TRUE);
 }else{
  /* No explicit ROM: boot the project bootloader. The compiled-in image is
  ** authoritative by default; a present configured Bootloader.hex overrides
  ** only its 4 KiB boot section. */
  memset(&(ecpu->crom[0]), 0, sizeof(ecpu->crom));
  main_seed_builtin_bootloader(&(ecpu->crom[0]));
  (void)main_try_external_bootloader_override(&(ecpu->crom[0]));
  hasrom = TRUE;
  bootpri = TRUE;
 }
 if (startup_has_path){
  if (!main_load_code_rom_file(startup_game, ecpu->crom, &ufhead, &uzefile, &bootpri)){
   if (!hasrom){ return 1; }
   bootpri = main_resident_bootloader_boot_priority(ecpu->crom);
  }
 }else{
  uzefile = FALSE;
 }
 filesys_setpath(startup_game, NULL, 0U);
 eepdump_load(&(ecpu->eepr[0]));
 if ((!startup_builtin_bootloader) && (startup_game[0] != 0)){
  main_build_cheatfile_path(&(startup_game[0]));
 }else{
  main_build_cheatfile_path(NULL);
 }

 ecpu->wd_seed = rand(); /* Seed the WD timeout used for PRNG seed in Uzebox games */

 print_unf("Starting emulator\n");


 flg = 0U;
 if (main_headless){ flg |= GUICORE_HEADLESS; }
 if (main_cfg_is_classic_1x()){
  flg |= GUICORE_SMALL;
 }
 if (main_cfg.display_gameonly){
  flg |= GUICORE_GAMEONLY;
 }
 if (main_cfg.display_fullscreen){
  flg |= GUICORE_FULLSCREEN;
 }
 if (!main_cfg.frame_rate_limiter){
  flg |= GUICORE_NOVSYNC;
 }
 /* An unattended run (--gdb-nolimit without --gdb-show): unseen and unheard */
 if (cu_gdb_starthidden()){ flg |= GUICORE_HIDDEN; }

 if (!guicore_init(flg, main_title)){
  netplay_shutdown();
  remote_roms_shutdown();
  savestate_shutdown();
#ifdef ENABLE_ICAP
 capture_checkpoints_clear();
#endif
  return 1;
 }
#ifdef ENABLE_MICROUI
 if (!main_headless && mui_init() == 0){
  netplay_shutdown();
  remote_roms_shutdown();
  savestate_shutdown();
#ifdef ENABLE_ICAP
 capture_checkpoints_clear();
#endif
  guicore_quit();
  return 1;
 }
#endif
 (void)(audio_init());
 for (auint i = 0U; i < GINPUT_MAX_CONTROLLERS; ++i){ ginput_set_controller_identity(i, main_cfg.controller_identity[i]); ginput_set_controller_options(i, main_cfg.controller_options[i]); }
 if (!main_headless){ (void)(ginput_init()); }
 cu_hap_init(!main_headless);
 cu_mic_init(!main_headless);
 cu_mic_set_consent_hook(main_mic_consent_requested);
 cu_kbd_set_enqueue_hook(main_netplay_kbd_enqueue_hook);
	cu_kbd_set_visible_hook(main_input_trace_kbd_visible_byte);
 main_cfg_apply_runtime();
 main_cfg_dirty = FALSE;
 guicore_seticon_uze(NULL);

 cu_avr_autofuse(bootpri);
 main_avr_reset();
 cu_gdb_init();
 cu_gdb_setidle(&main_gdb_idle);
 if (cu_gdb_starthidden()){ audio_master_volume_set(0U); }
 main_netplay_runtime_reset();
 main_t5_cc = cu_avr_getcycle();
 audio_reset();
 textgui_reset();
 main_frame_counter = 0U;

 if (startup_builtin_bootloader){
  uint32 np_rom;
  uint32 np_build;
  uint32 np_features;
  auint  np_player;
  auint  np_max;
  netplay_get_local_identity(&np_rom, &np_build, &np_features, &np_player, &np_max);
  if (np_features == 0U){ np_features = (uint32)NETPLAY_FEATURES_DEFAULT; }
  netplay_set_local_identity(0U, netplay_build_id(), np_features, np_player, np_max);
  strncpy(main_rom_name, "Built-in Bootloader", sizeof(main_rom_name) - 1U);
  main_rom_name[sizeof(main_rom_name) - 1U] = 0;
  main_loaded_rom_path[0] = 0;
  guicore_seticon_uze(NULL);
  guicore_set_jamma(0U);
  main_serial_profile_load();
  main_mic_reset_for_rom();
  main_apply_rom_peripheral_policy(FALSE, NULL);
 }else if (uzefile){
  main_apply_loaded_uzerom(&ufhead);
  strncpy(main_loaded_rom_path, &(startup_game[0]), sizeof(main_loaded_rom_path) - 1U);
  main_loaded_rom_path[sizeof(main_loaded_rom_path) - 1U] = 0;
 }else{
  uint32 np_rom;
  uint32 np_build;
  uint32 np_features;
  auint  np_player;
  auint  np_max;
  netplay_get_local_identity(&np_rom, &np_build, &np_features, &np_player, &np_max);
  if (np_features == 0U){ np_features = (uint32)NETPLAY_FEATURES_DEFAULT; }
  netplay_set_local_identity(0U, netplay_build_id(), np_features, np_player, np_max);
  strncpy(main_rom_name, main_path_basename(&(startup_game[0])), sizeof(main_rom_name) - 1U);
  main_rom_name[sizeof(main_rom_name) - 1U] = 0;
  strncpy(main_loaded_rom_path, &(startup_game[0]), sizeof(main_loaded_rom_path) - 1U);
  main_loaded_rom_path[sizeof(main_loaded_rom_path) - 1U] = 0;
  /* As main_load_rom_file_internal() does for a .hex: without it a ROM named
  ** on the command line ran with no SPI RAM (a .uze gets it from its header). */
  main_apply_spiram_policy(FALSE, 0U);
  cu_spir_reset(0U);
  main_serial_profile_load();
  main_mic_reset_for_rom();
  main_apply_rom_peripheral_policy(FALSE, NULL);
 }
 api_server_notify_rom_loaded();
#ifdef ENABLE_DEBUGGER
 main_dbg_profile_loaded = FALSE;
 main_dbg_profile_dir[0] = 0;
 mainui_debug_profile_status_set("Debugger profile pending.");
#endif
 cheats_set_master_enabled(main_cfg.cheats_enabled);
 cheats_set_autoloadsave(main_cfg.cheats_autoloadsave);
 if (cheats_get_autoloadsave()){
  main_try_load_cheats();
 }else{
  cheats_set_current_path(main_cheatfile);
 }
 /* cu_mouse_set_enabled((ufhead.pdefault & PERIPHERAL_MOUSE)?1:0); */
 /* cu_kbd_set_enabled((ufhead.pdefault & PERIPHERAL_KEYBOARD)?1:0); */
 /* cu_multitap_set_enabled((ufhead.pdefault & PERIPHERAL_MULTITAP)?1:0); */
 /* cu_esp_set_enabled((ufhead.pdefault & PERIPHERAL_ESP8266)?1:0); */

 main_ptick = SDL_GetTicks() - 16U; /* First frame interval should be normal */
 main_ispause = startup_paused;
#ifdef __EMSCRIPTEN__
 emscripten_set_main_loop(&main_web_loop, 0, 1);
#else
#ifdef TARGET_RGB30
 signal(SIGINT, main_handheld_signal);
 signal(SIGTERM, main_handheld_signal);
#endif
 while (!main_exit){
#ifdef TARGET_RGB30
  if (main_handheld_quit){ break; }
#endif
  main_loop();
  /* A paused test must not busy-spin, even with --unthrottled. */
  if (main_headless && main_ispause){
   if (!api_server_wait_input(5U)){ SDL_Delay(5U); }
  }
 }


 ecpu = cu_avr_get_state();
 if ( (main_promch) || (cu_avr_crom_ischanged  (TRUE)) ){ if (!main_input_private_storage){ romdump_save(&(ecpu->crom[0])); } }
 if ( (main_peepch) || (cu_avr_eeprom_ischanged(TRUE)) ){ if (!main_input_private_storage){ eepdump_save(&(ecpu->eepr[0])); } }
 if (cheats_is_dirty() && cheats_get_autoloadsave()){ cheats_save_file(NULL); }
if (main_input_profile_dirty){ (void)mainui_input_profile_save_current(); }
#ifdef ENABLE_DEBUGGER
 if (main_dbg_profile_dirty && main_dbg_profile_loaded){ (void)mainui_debug_profile_save_current(); }
#endif

 main_cfg_capture_runtime();
 if (main_cfg_dirty){
  appcfg_save(&main_cfg, main_cfgfile);
#ifdef ENABLE_ESP
  cu_esp_save_config();
#endif
 }

 cu_gdb_quit();
 cu_hap_quit();
 cu_mic_quit();
 if (!main_headless){ ginput_quit(); }
 audio_quit();
 web_server_shutdown();
 api_server_shutdown();
#ifdef ENABLE_MICROUI
 if (!main_headless){ mui_shutdown(); }
#endif
#ifdef ENABLE_ESP
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
 /*
  * On Windows process exit, skipping full ESP runtime shutdown avoids a
  * noticeable exit stall when the ESP backend has background state alive.
  * The process exits immediately after this path, so the OS will reclaim the
  * remaining ESP resources anyway.
  */
#else
 cu_esp_runtime_shutdown();
#endif
#endif
 guicore_quit();
 remote_roms_shutdown();
 savestate_shutdown();
#ifdef ENABLE_ICAP
 capture_checkpoints_clear();
#endif
 netplay_shutdown();
 filesys_flushall();
#ifdef ENABLE_ICAP
 capture_finalize();
#endif
#ifdef ENABLE_VCAP
 avconv_finalize();
#endif
 update_install_relaunch_if_requested();	/* RESTART CUEX after an update */
 exit(0);
#endif

 netplay_shutdown();
 return 0;
}

boole mainui_input_movie_restore(unsigned slot, boole seek, uint64_t frame)
{
#ifdef ENABLE_ICAP
#ifdef ENABLE_DEBUGGER
 if(logical_test_active()) return FALSE;
#endif
 if(main_np_session_active || mainui_get_video_dump_active()) return FALSE;
 if(!(seek ? capture_seek(frame) : capture_checkpoint_restore(slot))) return FALSE;
 main_input_capture_active=TRUE; main_input_private_storage=TRUE;
 main_isadvfr=FALSE; main_input_start_error="";
 if(!seek) mainui_debug_set_paused(TRUE);
 return TRUE;
#else
 (void)slot; (void)seek; (void)frame; return FALSE;
#endif
}
