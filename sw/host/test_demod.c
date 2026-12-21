/*
 * Host tests for the demodulator (sw/math/demod.c, docs/23): records made here (root-raised-cosine symbols on a
 * carrier, with frequency, timing and phase offsets, noise and 8-bit quantisation), the carrier and symbol rate
 * found, the EVM without noise, the MER with noise against Es/N0, the four modulations, the sample period choice.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "demod.h"

static int *nchecks, *nfail;

#define CHECK(cond) do { \
	(*nchecks)++; \
	if (!(cond)) { \
		(*nfail)++; \
		fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
	} \
} while (0)

#define PI		3.14159265358979323846
#ifndef SPAN
#define SPAN		32		/* the generator's pulse: symbols each side */
#endif
#define TAB		4096		/* its table: points a symbol */
#define NMAX		65535

struct gen {
	enum dm_mod mod;
	double fc, rs, alpha, fs;	/* the true carrier and symbol rate */
	double tau, phi;		/* the first symbol's time (symbols), the carrier phase */
	double amp;			/* volts a unit symbol */
	double snr_db;			/* over the whole band (0 .. fs/2); 0: no noise */
	double vdiv;			/* > 0: quantised to 8 bits at 32 counts a division of this */
	unsigned n, seed;
};

static float rec[NMAX];
static float pulse[2 * SPAN * TAB + 2];
static struct dm_result res;
static double expect_mer;		/* the last record's Es/N0, dB */

static double rrc(double t, double b)
{
	const double x = 4 * b * t;

	if (fabs(t) < 1e-9)
		return 1 - b + 4 * b / PI;
	if (fabs(fabs(x) - 1) < 1e-9)
		return b / sqrt(2) * ((1 + 2 / PI) * sin(PI / (4 * b)) + (1 - 2 / PI) * cos(PI / (4 * b)));
	return (sin(PI * t * (1 - b)) + x * cos(PI * t * (1 + b))) / (PI * t * (1 - x * x));
}

static unsigned lcg(unsigned *r)
{
	*r = *r * 1664525u + 1013904223u;
	return *r >> 8;
}

static double gauss(unsigned *r)
{
	const double a = (lcg(r) + 1.0) / 16777217.0, b = lcg(r) / 16777216.0;

	return sqrt(-2 * log(a)) * cos(2 * PI * b);
}

/* symbol k of the record (the same k, the same symbol): a 64-bit mix of k (splitmix64), its top bits */
static void symbol(const struct gen *g, long k, double *si, double *sq)
{
	float pi[16], pq[16];
	unsigned long long z = (unsigned long long)k * 0x9e3779b97f4a7c15ull + g->seed;
	unsigned np = dm_points(g->mod, pi, pq), m;

	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
	z ^= z >> 31;
	m = (unsigned)(z >> 60) % np;
	*si = pi[m];
	*sq = pq[m];
}

static void make(const struct gen *g)
{
	const double T = 1 / g->rs;
	double p = 0, si, sq, t, u, w, bi, bq, sigma;
	unsigned n, r = g->seed + 7;
	long k, k0;
	int j;

	for (j = 0; j <= 2 * SPAN * TAB + 1; j++)
		pulse[j] = (float)rrc((double)j / TAB - SPAN, g->alpha);
	for (n = 0; n < g->n; n++) {
		t = n / g->fs;
		u = t / T - g->tau;		/* in symbols from symbol 0 */
		k0 = (long)floor(u);
		bi = bq = 0;
		for (k = k0 - SPAN + 1; k <= k0 + SPAN; k++) {
			w = (u - k + SPAN) * TAB;	/* the pulse's table index */
			j = (int)w;
			w = pulse[j] + (w - j) * (pulse[j + 1] - pulse[j]);
			symbol(g, k, &si, &sq);
			bi += w * si;
			bq += w * sq;
		}
		t = 2 * PI * g->fc * t + g->phi;
		rec[n] = (float)(g->amp * (bi * cos(t) - bq * sin(t)));
		p += (double)rec[n] * rec[n];
	}
	p /= g->n;
	expect_mer = 99;
	if (g->snr_db > 0) {
		sigma = sqrt(p / pow(10, g->snr_db / 10));
		for (n = 0; n < g->n; n++)
			rec[n] += (float)(sigma * gauss(&r));
		/* the matched filter keeps a symbol rate of the noise out of fs / 2 */
		expect_mer = g->snr_db + 10 * log10(g->fs / (2 * g->rs));
	}
	if (g->vdiv > 0)
		for (n = 0; n < g->n; n++) {
			w = round(rec[n] / g->vdiv * 32);
			rec[n] = (float)((w > 127 ? 127 : w < -128 ? -128 : w) * g->vdiv / 32);
		}
}

static int run(struct dm_state *st, const struct gen *g, enum dm_mod mod, double fc, double rs, bool afc, bool ars)
{
	const struct dm_setup s = { mod, fc, rs, g->alpha, afc, ars };

	make(g);
	return dm_run(st, &s, rec, g->n, g->fs, &res);
}

void test_demod(int *checks, int *failures)
{
	struct dm_state *st = dm_new();
	struct gen g = { DM_QPSK, 10.0004e6, 1e6, 0.35, 50e6, 0.37, 1.1, 0.1, 0, 0, NMAX, 1 };
	struct dm_setup s = { DM_QPSK, 10e6, 1e6, 0.35, false, false };
	float pi[16], pq[16];
	double r2;
	unsigned m, k, np;
	int rv;

	nchecks = checks;
	nfail = failures;
	CHECK(st != NULL);
	/* the ideal points: rms 1 */
	for (m = 0; m < DM_MODS; m++) {
		np = dm_points((enum dm_mod)m, pi, pq);
		r2 = 0;
		for (k = 0; k < np; k++)
			r2 += pi[k] * pi[k] + pq[k] * pq[k];
		CHECK(np == 2u << m && fabs(r2 / np - 1) < 1e-6);
	}
	CHECK(strcmp(dm_name(DM_16QAM), "16-QAM") == 0);
	/* the sample period: 10 MHz, 1 Msym/s want 26.7 MS/s: 20 ns; 400 MHz 2 GS/s; 900 MHz not at all */
	CHECK(fabs(dm_period(&s, 0.5e-9) - 20e-9) < 1e-15);
	CHECK(dm_record(&s, 20e-9, NMAX) == NMAX && dm_record(&s, 20e-9, 1000000) > 100000 &&
	    dm_record(&s, 20e-9, 1000000) < 103000);	/* 2000 symbols and the filters' ends, 50 samples each */
	s.fc_hz = 400e6;
	s.rs_hz = 10e6;
	CHECK(fabs(dm_period(&s, 0.5e-9) - 0.5e-9) < 1e-15);
	s.fc_hz = 900e6;
	CHECK(dm_period(&s, 0.5e-9) == 0);

	/* QPSK, the carrier 400 Hz off the setting, timing and phase off: found, EVM well under 1 % */
	rv = run(st, &g, DM_QPSK, 10e6, 1e6, false, false);
	CHECK(rv == 0 && res.err == NULL && res.n >= 1250);
	CHECK(fabs(res.fc_hz - g.fc) < 20 && fabs(res.rs_hz - 1e6) < 1e-3 && fabs(res.sps - 50) < 1e-6);
	CHECK(res.evm_rms < 0.5 && res.evm_peak < 2 && res.mer_db > 45 && res.origin_db < -40);
	CHECK(fabs(res.level_v - 0.1 * sqrt(0.5)) < 0.01);
	for (k = 0, m = 0; k < res.n; k++)	/* every symbol on a corner of the square */
		m += fabsf(fabsf(res.i[k]) - (float)sqrt(0.5)) < 0.02f && fabsf(fabsf(res.q[k]) - (float)sqrt(0.5)) < 0.02f;
	CHECK(m == res.n);
	if (rv == 0)
		printf("demod QPSK: %u symbols, fc %.1f Hz, EVM %.3f %% (peak %.3f), MER %.1f dB\n", res.n, res.fc_hz,
		    res.evm_rms, res.evm_peak, res.mer_db);
	/* the carrier 300 kHz off: auto_fc finds it */
	rv = run(st, &g, DM_QPSK, 10.3e6, 1e6, true, false);
	CHECK(rv == 0 && fabs(res.fc_hz - g.fc) < 20 && res.evm_rms < 0.5);
	/* the symbol rate 0.4 % off: auto_rs */
	g.rs = 1.004e6;
	rv = run(st, &g, DM_QPSK, 10e6, 1e6, true, true);
	CHECK(rv == 0 && fabs(res.rs_hz - g.rs) < 50 && res.evm_rms < 1);
	if (rv == 0)
		printf("demod auto_rs: %.1f sym/s (1004000), EVM %.3f %%\n", res.rs_hz, res.evm_rms);
	/* without auto_rs the timing drifts: worse */
	rv = run(st, &g, DM_QPSK, 10e6, 1e6, true, false);
	CHECK(rv != 0 || res.evm_rms > 5);
	g.rs = 1e6;
	/* noise: 15 dB over 25 MHz, Es/N0 29 dB */
	g.snr_db = 15;
	rv = run(st, &g, DM_QPSK, 10e6, 1e6, true, true);
	CHECK(rv == 0 && fabs(res.mer_db - expect_mer) < 1.5);
	if (rv == 0)
		printf("demod noise: MER %.2f dB (Es/N0 %.2f), EVM %.2f %%\n", res.mer_db, expect_mer, res.evm_rms);
	g.snr_db = 0;
	/* 8 bits at 32 counts a division, the carrier's rms about a division */
	g.vdiv = 0.1 * sqrt(0.5);
	rv = run(st, &g, DM_QPSK, 10e6, 1e6, true, true);
	CHECK(rv == 0 && res.evm_rms < 1.5);
	if (rv == 0)
		printf("demod 8 bits: EVM %.3f %%, MER %.1f dB\n", res.evm_rms, res.mer_db);
	g.vdiv = 0;

	/* the other modulations at 70 MHz, 5 Msym/s, roll-off 0.25, 200 MS/s */
	g.fc = 70.002e6;
	g.rs = 5e6;
	g.alpha = 0.25;
	g.fs = 200e6;
	for (m = 0; m < DM_MODS; m++) {
		g.mod = (enum dm_mod)m;
		g.seed = 10 + m;
		rv = run(st, &g, g.mod, 70e6, 5e6, true, true);
		CHECK(rv == 0 && res.n > 1500 && res.evm_rms < 1 && fabs(res.fc_hz - g.fc) < 100);
		if (rv == 0)
			printf("demod %s: %u symbols, EVM %.3f %%\n", dm_name(g.mod), res.n, res.evm_rms);
		else
			printf("demod %s: %s\n", dm_name(g.mod), res.err);
	}

	/* no result: a short record, no signal, a carrier too low or too high */
	g.mod = DM_QPSK;
	g.n = 1000;
	CHECK(run(st, &g, DM_QPSK, 70e6, 5e6, false, false) != 0 && res.err != NULL && res.n == 0);
	g.n = NMAX;
	memset(rec, 0, sizeof(rec));
	s = (struct dm_setup){ DM_QPSK, 10e6, 1e6, 0.35, false, false };
	CHECK(dm_run(st, &s, rec, NMAX, 50e6, &res) != 0 && strcmp(res.err, "no signal") == 0);
	g.fc = 10e6;
	g.rs = 1e6;
	g.fs = 50e6;
	s.fc_hz = 0.5e6;
	make(&g);
	CHECK(dm_run(st, &s, rec, NMAX, 50e6, &res) != 0);
	s.fc_hz = 24.9e6;
	CHECK(dm_run(st, &s, rec, NMAX, 50e6, &res) != 0);
	dm_free(st);
}
