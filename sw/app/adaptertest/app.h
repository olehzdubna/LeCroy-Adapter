/*
 * adaptertest's own parts: what init.c (commands, lock, 93xx, start), board.c, clock.c, lc584_app.c, lc584_wave.c and lc584_bench.c
 * share. The state in here belongs to who has cmd_lock: most commands have it from LOCKED() in init.c, the tasks take it themselves.
 */
#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include <rtems.h>
#include <rtems/thread.h>

#include "bus.h"
#include "clkgen.h"
#include "model.h"
#include "wave_proto.h"

/* init.c: the adapter, the main board it found, the lock */
#define FW_BUILD_TAG "fw-build "
extern const char fw_build[];

extern struct bus bus;
extern bool bus_ready;
extern struct model_info mi;
extern struct m93xx_regs regs;
extern rtems_recursive_mutex cmd_lock;

void delay_ms(void *arg, unsigned ms);
void log_printf(void *arg, const char *fmt, ...);
uint32_t hex(const char *s);
bool need_bus(void);
double ntc_temp(uint8_t v);
int fe_range(const char *s);

/* the calibration in use as its file has it: name, version (the LC584's), last 32 bits (the checksum), date; NULL: none */
struct app_cal {
	const char *file;
	unsigned version;
	uint32_t sum;
	time_t date;
};
extern struct app_cal cal_used;

int cal_file(bool save, bool quiet);
void cal_show(void);

/* board.c: what is on the BBB and the adapter themselves */
#define I2C_ADAPTER	2

int need_i2c(int bus);
void date_from_chip(void);
int cmd_i2c(int argc, char **argv);
int cmd_rtc(int argc, char **argv);
int cmd_ee(int argc, char **argv);
int cmd_pmic(int argc, char **argv);
int cmd_sd(int argc, char **argv);
int cmd_update(int argc, char **argv);
int cmd_reboot(int argc, char **argv);
int cmd_poweroff(int argc, char **argv);
int cmd_resetcause(int argc, char **argv);
int cmd_about(int argc, char **argv);

/* clock.c: BCK and HBCKC from the clock breakout */
struct app_clock {
	const struct clkgen_rate *rate;		/* as set; NULL: BCK and HBCKC come from X1 */
	unsigned delay;
};
extern struct app_clock clk;

int clock_start(void);
int clock_check(void);
int cmd_clock(int argc, char **argv);

/* lc584_app.c: the LC584's settings, zeros and probes */
extern struct lc584_regs lregs;
extern bool lc584_ready;

/* what sits on its inputs by the ADC0858 (lc_watch) */
struct app_probes {
	uint8_t raw[8], last[4], code[4];	/* enum lc584_probe: of the last scan, and after two alike */
	bool known;
	unsigned scans, fails;
	float temp;		/* the board's by the NTC, over some scans; 0: none yet */
};
extern struct app_probes probes;

/* the ProBus probes (docs/12 §11.43), by input; and the last vert, for a probe that comes or goes */
struct app_probus {
	struct probus p;
	uint8_t tries;		/* to read it, since its ring was seen */
	bool done;		/* read, or given up */
	uint8_t rom[PROBUS_ROM];
	bool known;		/* there was a vert: */
	uint8_t cpl;
	double vdiv;
	float off;
	uint32_t bwl;
};
extern struct app_probus pb[4];

/* the inputs' zeros by the scope itself (l584_zero), by input and the path it is on: 1 Mohm, the other */
struct app_zero {
	bool off;		/* zero584 auto off */
	uint8_t raw;		/* front ends set by hand since their last vert: left alone */
	uint64_t set_ns;	/* the last vert */
	struct lc584_zero_plan plan[4][2];	/* when the next one is due */
	uint64_t hold_ns;	/* no acquisitions until then */
	unsigned runs, fails, ms;
	int rv;
};
extern struct app_zero zc;

/*
 * The LC584 on the wave port (wave_frame_lc584): the record at the hardware rate, with the hardware trigger or, after
 * trig584 hw off, the software one: each try is then a forced acquisition of the record and up to as many samples again,
 * in which lc584_edge() looks for the edge.
 */
#define L584_SEARCH_MIN	1024u		/* samples the trigger may move in, at least */
#define L584_HYST	4.0f		/* counts: an eighth of a division */
#define L584_WAIT_MS	1u		/* arm to stop, besides the time the ring takes to fill */
#define L584_DEPHASE_US	1000u		/* a try stops 0 to this much after a tick (l584_delay) */
/* samples a record may take before the rate drops below 100 MS/s: an LC584 set to a 10 k record (docs/04 §3.1) */
#define L584_REC_TARGET	10000u

struct app_trace {
	uint32_t rec;		/* record in samples of the hardware rate (tb584) */
	int64_t post;		/* samples from the trigger to the record (post-trigger delay), 0 = none */
	unsigned ris;		/* RIS: steps to a sample of 500 ps, rec and post count these; 0 = off */
	int src;		/* trigger source: front end 0..3 (BNC 1..4), and with hw LC584_SRC_EXT, LC584_SRC_LINE */
	bool falling;
	float level;		/* counts, EXT: volts x LC584_COUNTS_PER_DIV; the lower level of a runt or slew */
	float upper;		/* and its upper one */
	float window;		/* the edge trigger's window, this far on both sides of the level; 0 = none, a slope */
	bool hw;		/* the hardware trigger (docs/12 §11.23); else lc584_edge() */
	uint8_t cpl;		/* its coupling, enum lc584_tcpl */
	bool stride;		/* decimated reads with lc584_rec_read()'s stride (docs/12 §11.18) */
	bool std_tried;		/* the delay lines' curves asked for since the init */
};
extern struct app_trace l584;

double uptime_s(void);
void lc_watch(void);
uint64_t l584_zero_hold(void);
void l584_zero_before(void);
int l584_init(model_log_fn log);
int l584_trig_apply(void);
void l584_trig_hdr(struct wave_hdr *h, int src);
int vert_lc584(int argc, char **argv, double vdiv, double off);
int cmd_zero584(int argc, char **argv);
int cmd_probe584(int argc, char **argv);
int cmd_lc584(int argc, char **argv);
int cmd_tb584(int argc, char **argv);
int cmd_trig584(int argc, char **argv);
int cmd_calbnc(int argc, char **argv);
int cmd_vcal584(int argc, char **argv);
int cmd_vvar584(int argc, char **argv);
int cmd_lz584(int argc, char **argv);

/* lc584_wave.c: traces for the wave port, roll, Sequence, RIS */

/*
 * Roll on the wave port (WAVE_REQ_ROLL, docs/12 §11.22): a free-running acquisition with the MAM424s' roll bits
 * on (§11.21). roll_task takes the blocks of the four channels every tick and keeps every decim-th sample in a
 * ring per channel; a request gets the points after the one it names. One block more waits in the MAMs; a block
 * not read before the one after it is lost (counted from the time between reads). cmd_lock around all of it.
 */
#define L584_ROLL_RING		8192u		/* points a channel, a power of 2 */

struct app_roll {
	bool on;
	uint32_t decim, phase;
	volatile uint32_t wr;		/* points written, never reset: a request names a point by it */
	unsigned stale;
	uint64_t block_ns, last_req_ns, last_read_ns;
	uint32_t blocks, lost, starts;
	int8_t ring[4][L584_ROLL_RING];
};
extern struct app_roll l584r;

struct app_seq {
	unsigned count;			/* seq584: segments, 0 = off */
	uint32_t auto_ms;		/* AUTO: ends it when no trigger comes for this long */
	enum { SEQ_NONE, SEQ_RUN, SEQ_DONE } state;
	unsigned done, gen, id;		/* id counts the sequences */
	bool sent, autom, irq_ok;
	uint32_t n, decim;		/* a segment's samples, samples a point */
	unsigned points, pct;
	uint64_t arm_ns, req_ns;
	uint64_t rec_ns;		/* when the present segment was first seen triggered, 0 = not yet */
	uint64_t end_ns;		/* lc584_acq_complete()'s */
	volatile uint64_t irq_ns;	/* the last _ITMB edge */
	uint32_t irqs, dead_max;
	uint64_t dead_sum;
	rtems_id task;
	volatile rtems_id waiter;	/* in l584_hw_wait() */
	uint64_t t_ns[LC584_SEQ_MAX];	/* uptime at the segment's end */
	struct lc584_acq_info info[LC584_SEQ_MAX];
};
extern struct app_seq l584s;

extern unsigned l584_cross_bad;		/* frames whose level crossings failed (wave_cross_find) */
extern int8_t l584_src[100000];

void l584_roll_halt(struct lc584_acq_info *ai);
bool l584_acq_free(void);
bool l584_seq_runs(void);
void l584_bg_stop(void);
int l584_hw_wait(uint64_t tmo_ns, bool share);
void l584_delay(void *arg, unsigned ms);
void seq_isr(void *arg);
rtems_task roll_task(rtems_task_argument arg);
rtems_task seq_task(rtems_task_argument arg);
int cmd_seq584(int argc, char **argv);
size_t wave_frame_lc584(const struct wave_req *req, uint32_t seq, uint8_t *out, size_t max);

/* lc584_bench.c: measurements of the LC584 for the tools on the PC */
int lc584_rec_check(int ch, uint32_t first, unsigned n, unsigned decim);
int l584_seam(void);
uint32_t l584_sum(uint32_t sum, const int8_t *s, uint32_t cnt);
int l584_probe(unsigned shots, uint32_t n);
int words_test(unsigned passes);
int dma_test(unsigned passes);
int cmd_peak584(int argc, char **argv);
int cmd_cross584(int argc, char **argv);
int cmd_roll584(int argc, char **argv);
int cmd_ilv584(int argc, char **argv);
int cmd_level584(int argc, char **argv);
int cmd_late584(int argc, char **argv);

#endif
