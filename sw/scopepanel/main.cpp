// scopepanel: desktop mock-up of the 93xx front panel and screen (docs/20)
#include <QApplication>
#include <QTimer>

#include "mainwindow.h"

int main(int argc, char **argv)
{
	QApplication app(argc, argv);

	app.setStyleSheet(
	    "QMainWindow, QWidget { background: #3a3d42; color: #e8e8e8; }"
	    "QGroupBox { border: 1px solid #6a6e75; border-radius: 4px; margin-top: 14px; font-weight: bold; }"
	    "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 3px; }"
	    "QPushButton { background: #d8d8d0; color: #202020; border: 1px solid #202020; border-radius: 3px;"
	    "  padding: 4px 6px; font-size: 10px; }"
	    "QPushButton:pressed { background: #9a9a92; }"
	    "QLineEdit { background: #202225; border: 1px solid #6a6e75; padding: 2px; }"
	    "QDial { background: #2a2c30; }");
	MainWindow w;
	QStringList a = app.arguments();
	int i;

	if (a.contains("--live"))
		w.connectLive();
	w.show();
	// --events "TIME/DIV:+2;CHANNEL 1;LEVEL:-3": keys and knob turns at 1.5 s (for scripted checks)
	if ((i = int(a.indexOf("--events"))) > 0 && i + 1 < a.size()) {
		QString ev = a[i + 1];

		QTimer::singleShot(1500, &w, [&w, ev] {
			for (const QString &e : ev.split(';', Qt::SkipEmptyParts)) {
				if (e.contains(':'))
					w.knob(e.section(':', 0, 0), e.section(':', 1).toInt());
				else
					w.key(e);
			}
		});
	}
	// --shot file.png [--ms N]: grab the window after N ms (default 1500) and quit (QT_QPA_PLATFORM=offscreen works)
	if ((i = int(a.indexOf("--shot"))) > 0 && i + 1 < a.size()) {
		int ms = a.contains("--ms") ? a.value(a.indexOf("--ms") + 1).toInt() : 1500;
		QString f = a[i + 1];

		QTimer::singleShot(ms, &w, [&w, f] {
			w.grab().save(f);
			QApplication::quit();
		});
	}
	return app.exec();
}
