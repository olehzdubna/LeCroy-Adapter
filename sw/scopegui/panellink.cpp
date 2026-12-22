#include "panellink.h"

#include "../scopepanel/link.h"

PanelLink::PanelLink(QObject *parent) : QObject(parent)
{
	retry.setSingleShot(true);
	retry.setInterval(2000);
	connect(&retry, &QTimer::timeout, this, &PanelLink::open);
	connecting.setSingleShot(true);
	connecting.setInterval(LINK_CONNECT_MS);
	connect(&connecting, &QTimer::timeout, this, [this] {
		if (sock.state() == QAbstractSocket::ConnectedState)
			return;
		sock.abort();
		setState("panel: no answer");
		retry.start();
	});
	connect(&sock, &QTcpSocket::connected, this, [this] {
		linkKeepAlive(sock);
		acc.clear();
		setState("panel: connected, waiting for the panel");
	});
	connect(&sock, &QTcpSocket::disconnected, this, [this] {
		setState("panel: link lost");
		retry.start();
	});
	connect(&sock, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
		if (sock.state() != QAbstractSocket::ConnectedState) {
			setState("panel: " + sock.errorString());
			sock.abort();
			retry.start();
		}
	});
	connect(&sock, &QTcpSocket::readyRead, this, &PanelLink::readLines);
}

// The socket goes after the retry timer (members go in reverse order) and, if connected, emits disconnected on the
// way, whose handler starts that timer: a write into freed memory (glibc: "unaligned fastbin chunk" at exit).
PanelLink::~PanelLink()
{
	sock.disconnect(this);
}

void PanelLink::start(const QString &h, quint16 p)
{
	host = h;
	port = p;
	setState("panel: connecting to " + h);
	open();
}

void PanelLink::open()
{
	sock.connectToHost(host, port);
	connecting.start();
}

void PanelLink::setState(const QString &s)
{
	if (s != st) {
		st = s;
		emit stateChanged(st);
	}
}

void PanelLink::readLines()
{
	int nl;

	acc += sock.readAll();
	while ((nl = int(acc.indexOf('\n'))) >= 0) {
		const QString line = QString::fromLatin1(acc.left(nl)).trimmed();
		const QStringList f = line.split(' ', Qt::SkipEmptyParts);

		acc.remove(0, nl + 1);
		if (f.isEmpty())
			continue;
		if (f[0] == "B" && f.size() >= 3) {
			emit button(f[1].toInt(), f[2] == "1");
		} else if (f[0] == "K" && f.size() >= 3) {
			emit knob(f[1].toInt(), f[2].toInt());
		} else if (f[0] == "LCPANEL" && f.size() >= 4) {
			setState("panel " + f[2] + " " + f[3]);
			emit hello(f[2], f[3].toInt(nullptr, 16));
		} else if (f[0] == "W") {
			setState("panel: " + line.mid(2));
		}
		// H, A (heartbeat, alive) and U (unknown messages) need nothing here
	}
	if (acc.size() > 4096)
		acc.clear();
}
