#include "link.h"

#include <algorithm>

#ifdef __linux__
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#endif

void linkKeepAlive(QAbstractSocket &s)
{
	s.setSocketOption(QAbstractSocket::KeepAliveOption, 1);
#ifdef __linux__
	const int fd = int(s.socketDescriptor()), idle = 2, intvl = 1, cnt = 3;

	if (fd >= 0) {
		setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
		setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
		setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
	}
#endif
}

ScopeLink::ScopeLink(QObject *parent) : QObject(parent)
{
	connecting.setSingleShot(true);
	connecting.setInterval(LINK_CONNECT_MS);
	connect(&connecting, &QTimer::timeout, this, [this] {
		if (isConnected())
			return;
		disconnectFrom();
		emit connectionChanged(false, "no answer");
	});
	connect(&wave, &QTcpSocket::readyRead, this, &ScopeLink::readWave);
	connect(&cmd, &QTcpSocket::readyRead, this, &ScopeLink::readCmd);
	connect(&wave, &QTcpSocket::connected, this, [this] {
		linkKeepAlive(wave);
		if (cmd.state() == QAbstractSocket::ConnectedState)
			emit connectionChanged(true, "connected");
	});
	connect(&cmd, &QTcpSocket::connected, this, [this] {
		linkKeepAlive(cmd);
		sendNextCommand();
		if (wave.state() == QAbstractSocket::ConnectedState)
			emit connectionChanged(true, "connected");
	});
	auto lost = [this](QTcpSocket *s) {
		return [this, s] {
			pending = false;
			cmdBusy = false;
			emit connectionChanged(false, (s == &wave ? "wave port: " : "command port: ") + s->errorString());
		};
	};
	connect(&wave, &QTcpSocket::disconnected, this, lost(&wave));
	connect(&cmd, &QTcpSocket::disconnected, this, lost(&cmd));
	connect(&wave, &QTcpSocket::errorOccurred, this, lost(&wave));
	connect(&cmd, &QTcpSocket::errorOccurred, this, lost(&cmd));
}

// A socket destroyed while connected closes and emits disconnected: its handlers here would run on members already
// destroyed (they go in reverse order) and call out of a half-destroyed object. Cut them first.
ScopeLink::~ScopeLink()
{
	wave.disconnect(this);
	cmd.disconnect(this);
}

void ScopeLink::connectTo(const QString &host)
{
	disconnectFrom();
	wave.connectToHost(host, WAVE_PORT);
	cmd.connectToHost(host, CMD_PORT);
	connecting.start();
}

void ScopeLink::disconnectFrom()
{
	connecting.stop();
	wave.abort();
	cmd.abort();
	wbuf.clear();
	cbuf.clear();
	queue.clear();
	pending = false;
	cmdBusy = false;
}

bool ScopeLink::isConnected() const
{
	return wave.state() == QAbstractSocket::ConnectedState && cmd.state() == QAbstractSocket::ConnectedState;
}

void ScopeLink::request(const struct wave_req &req)
{
	if (pending || wave.state() != QAbstractSocket::ConnectedState)
		return;
	pending = true;
	wave.write(reinterpret_cast<const char *>(&req), qint64(wave_req_size(&req)));
}

void ScopeLink::readWave()
{
	wbuf += wave.readAll();
	while (wbuf.size() >= int(sizeof(struct wave_hdr))) {
		struct wave_hdr h;

		memcpy(&h, wbuf.constData(), sizeof(h));
		if (h.magic != WAVE_HDR_MAGIC || h.hdr_bytes != sizeof(h)) {
			emit connectionChanged(false, "bad frame from the wave port");
			wave.abort();
			return;
		}
		const size_t size = wave_frame_size(&h);
		if (size > WAVE_FRAME_MAX) {
			emit connectionChanged(false, "a frame of nonsense from the wave port");
			wave.abort();
			return;
		}
		const int n = int(size);
		if (wbuf.size() < n)
			return;
		QByteArray f = wbuf.left(n);
		wbuf.remove(0, n);
		pending = false;
		emit frameReceived(f);
	}
}

void ScopeLink::command(const QString &line, const QString &key)
{
	if (!key.isEmpty())
		for (auto &q : queue)
			if (q.key == key) {
				q.line = line;
				return;
			}
	queue.append({ key, line, false });
	sendNextCommand();
}

void ScopeLink::ask(const QString &line)
{
	queue.append({ QString(), line, true });
	sendNextCommand();
}

bool ScopeLink::commandsOut() const
{
	return (cmdBusy && !askBusy) || std::any_of(queue.begin(), queue.end(), [](const Cmd &c) { return !c.ask; });
}

void ScopeLink::sendNextCommand()
{
	if (cmdBusy || queue.isEmpty() || cmd.state() != QAbstractSocket::ConnectedState)
		return;
	askBusy = queue.first().ask;
	inFlight = queue.takeFirst().line;
	outAcc.clear();
	cmdBusy = true;
	cmd.write((inFlight + "\n").toUtf8());
}

void ScopeLink::readCmd()
{
	cbuf += cmd.readAll();
	int nl;

	while ((nl = cbuf.indexOf('\n')) >= 0) {
		QString l = QString::fromUtf8(cbuf.left(nl));
		cbuf.remove(0, nl + 1);
		if (l.startsWith(".rc ")) {
			cmdBusy = false;
			emit commandDone(inFlight, l.mid(4).toInt(), outAcc);
			sendNextCommand();
		} else {
			outAcc += l + "\n";
		}
	}
}
