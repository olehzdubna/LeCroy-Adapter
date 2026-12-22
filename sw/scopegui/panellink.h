// The adapter's panel port (sw/net/net.h NET_PANEL_PORT, docs/20 §7): the front panel's keys and knobs as text
// lines over the USB link. Reconnects every 2 s while the adapter is away.
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTcpSocket>
#include <QTimer>

#define PANEL_PORT	5002

class PanelLink : public QObject {
	Q_OBJECT
public:
	explicit PanelLink(QObject *parent = nullptr);
	~PanelLink() override;
	void start(const QString &host, quint16 port = PANEL_PORT);
	QString state() const { return st; }	// for the screen: "panel lc584 0c", "panel: waiting ...", ...

signals:
	void hello(const QString &model, int version);
	void button(int code, bool pressed);
	void knob(int code, int delta);
	void stateChanged(const QString &text);

private:
	void open();
	void readLines();
	void setState(const QString &s);

	QTcpSocket sock;
	QTimer retry, connecting;
	QString host;
	quint16 port = PANEL_PORT;
	QByteArray acc;
	QString st;
};
