// The adapter link (docs/20 §2): wave frames on port 5001 (one request, one frame) and settings as shell commands on
// the script port 5000, one at a time, each answered by ".rc <n>". A newer command with the same key replaces a
// queued one, so turning a knob fast sends only the last value.
#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QTcpSocket>
#include <QTimer>

extern "C" {
#include "wave_proto.h"
}

#define CMD_PORT	5000	// the adapter's script port (sw/net/net.h NET_CMD_PORT)

// TCP keepalive after 2 s of silence, 3 probes 1 s apart: a link whose adapter rebooted or went away ends within
// about 5 s instead of waiting for ever (call when connected)
void linkKeepAlive(QAbstractSocket &s);
// A connect without an answer ends after this: while the adapter reboots, its interface is gone and the kernel's own
// retries grow to half a minute apart
const int LINK_CONNECT_MS = 3000;

class ScopeLink : public QObject {
	Q_OBJECT
public:
	explicit ScopeLink(QObject *parent = nullptr);
	~ScopeLink() override;
	void connectTo(const QString &host);
	void disconnectFrom();
	bool isConnected() const;
	// a frame request (call after frameReceived, or to start)
	void request(const struct wave_req &req);
	bool waiting() const { return pending; }
	// a shell command; key: replaces a queued command with the same key ("" never does)
	void command(const QString &line, const QString &key = QString());
	// one that only asks and changes nothing: it does not count in commandsOut()
	void ask(const QString &line);
	// commands that wait or have no answer yet: a frame asked for now can be from before them
	bool commandsOut() const;

signals:
	void frameReceived(const QByteArray &frame);	// header + data
	void commandDone(const QString &line, int rc, const QString &output);
	void connectionChanged(bool up, const QString &why);

private:
	void sendNextCommand();
	void readWave();
	void readCmd();

	QTcpSocket wave, cmd;
	QTimer connecting;			// LINK_CONNECT_MS
	QByteArray wbuf, cbuf;
	bool pending = false;
	struct Cmd {
		QString key, line;
		bool ask;
	};
	QList<Cmd> queue;
	QString inFlight, outAcc;
	bool cmdBusy = false, askBusy = false;	// a command without its answer; and it only asks
};
