// Demodulation (docs/23): the menus, the records and their way through sw/math/demod.c.
#include "scope.h"

#include <algorithm>
#include <cmath>

static const double kRollOffs[] = { 0.2, 0.22, 0.25, 0.3, 0.35, 0.4, 0.5 };
static const int kRollOffCount = int(sizeof(kRollOffs) / sizeof(kRollOffs[0]));

// a value and its knob step: the step cycles from the value's decade down four decades
static double nextStep(double v, double step)
{
	const double top = std::pow(10.0, std::floor(std::log10(v)));

	step /= 10;
	return step < top / 1e4 * 0.999 ? top : step;
}

// the digits that show the step: 10.0004 MHz at 100 Hz
static QString stepValue(double v, double step, const QString &unit)
{
	const int d = int(std::floor(std::log10(v)) - std::floor(std::log10(step))) + 1;

	return lcEng(v, unit, std::max(3, d)) + "\nby " + lcEng(step, unit);
}

void Scope::demodMenus(LcGroup &g)
{
	LcMenu *m = g.slot;

	g.name = "DEMODULATION";
	m[0].title = "demodulate";
	m[0].items = QStringList{ "Off", "On" };
	m[0].sel = dmOn ? 1 : 0;
	m[0].press = [this] { setDemod(!dmOn); };
	m[1].title = "source";
	m[1].value = QString("Channel %1").arg(dmSrc + 1);
	m[1].press = [this] {
		dmSrc = (dmSrc + 1) % UI_CHANNELS;
		demodChanged();
	};
	m[2].title = "modulation";
	m[2].value = dm_name(dms.mod);
	m[2].press = [this] {
		dms.mod = static_cast<enum dm_mod>((dms.mod + 1) % DM_MODS);
		demodChanged();
	};
	m[3].title = "roll-off";
	m[3].value = QString::number(dms.alpha, 'f', 2);
	m[3].press = [this] {
		int k = 0;

		while (k < kRollOffCount && kRollOffs[k] <= dms.alpha + 1e-9)
			k++;
		dms.alpha = kRollOffs[k % kRollOffCount];
		demodChanged();
	};
	m[4].title = "find carrier";
	m[4].items = QStringList{ "Off", "On" };
	m[4].sel = dms.auto_fc ? 1 : 0;
	m[4].press = [this] {
		dms.auto_fc = !dms.auto_fc;
		demodChanged();
	};
	demodStepMenu(m[5], "carrier", dms.fc_hz, dmFcStep, "Hz", 1e9);
	demodStepMenu(m[6], "symbol rate", dms.rs_hz, dmRsStep, "Bd", 500e6);
}

// a value the menu knob sets in steps; a press: the next step down
void Scope::demodStepMenu(LcMenu &m, const char *title, double &v, double &step, const char *unit, double max)
{
	m.title = title;
	m.value = stepValue(v, step, unit);
	m.press = [&v, &step] { step = nextStep(v, step); };
	m.turn = [this, &v, &step, max](int d) {
		v = qBound(step, v + d * step, max);
		demodChanged();
	};
}

void Scope::setDemod(bool on)
{
	dmOn = on;
	dmPeriod = 0;
	demodChanged();
	if (!on)		// the time base the screen had
		ui_changed(u, UI_CHG_TIMEBASE, 0);
}

// a setting changed: the symbols kept are of the old one
void Scope::demodChanged()
{
	// the simulated transmitter follows, as the other settings: the carrier 0.04 % off, for "find carrier"
	wave_sim_mod(sim, dms.mod, dms.fc_hz * 1.0004, dms.rs_hz, dms.alpha, 0.2);
	dmTrail.clear();
	dmRes->n = 0;
	dmRes->err = nullptr;
	dmNote = "waiting for a record";
}

// a full-rate record of the source: its sample period and length from the setup (dm_period, dm_record)
bool Scope::demodRequest(struct wave_req *req)
{
	const double p = dm_period(&dms, u->sample_min_ns * 1e-9);
	unsigned n;

	if (u->s.trig_mode == UI_TRIG_STOP)
		return false;
	if (p <= 0) {
		dmNote = QString("carrier + bandwidth above %1").arg(lcEng(1e9 / u->sample_min_ns / 2.5, "Hz"));
		return false;
	}
	n = dm_record(&dms, p, WAVE_POINTS_LONG);
	if (p != dmPeriod || n != dmPoints) {
		dmPeriod = p;
		dmPoints = n;
		sendTimebase(p * 1e9, n, false);
	}
	wave_req_init(req);
	req->flags = WAVE_REQ_FORCE;
	req->timeout_ms = 100;
	req->points = uint16_t(n);
	req->ch_mask = uint8_t(1u << dmSrc);
	req->trig_pct = 50;
	return true;
}

void Scope::demodFrame(const struct wave_hdr *h, const int8_t *data)
{
	const int c = dmSrc;
	QElapsedTimer t;
	unsigned clip = 0;

	// a frame from before the setup or time base changed: the next one
	if (!dmOn || !(h->status & (WAVE_ST_AUTO | WAVE_ST_TRIGGERED)) || !(h->ch_mask & (1u << c)) ||
	    h->points != dmPoints || std::fabs(h->sample_ns - dmPeriod * 1e9) > 1e-6 * h->sample_ns)
		return;
	data += size_t(wave_ch_count(uint8_t(h->ch_mask & ((1u << c) - 1)))) * h->points;
	const double cpd = h->ch[c].counts_per_div > 0 ? h->ch[c].counts_per_div : UI_COUNTS_PER_DIV;
	const double vdiv = (h->ch[c].volts_per_div > 0 ? double(h->ch[c].volts_per_div) : ui_vdiv_bnc(&u->s.ch[c])) *
	    ui_atten(&u->s.ch[c]);

	dmVolts.resize(h->points);
	for (unsigned i = 0; i < h->points; i++) {
		dmVolts[i] = float(data[i] / cpd * vdiv);	// the offset goes with the mean
		clip += data[i] == INT8_MAX || data[i] == INT8_MIN;
	}
	t.start();
	dm_run(dmSt, &dms, dmVolts.data(), h->points, 1e9 / h->sample_ns, dmRes.get());
	dmMs = double(t.nsecsElapsed()) / 1e6;
	dmClip = clip;
	dmFrames++;
	if (dmRes->n == 0) {
		dmNote = QString::fromLatin1(dmRes->err != nullptr ? dmRes->err : "no symbols");
		return;
	}
	dmNote.clear();
	std::vector<float> v(2 * size_t(dmRes->n));
	for (unsigned i = 0; i < dmRes->n; i++) {
		v[2 * i] = dmRes->i[i];
		v[2 * i + 1] = dmRes->q[i];
	}
	dmTrail.push_back(std::move(v));
	while (dmTrail.size() > 8)
		dmTrail.pop_front();
}
