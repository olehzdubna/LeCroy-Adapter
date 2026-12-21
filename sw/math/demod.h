/*
 * Demodulation of one digitally modulated carrier from a scope record (docs/23): BPSK, QPSK, 8PSK and 16-QAM with
 * root-raised-cosine pulses, as a vector signal analyser does it in software. dm_run() takes one record of real
 * samples of the carrier, mixes it down, filters it, finds the carrier frequency and phase and the symbol timing,
 * and returns the symbols with their errors against the ideal points (EVM). One record at a time, no history.
 * Portable C; dm_run() allocates only when a record needs more room than the last.
 */
#ifndef MATH_DEMOD_H
#define MATH_DEMOD_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum dm_mod { DM_BPSK, DM_QPSK, DM_8PSK, DM_16QAM, DM_MODS };

struct dm_setup {
	enum dm_mod mod;
	double fc_hz;			/* the carrier; with auto_fc a first guess (within a symbol rate or so) */
	double rs_hz;			/* the symbol rate; with auto_rs a first guess (within 2 %) */
	double alpha;			/* the root-raised-cosine roll-off, 0.1..1 */
	bool auto_fc, auto_rs;
};

#define DM_SYMBOLS_MAX	8192
#define DM_SYMBOLS_MIN	32		/* fewer in a record: no result */

struct dm_result {
	unsigned n;			/* symbols */
	float i[DM_SYMBOLS_MAX], q[DM_SYMBOLS_MAX];	/* scaled so that the ideal points have an rms of 1 */
	double fc_hz, rs_hz;		/* the carrier and the symbol rate used (found, with auto) */
	double sps;			/* record samples a symbol */
	double level_v;			/* the record's rms, volts */
	double evm_rms, evm_peak;	/* % of the ideal points' rms */
	double mer_db;			/* the ideal points' power over the error's */
	double mag_err, phase_err_deg;	/* rms: % of the rms, degrees */
	double origin_db;		/* the errors' mean (the I/Q origin offset) against the rms, dB; -99 none */
	const char *err;		/* why there are no symbols, else NULL */
};

struct dm_state;

struct dm_state *dm_new(void);
void dm_free(struct dm_state *st);

/* x: n samples fs_hz apart (volts); 0 with symbols, else -1 and res->err */
int dm_run(struct dm_state *st, const struct dm_setup *s, const float *x, unsigned n, double fs_hz,
    struct dm_result *res);

/* the ideal points (rms 1) into i[16], q[16]; their number */
unsigned dm_points(enum dm_mod m, float *i, float *q);
const char *dm_name(enum dm_mod m);

/* the sample period to capture with (s): the longest of the 1-2-5 series that the carrier and the symbol rate allow,
 * not below min_s; 0 if none */
double dm_period(const struct dm_setup *s, double min_s);
/* the record for about 2000 symbols at period p (s), at most max_points */
unsigned dm_record(const struct dm_setup *s, double p, unsigned max_points);

#ifdef __cplusplus
}
#endif

#endif
