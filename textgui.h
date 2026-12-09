/*
 *  Text GUI elements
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



#ifndef TEXTGUI_H
#define TEXTGUI_H



#include "types.h"


/* Maximal size of strings including terminating zero if any (not required) */
#define TEXTGUI_STR_MAX 26U


/*
** Text GUI element value structure: this contains the values which should
** be displayed by various text components.
*/
typedef struct{
 auint cpufreq;         /* CPU operational frequency, Hz */
 auint aufreq;          /* Audio frequency, Hz */
 auint dispfreq;        /* Display update frequency, 1/1000th Hz */
 boole kbuzem;          /* Keymap state, TRUE: Uzem controller keymapping */
 boole player2;         /* 2 player control, TRUE: 2 player mode enabled */
 boole merge;           /* Frame merging state, TRUE: Frame merging active */
 boole capture;         /* Video capture, TRUE: Capture in progress */
 boole led;             /* Uzebox status LED state (ATmega644 PD4) */
 uint8 game[TEXTGUI_STR_MAX]; /* Game name */
 uint8 auth[TEXTGUI_STR_MAX]; /* Game author */
 auint ports[2];        /* Values on emulator whisper ports (0x39 and 0x3A) */
 auint wdrint;          /* WDR instruction last interval */
 auint wdrbeg;          /* WDR instruction last interval begin address */
 auint wdrend;          /* WDR instruction last interval end address */
}textgui_struct_t;



/*
** Redraws text GUI elements. If nogrf is set, no on-screen graphics are
** generated. Terminal output is generated on every 30th call (1/2 secs).
*/
void textgui_draw(boole nohud, boole noovr);


/*
** Adds a transient on-screen system message using the default lifetime.
*/
void textgui_log_add(char const* msg);


/*
** Adds a transient on-screen system message with a custom lifetime in frames.
*/
void textgui_log_add_timed(char const* msg, auint ttl_frames);

/*
** Adds a warning the player must see: shown unless verbosity is Off, so also
** at the Errors level that handhelds use.
*/
void textgui_log_add_alert(char const* msg);

/*
** Recent system messages, kept for the API whether they were shown or not.
** Each has a sequence number; history_next() is the number the next one gets.
*/
#define TEXTGUI_HIST_MAX     32U
#define TEXTGUI_HIST_STR_MAX 128U
auint textgui_log_history_next(void);
boole textgui_log_history_get(auint seq, char* text, auint cap, boole* shown);

/*
** Enables or disables transient on-screen system messages. Disabling clears
** any currently queued overlay messages.
*/
void textgui_log_set_enabled(boole enable);


/*
** Returns whether transient on-screen system messages are enabled.
*/
boole textgui_log_get_enabled(void);

/* Verbosity controls console diagnostics and overlay notices independently of
** the overlay visibility switch. Changing it clears stale overlay messages. */
void textgui_log_set_level(auint level);
auint textgui_log_get_level(void);
auint textgui_log_get_count(void);
auint textgui_log_get_suppressed(void);

/*
** Returns a pointer to the text GUI elements, can be used to update them for
** a later textgui_draw() call.
*/
textgui_struct_t* textgui_getelementptr(void);


/*
** Resets text GUI element values.
*/
void textgui_reset(void);


#endif
