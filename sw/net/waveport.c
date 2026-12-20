/*
 * Wave port (docs/20 §2): binary display frames for a client such as sw/scopepanel. One client at a time; for
 * every struct wave_req it reads, the application's frame function builds a struct wave_hdr plus the samples and
 * the whole frame goes back. A bad request closes the connection.
 */
#include <unistd.h>

#include "net.h"

static net_wave_fn frame_fn;
static uint8_t frame[sizeof(struct wave_hdr) + 4 * WAVE_POINTS_MAX];

static bool read_all(int s, void *p, size_t n)
{
	uint8_t *b = p;
	ssize_t k;

	while (n > 0) {
		k = read(s, b, n);
		if (k <= 0)
			return false;
		b += k;
		n -= (size_t)k;
	}
	return true;
}

static bool write_all(int s, const void *p, size_t n)
{
	const uint8_t *b = p;
	ssize_t k;

	while (n > 0) {
		k = write(s, b, n);
		if (k <= 0)
			return false;
		b += k;
		n -= (size_t)k;
	}
	return true;
}

static void serve(int s)
{
	struct wave_req req;
	uint32_t seq = 0;
	size_t n;

	while (read_all(s, &req, sizeof(req))) {
		if (req.magic != WAVE_REQ_MAGIC || req.version != WAVE_VERSION)
			break;
		n = frame_fn(&req, seq++, frame, sizeof(frame));
		if (n < sizeof(struct wave_hdr) || !write_all(s, frame, n))
			break;
	}
	close(s);
}

int net_wave_start(uint16_t port, net_wave_fn fn)
{
	frame_fn = fn;
	return net_tcp_server("WAVE", port, 1, 110, false, 1, serve);
}
