/* Rollback input bookkeeping: lost, late and repeated remote inputs. */
#include <stdio.h>
#include <stdlib.h>
#include "rollback.h"

#define CHECK(x) do{ if (!(x)){ fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } }while (0)

static boole run(auint frame)
{
	rollback_prepare_t prep;
	auint player;
	for (player = 0U; player < ROLLBACK_MAX_PLAYERS; player++){
		if (player != 1U){ rollback_submit_local_input(frame, player, 0U); }
	}
	rollback_prepare_frame(frame, &prep);
	return prep.stall ? FALSE : TRUE;
}

static void start(void)
{
	rollback_init();
	rollback_set_window(12U);
	rollback_seed_remote_input(0U, 0U);
	rollback_seed_remote_input(1U, 0U);
}

int main(void)
{
	auint f;
	auint buttons;
	boole predicted;

	/* Nothing received: predict one window, then wait. */
	start();
	for (f = 0U; f < 12U; f++){ CHECK(run(f)); }
	CHECK(!run(12U));

	/* One lost frame: later ones must not hide it. */
	start();
	for (f = 0U; f < 100U; f++){
		if (f != 5U){ (void)rollback_submit_remote_input(f, 1U, 1U, NULL, NULL); }
		if (!run(f)){ break; }
	}
	CHECK(f == 17U);
	/* Desync checks only use frames whose earlier inputs are all known. */
	CHECK(rollback_inputs_final_before(5U));
	CHECK(!rollback_inputs_final_before(6U));
	rollback_clear_pending_correction();
	(void)rollback_submit_remote_input(5U, 1U, 2U, NULL, NULL);
	CHECK(rollback_has_pending_correction());
	CHECK(rollback_get_pending_correction_frame() == 5U);
	CHECK(rollback_inputs_final_before(5U));
	CHECK(!rollback_inputs_final_before(6U)); /* Frame 5 was played with a guess */
	CHECK(run(17U));
	rollback_clear_pending_correction();
	CHECK(rollback_inputs_final_before(18U));
	CHECK(!rollback_inputs_final_before(19U));

	/* A confirmed input never changes, and old repeats are ignored. */
	rollback_clear_pending_correction();
	(void)rollback_submit_remote_input(5U, 1U, 7U, NULL, NULL);
	CHECK(!rollback_has_pending_correction());
	CHECK(rollback_get_buttons(5U, 1U, &buttons, &predicted));
	CHECK((buttons == 2U) && !predicted);

	/* A long game wraps the history many times. */
	start();
	for (f = 0U; f < 5000U; f++){
		CHECK(rollback_submit_remote_input(f, 1U, f & 0xFFU, NULL, NULL));
		CHECK(run(f));
		if (f >= 300U){ CHECK(!rollback_submit_remote_input(f - 256U, 1U, 0U, NULL, NULL)); }
		CHECK(rollback_get_buttons(f, 1U, &buttons, &predicted) && (buttons == (f & 0xFFU)));
	}
	puts("rollback regression: PASS");
	return 0;
}
