#include "link.h"

ScopeLink::ScopeLink(QObject *parent) : QObject(parent)
{
	connect(&wave, &QTcpSocket::readyRead, this, &ScopeLink::readWave);
	connect(&cmd, &QTcpSocket::readyRead, this, &ScopeLink::readCmd);
	connect(&wave, &QTcpSocket::connected, this, [this] {
		if (cmd.state() == QAbstractSocket::ConnectedState)
			emit connectionChanged(true, "connected");
	});
	connect(&cmd, &QTcpSocket::connected, this, [this] {
		sendNextCommand();
		if (wave.state() == QAbstractSocket::ConnectedState)
			emit connectionChanged(true, "connected");
	});
	auto lost = [this] {
		pending = false;
		cmdBusy = false;
		emit connectionChanged(false, wave.errorString());
	};
	connect(&wave, &QTcpSocket::disconnected, this, lost);
	connect(&wave, &QTcpSocket::errorOccurred, this, lost);
	connect(&cmd, &QTcpSocket::errorOccurred, this, lost);
}

void ScopeLink::connectTo(const QString &host)
{
	disconnectFrom();
	wave.connectToHost(host, WAVE_PORT);
	cmd.connectToHost(host, CMD_PORT);
}

void ScopeLink::disconnectFrom()
{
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
	wave.write(reinterpret_cast<const char *>(&req), sizeof(req));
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
		int n = int(sizeof(h)) + __builtin_popcount(h.ch_mask) * h.points;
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
			if (q.first == key) {
				q.second = line;
				return;
			}
	queue.append({ key, line });
	sendNextCommand();
}

void ScopeLink::sendNextCommand()
{
	if (cmdBusy || queue.isEmpty() || cmd.state() != QAbstractSocket::ConnectedState)
		return;
	inFlight = queue.takeFirst().second;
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
