/*
 * Rev C/D GPMC adapter board (docs/12 §3-5). All timing values from docs/12 §3.1, GPMC_FCLK = 100 MHz
 * (10 ns per tick); they are the ones the netlist simulation (hw/lc584gpmc_revD/sim.py) passes with.
 * [verify on hardware with the logic analyser]
 */
#include <errno.h>
#include <string.h>

#include <rtems.h>
#include <rtems/bspIo.h>
#include <rtems/counter.h>

#include "adapter.h"
#include "am335x.h"
#include "edma.h"
#include "gpio.h"

#define GPMC			0x50000000u
#define GPMC_SYSCONFIG		0x010
#define GPMC_TIMEOUT_CONTROL	0x040
#define GPMC_ERR_ADDRESS	0x044
#define GPMC_ERR_TYPE		0x048
#define GPMC_CONFIG		0x050
#define   CONFIG_WAIT0_ACTIVE_HIGH	(1u << 8)
#define GPMC_CS(cs, n)		(0x060 + 0x30 * (cs) + 4 * ((n) - 1))	/* GPMC_CONFIGn_cs */

#define C1_WAITREAD		(1u << 22)
#define C1_WAITWRITE		(1u << 21)
#define C1_16BIT		(1u << 12)
#define C1_GRAN2		(1u << 4)	/* TIMEPARAGRANULARITY: every time field x 2 */
#define C1_ADMUX		(2u << 8)
#define C6_C2C_SAMECS		(1u << 7)
#define C6_C2C_DIFFCS		(1u << 6)
#define C7_CSVALID		(1u << 6)
#define C7_16MB			(0xfu << 8)

#define CM_PER_GPMC_CLKCTRL	0x030

/* pad config: mode | 0x08 pull off | 0x10 pull up | 0x20 receiver on */
#define PAD_OUT(mode)		(0x08u | (mode))
#define PAD_IN(mode)		(0x28u | (mode))
#define PAD_IN_PU(mode)		(0x30u | (mode))
#define PAD_OUT_PU(mode)	(0x10u | (mode))

static const struct { uint16_t off; uint8_t val; } pads[] = {
	/* gpmc_ad0..15 (P8_25,24,5,6,23,22,3,4 / 19,13,14,17,12,11,16,15): eMMC lines, see docs/12 §5 */
	{ 0x800, PAD_IN(0) }, { 0x804, PAD_IN(0) }, { 0x808, PAD_IN(0) }, { 0x80c, PAD_IN(0) },
	{ 0x810, PAD_IN(0) }, { 0x814, PAD_IN(0) }, { 0x818, PAD_IN(0) }, { 0x81c, PAD_IN(0) },
	{ 0x820, PAD_IN(0) }, { 0x824, PAD_IN(0) }, { 0x828, PAD_IN(0) }, { 0x82c, PAD_IN(0) },
	{ 0x830, PAD_IN(0) }, { 0x834, PAD_IN(0) }, { 0x838, PAD_IN(0) }, { 0x83c, PAD_IN(0) },
	{ 0x840, PAD_OUT(7) },		/* P9_15 gpmc_a0 -> gpio1_16 BUSEN */
	{ 0x844, PAD_OUT(0) },		/* P9_23 gpmc_a1 = CS5 RS */
	{ 0x848, PAD_OUT(6) },		/* P9_14 gpmc_a2 -> ehrpwm1A CK4M */
	{ 0x870, 0x20 },		/* P9_11 gpmc_wait0, pull-down: no adapter = never busy */
	{ 0x874, PAD_OUT(2) },		/* P9_13 gpmc_wpn -> gpmc_csn5 */
	{ 0x878, PAD_OUT(0) },		/* P9_12 gpmc_be1n */
	{ 0x87c, PAD_OUT(0) },		/* P8_26 gpmc_csn0 */
	{ 0x890, PAD_OUT(0) },		/* P8_7 gpmc_advn_ale */
	{ 0x894, PAD_OUT(0) },		/* P8_8 gpmc_oen_ren */
	{ 0x898, PAD_OUT(0) },		/* P8_10 gpmc_wen */
	{ 0x89c, PAD_OUT(0) },		/* P8_9 gpmc_be0n_cle */
	{ 0x950, PAD_IN_PU(0) },	/* P9_22 spi0_sclk -SCKD (receiver on for McSPI) */
	{ 0x954, PAD_IN_PU(0) },	/* P9_21 spi0_d0 SDRD */
	{ 0x958, PAD_OUT_PU(0) },	/* P9_18 spi0_d1 SDWD */
	{ 0x95c, PAD_OUT_PU(0) },	/* P9_17 spi0_cs0 -SFPR */
	{ 0x984, PAD_IN(7) },		/* P9_24 uart1_txd -> gpio0_15 _ITMB */
	{ 0x980, PAD_IN(7) },		/* P9_26 uart1_rxd -> gpio0_14 _INT4 */
	{ 0x9a4, PAD_OUT_PU(7) },	/* P9_27 mcasp0_fsr -> gpio3_19 -CPFP */
	{ 0x998, PAD_IN_PU(7) },	/* P9_30 mcasp0_axr0 -> gpio3_16 -FPCP */
	{ 0x9b4, PAD_IN(7) },		/* P9_41 xdma_event_intr1 -> gpio0_20 SDRA (PRU option) */
	{ 0x9a8, PAD_IN(7) },		/* P9_41 second ball mcasp0_axr1 -> gpio3_20, input */
	{ 0x964, PAD_IN(7) },		/* P9_42 ecap0_in_pwm0_out -> gpio0_7 _FAST */
	{ 0x9a0, PAD_IN(7) },		/* P9_42 second ball mcasp0_aclkr -> gpio3_18, input */
};

static void gpmc_cs_setup(int cs, uint32_t base, const uint32_t cfg[6])
{
	int n;

	amx_write(GPMC + GPMC_CS(cs, 7), 0);			/* CS invalid while changing */
	for (n = 1; n <= 6; n++)
		amx_write(GPMC + GPMC_CS(cs, n), cfg[n - 1]);
	amx_write(GPMC + GPMC_CS(cs, 7), C7_CSVALID | C7_16MB | (base >> 24));
}

/* CS0 backplane: wait monitoring, write data held, CS0 >= 60 ns after WE (docs/12 §3.1) */
static const uint32_t cs0_wait[6] = {
	C1_WAITREAD | C1_WAITWRITE | C1_16BIT | C1_ADMUX,
	(25u << 16) | (18u << 8) | 0,			/* CSWROFF CSRDOFF CSON */
	(2u << 16) | (2u << 8) | 0,			/* ADVWROFF ADVRDOFF ADVON */
	(18u << 24) | (6u << 16) | (18u << 8) | 6u,	/* WEOFF WEON OEOFF OEON */
	(16u << 16) | (25u << 8) | 18u,			/* RDACCESS WRCYCLE RDCYCLE */
	/* WRACCESS = RDACCESS: WAIT sampled from 160 ns for writes too, as sim.py assumes */
	(16u << 24) | (5u << 16) | C6_C2C_SAMECS | C6_C2C_DIFFCS,	/* | cs0_gap << 8 */
};
static unsigned cs0_gap = 10;		/* GPMC_FCLK between two cycles, CYCLE2CYCLEDELAY (docs/12 §11.39) */

static void cs0_setup(void)
{
	uint32_t cfg[6];

	memcpy(cfg, cs0_wait, sizeof(cfg));
	cfg[5] |= cs0_gap << 8;
	gpmc_cs_setup(0, ADAPTER_CS0, cfg);
}

int adapter_init(void)
{
	/* CS5 registers: no wait */
	static const uint32_t cs5[6] = {
		C1_16BIT | C1_ADMUX,
		(14u << 16) | (14u << 8) | 0,
		(2u << 16) | (2u << 8) | 0,
		(12u << 24) | (6u << 16) | (14u << 8) | 6u,
		(12u << 16) | (15u << 8) | 15u,
		(12u << 24) | (5u << 16) | (15u << 8) | C6_C2C_SAMECS | C6_C2C_DIFFCS,
	};
	size_t i;
	int rv;

	rv = gpio_init();
	if (rv != 0)
		return rv;
	gpio_output(PIN_BUSEN, false);			/* before the pad switches to GPIO */
	gpio_output(PIN_CPFP_N, true);
	gpio_input(PIN_FPCP_N);
	gpio_input(PIN_ITMB);
	gpio_input(PIN_INT4);
	for (i = 0; i < sizeof(pads) / sizeof(pads[0]); i++)
		amx_write(AMX_CTRL + pads[i].off, pads[i].val);

	rv = amx_module_enable(AMX_CM_PER + CM_PER_GPMC_CLKCTRL);
	if (rv != 0)
		return rv;
	amx_write(GPMC + GPMC_CONFIG, CONFIG_WAIT0_ACTIVE_HIGH);	/* BUSY = 1 stalls */
	/*
	 * GPMC time-out off. Its counter runs from the start of the access and stops at 511 GPMC_FCLK
	 * = 5.11 us, before the adapter's 8 us BERR timeout (U12 Q7) ends a dead cycle, so every silent
	 * probe would raise an interconnect error (abort). U12 bounds BUSY instead, and the WAIT0
	 * pull-down keeps a BBB without the adapter from stalling. (docs/12 §3.1 note)
	 */
	amx_write(GPMC + GPMC_TIMEOUT_CONTROL, 0);
	cs0_setup();
	gpmc_cs_setup(5, ADAPTER_CS5, cs5);
	adapter_dma(1);				/* without it the processor reads */
	return 0;
}

int adapter_read_fixed(unsigned ns)
{
	unsigned n = (ns + 19) / 20;	/* 20 ns ticks with C1_GRAN2 */
	uint32_t cfg[6];

	if (ns == 0) {
		cs0_setup();
		return 0;
	}
	if (n < 8 || n > 30)
		return -EINVAL;
	/* writes as cs0_wait, halved and rounded up; reads without WAIT, data sampled at RDACCESS */
	cfg[0] = C1_WAITWRITE | C1_16BIT | C1_ADMUX | C1_GRAN2;
	cfg[1] = (13u << 16) | ((n + 1) << 8) | 0;
	cfg[2] = (1u << 16) | (1u << 8) | 0;
	cfg[3] = (9u << 24) | (3u << 16) | ((n + 1) << 8) | 3u;
	cfg[4] = (n << 16) | (13u << 8) | (n + 1);
	cfg[5] = (8u << 24) | (3u << 16) | (8u << 8) | C6_C2C_SAMECS | C6_C2C_DIFFCS;
	gpmc_cs_setup(0, ADAPTER_CS0, cfg);
	return (int)(n * 20);
}

int adapter_gap(unsigned ns)
{
	const unsigned n = (ns + 9) / 10;

	if (ns != 0) {
		if (n < 7 || n > 15)
			return -EINVAL;
		cs0_gap = n;
		(void)*(volatile uint16_t *)ADAPTER_CS5;	/* the GPMC's posted writes are done */
		cs0_setup();
	}
	return (int)(cs0_gap * 10);
}

void adapter_gpmc_timeout(bool on)
{
	amx_write(GPMC + GPMC_TIMEOUT_CONTROL, on ? (511u << 4) | 1u : 0);
}

#define PIN_CS0_N		GPIO_PIN(1, 29)	/* P8_26 */
#define PIN_WE_N		GPIO_PIN(2, 4)	/* P8_10 */
#define PIN_WAIT0		GPIO_PIN(0, 30)	/* P9_11 */
#define SILENT_MAX_NS		20000u		/* rev C ends a cycle after 8 us */

/* WAIT0, CS0 and WE to the GPIOs or back to the GPMC */
static void silent_pads(bool gpio)
{
	amx_write(AMX_CTRL + 0x870, gpio ? 0x27 : 0x20);
	amx_write(AMX_CTRL + 0x87c, PAD_OUT(gpio ? 7 : 0));
	amx_write(AMX_CTRL + 0x898, PAD_OUT(gpio ? 7 : 0));
	amx_read(AMX_CTRL + 0x898);				/* they are there now */
}

int adapter_silent_cycle(void)
{
	rtems_interrupt_level level;
	uint64_t t0, ns = 0;
	bool rose, busy;

	(void)*(volatile uint16_t *)ADAPTER_CS5;		/* the GPMC's posted writes are done */
	gpio_output(PIN_CS0_N, true);
	gpio_output(PIN_WE_N, true);
	gpio_input(PIN_WAIT0);
	silent_pads(true);

	rtems_interrupt_disable(level);
	gpio_set(PIN_CS0_N, false);
	gpio_set(PIN_WE_N, false);
	gpio_get(PIN_WE_N);
	t0 = rtems_clock_get_uptime_nanoseconds();	/* not rtems_counter_read(): this BSP's only counts its calls */
	rose = busy = gpio_get(PIN_WAIT0);
	while (busy && ns < SILENT_MAX_NS) {
		busy = gpio_get(PIN_WAIT0);
		ns = rtems_clock_get_uptime_nanoseconds() - t0;
	}
	gpio_set(PIN_WE_N, true);
	gpio_set(PIN_CS0_N, true);
	gpio_get(PIN_CS0_N);
	rtems_interrupt_enable(level);

	rtems_counter_delay_nanoseconds(500);
	silent_pads(false);
	return !rose ? -ENODEV : busy ? -ETIMEDOUT : (int)ns;
}

uint32_t adapter_gpmc_error(uint32_t *addr)
{
	uint32_t type = amx_read(GPMC + GPMC_ERR_TYPE);

	if (addr != NULL)
		*addr = amx_read(GPMC + GPMC_ERR_ADDRESS);
	amx_write(GPMC + GPMC_ERR_TYPE, 0);
	return type & 1u;					/* ERRORVALID */
}

/* bus_port */

#define CS0_8(off)	(*(volatile uint8_t *)(ADAPTER_CS0 + (off)))
#define CS0_16(off)	(*(volatile uint16_t *)(ADAPTER_CS0 + (off)))
#define CS5_16(off)	(*(volatile uint16_t *)(ADAPTER_CS5 + (off)))

static void page_write(void *ctx, uint16_t page)
{
	(void)ctx;
	CS5_16(0) = page;
}

static void ctrl_write(void *ctx, uint16_t ctrl)
{
	(void)ctx;
	CS5_16(ADAPTER_CS5_RS1) = ctrl;
}

static uint8_t status_read(void *ctx)
{
	(void)ctx;
	return CS5_16(0) & 0xff;
}

static uint8_t rd8(void *ctx, uint32_t off)
{
	(void)ctx;
	return CS0_8(off);
}

/*
 * U7/U8 put AD7..0 on BD15..8, so byte addresses match the 68k (even byte = BD15..8) and a halfword arrives
 * byte-swapped: the 68k high byte is the GPMC low byte. Swap here so the bus layer sees 68k values
 * (BBB 2026-11-14: rb 0x02C0_0010 = 0b, rh = 000b).
 */
static uint16_t rd16(void *ctx, uint32_t off)
{
	(void)ctx;
	return __builtin_bswap16(CS0_16(off));
}

/* two words a register, each swapped as in rd16(); an LDM of Device memory is that many cycles in the order of the addresses */
#define LDM_CASE(k, list, swap)							\
	case k:									\
		__asm__ volatile ("ldmia %0, {" list "}\n" swap "stmia %1, {" list "}" \
		    : : "r" (from), "r" (w)					\
		    : "r3", "r4", "r5", "r6", "r8", "r9", "r10", "r12", "memory"); \
		break
#define SWAP(r)		"rev16 " r ", " r "\n"

static void rd16_words(void *ctx, uint32_t off, uint16_t *buf, unsigned words)
{
	const volatile uint32_t *from = (const volatile uint32_t *)(ADAPTER_CS0 + off);
	uint32_t w[8];

	(void)ctx;
	switch (words) {
	LDM_CASE(2, "r3", SWAP("r3"));
	LDM_CASE(4, "r3, r4", SWAP("r3") SWAP("r4"));
	LDM_CASE(8, "r3, r4, r5, r6", SWAP("r3") SWAP("r4") SWAP("r5") SWAP("r6"));
	LDM_CASE(16, "r3, r4, r5, r6, r8, r9, r10, r12", SWAP("r3") SWAP("r4") SWAP("r5") SWAP("r6") SWAP("r8") SWAP("r9")
	    SWAP("r10") SWAP("r12"));
	default:
		return;
	}
	memcpy(buf, w, 2 * words);
}
#undef LDM_CASE
#undef SWAP

static void wr8(void *ctx, uint32_t off, uint8_t val)
{
	(void)ctx;
	CS0_8(off) = val;
}

static void wr16(void *ctx, uint32_t off, uint16_t val)
{
	(void)ctx;
	CS0_16(off) = __builtin_bswap16(val);
}

static void busen(void *ctx, bool on)
{
	(void)ctx;
	__asm__ volatile ("dsb" ::: "memory");		/* posted CS5 writes land first */
	gpio_set(PIN_BUSEN, on);
}

static uint64_t now_ns(void *ctx)
{
	(void)ctx;
	return rtems_clock_get_uptime_nanoseconds();
}

static int read_fixed(void *ctx, unsigned ns)
{
	int rv;

	(void)ctx;
	__asm__ volatile ("dsb" ::: "memory");		/* posted CS0 writes finish with the old timing */
	rv = adapter_read_fixed(ns);
	__asm__ volatile ("dsb" ::: "memory");
	return rv;
}

/* reads by the DMA controller go through uncached memory: DMA_MAX samples at most, 5 ms */
#define DMA_MAX			8192u
static uint8_t *dma_buf;
static bool dma_on;

int adapter_dma(int on)
{
	if (on > 0 && dma_buf == NULL)
		dma_buf = rtems_cache_coherent_allocate(DMA_MAX, 64, 0);
	if (on >= 0)
		dma_on = on > 0 && dma_buf != NULL && edma_init() == 0;
	return dma_on;
}

static int rd_high(void *ctx, uint32_t off, uint32_t stride, uint8_t *buf, size_t n)
{
	size_t i, k;
	int rv;

	(void)ctx;
	if (!dma_on || stride > 32767)
		return -ENODEV;
	for (i = 0; i < n; i += k) {
		k = n - i < DMA_MAX ? n - i : DMA_MAX;
		/* the even byte: AD7..0 of the GPMC are BD15..8 */
		rv = edma_read(ADAPTER_CS0 + off + stride * i, dma_buf, 1, (int)stride, k);
		if (rv != 0) {
			dma_on = false;
			printk("adapter: reads by DMA failed (%d), by the processor from here on\n", rv);
			return rv == -ENODEV && i > 0 ? -EIO : rv;
		}
		memcpy(buf + i, dma_buf, k);
	}
	return 0;
}

static const struct bus_port port = {
	page_write, ctrl_write, status_read, rd8, rd16, wr8, wr16, busen, now_ns, read_fixed, rd16_words, rd_high, NULL,
};

const struct bus_port *adapter_bus_port(void)
{
	return &port;
}
