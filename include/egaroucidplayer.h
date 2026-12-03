#pragma once
// Nur Desktop: steuert "Egaroucid for Console" (Takuto Yamana, GPL-3.0) als Gegner ueber GTP
// (Go Text Protocol, Programm mit -gtp gestartet). Das Programm wird nicht mitgeliefert, sondern
// im Projektordner gesucht (Ordner Egaroucid_*, Datei Egaroucid_for_Console*).
//
// Fuer jeden Zug wird die ganze Partie neu uebertragen (clear_board, play ..., genmove) - so bleibt
// Egaroucid immer synchron, egal was vorher passiert ist. Unklare Details der GTP-Umsetzung
// (Zeilenzaehlung von oben/unten, explizites Passen) werden beim ersten Fehler automatisch erkannt.

#include <QObject>
#include <QString>
#include <QStringList>
#include <utility>
#include <vector>

class QProcess;
class QTimer;

class EgaroucidPlayer : public QObject
{
	Q_OBJECT

public:
	using Moves = std::vector<std::pair<bool, int>>; // (Schwarz?, Feldindex x*8+y) seit der Grundstellung

	explicit EgaroucidPlayer(QObject* parent = nullptr);
	~EgaroucidPlayer() override;

	// Sucht Egaroucid_for_Console* in Ordnern "Egaroucid*" unterhalb von root (leer = nicht gefunden).
	static QString findExecutable(const QString& root);

	void setExecutable(const QString& path) { exe = path; restartNeeded = true; }
	void setLevel(int level);
	void setBook(bool on);

	// Zug fuer die Stellung nach `moves` berechnen lassen; Antwort per moveReady(feld, requestId).
	void requestMove(const Moves& moves, bool blackToMove, int requestId);
	void cancel(); // laufende Anfrage verwerfen (beendet das Programm, falls es gerade rechnet)

signals:
	void moveReady(int square, int requestId);
	void failed(const QString& message);

private:
	enum class Kind { Clear, Play, Pass, Genmove };
	struct Command { Kind kind; QString text; };

	bool ensureRunning();
	void stopProcess();
	void buildCommands();
	void sendNext();
	void onOutput();
	void onResponse(bool ok, const QString& text);
	void fail(const QString& message);
	QString coord(int square) const;
	int parseCoord(QString text, bool flipped) const;

	QString exe;
	int level = 11;
	bool book = true;
	bool restartNeeded = true;
	QProcess* proc = nullptr;
	QTimer* timeout;

	Moves moves;
	bool blackToMove = true;
	int requestId = -1;
	bool busy = false;          // auf Antwort warten
	std::vector<Command> commands;
	size_t next = 0;
	QString buffer;
	bool inResponse = false;
	bool responseOk = false;
	QString responseText;

	bool flipRows = false;      // Zeile 1 unten statt oben (wird beim ersten Fehler erkannt)
	bool flipChecked = false;
	bool explicitPass = false;  // Passen muss als "play <farbe> PASS" gesendet werden
};
