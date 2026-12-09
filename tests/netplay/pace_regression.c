/* Two simulated netplay peers of different speeds must stay near each other,
** without slowing down when there is no need to. */
#include "netplay_pace.h"
#include <stdio.h>
#include <string.h>

typedef struct{ netplay_pace_t pace; double next; double period; auint frame; } peer_t;
typedef struct{ double due; uint32 word; } wire_t;

static int failed;

/* Periods are in ms per frame; delay is what a packet really takes each way. */
static void run(char const *name, double pa, double pb, double delay_ab, double delay_ba, uint32 ping, auint start, double max_lead, double min_fps)
{
	peer_t p[2];
	wire_t q[2][64];
	auint head[2] = {0U, 0U}, tail[2] = {0U, 0U}, i, at = 0U;
	double t, worst = 0.0;
	memset(p, 0, sizeof(p));
	p[0].period = pa; p[1].period = pb; p[0].frame = start;
	for (t = 0.0; t < 60000.0; t += 0.5){
		for (i = 0U; i < 2U; i++){
			if (t < p[i].next){ continue; }
			/* Packets are only looked at once a frame */
			while ((tail[i] != head[i]) && (q[i][tail[i] % 64U].due <= t)){
				netplay_pace_receive(&p[i].pace, q[i][tail[i] % 64U].word, (uint32)t);
				tail[i]++;
			}
			p[i].frame++;
			p[i].next += p[i].period + (double)netplay_pace_step(&p[i].pace, p[i].frame, (uint32)t, ping);
			q[1U - i][head[1U - i] % 64U].due = t + ((i == 0U) ? delay_ab : delay_ba);
			q[1U - i][head[1U - i] % 64U].word = netplay_pace_word(&p[i].pace);
			head[1U - i]++;
		}
		if (t == 10000.0){ at = p[0].frame; }
		if (t > 10000.0){
			double lead = (double)p[0].frame - (double)p[1].frame;
			if (lead < 0.0){ lead = -lead; }
			if (lead > worst){ worst = lead; }
		}
	}
	{
		double fps = (double)(p[0].frame - at) / 50.0;
		int bad = (worst > max_lead) || (fps < min_fps);
		printf("%-28s lead %.0f, %.1f fps%s\n", name, worst, fps, bad ? "  FAIL" : "");
		failed |= bad;
	}
}

int main(void)
{
	double const full = 1000.0 / 60.0;
	run("equal",                 full, full,        10.0, 10.0,  20U,  0U, 2.0, 59.5);
	run("equal, ping unknown",   full, full,        40.0, 40.0,   0U,  0U, 2.0, 59.5);
	run("equal, ping too high",  full, full,        10.0, 10.0, 200U,  0U, 2.0, 59.5);
	run("starts 8 ahead",        full, full,        10.0, 10.0,  20U,  8U, 2.0, 59.5);
	run("peer at 97%",           full, full / 0.97, 10.0, 10.0,  20U,  0U, 2.0, 57.5);
	run("peer at 75%",           full, full / 0.75, 10.0, 10.0,  20U,  0U, 4.0, 44.0);
	run("lopsided connection",   full, full,        10.0, 50.0,  60U,  0U, 3.0, 59.5);
	run("slow connection",       full, full / 0.97, 60.0, 60.0, 120U,  0U, 2.0, 57.5);
	{
		/* Frame numbers wrap in packets; old packets are ignored. */
		netplay_pace_t a;
		memset(&a, 0, sizeof(a));
		netplay_pace_receive(&a, 0xFFFFFF00U, 5U);
		netplay_pace_receive(&a, 0x00000000U | 0xFCU, 6U);
		if ((a.peer_frame != 0U) || (a.peer_lead != -4)){ puts("wrap FAIL"); failed = 1; }
		netplay_pace_receive(&a, 0xFFFFFE00U, 7U);
		if (a.peer_frame != 0U){ puts("old packet FAIL"); failed = 1; }
	}
	puts(failed ? "Netplay pace regression: FAIL" : "Netplay pace regression: PASS");
	return failed;
}
