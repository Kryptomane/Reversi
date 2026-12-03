#pragma once
// Nur Desktop: Bedienung fuer Matches PC gegen PC (zuschauen im Hauptfenster). Seite A spielt mit der
// Spielstaerke des Hauptfensters, Seite B ist eine andere Reversi-Stufe oder Egaroucid (falls vorhanden).
// Gegner, Egaroucid-Stufe, Eroeffnungsbuch, Zufallseroeffnung, Start/Stopp und Zwischenstand der Serie.
// Jede fertige Partie wird mit Zugfolge in eine Log-Datei geschrieben.

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class EgaroucidPlayer;

class MatchPanel : public QWidget
{
	Q_OBJECT

public:
	MatchPanel(const QString& executable, const QString& logPath, QWidget* parent = nullptr);

	EgaroucidPlayer* player() const { return eg; }
	bool isRunning() const { return running; }
	void setRunning(bool on);
	bool randomOpening() const;
	int egaroucidLevel() const;
	int opponentLevel() const;          // Reversi-Stufe des Gegners, 0 = Egaroucid
	QString opponentName() const;       // "Stufe 9" bzw. "Egaroucid 11"

	// Ergebnis einer Partie (Steine Schwarz/Weiss) aus Sicht von Seite A eintragen und protokollieren.
	void recordGame(int reversiLevel, bool reversiBlack, int black, int white, const QString& transcript);
	void showError(const QString& message);

signals:
	void startRequested();
	void stopRequested();

private:
	void updateResult();
	void updateEnabled();
	void writeLog(const QString& line);

	EgaroucidPlayer* eg;
	QString logPath;
	QComboBox* opponentBox;
	QComboBox* levelBox;
	QCheckBox* bookBox;
	QCheckBox* randomBox;
	QPushButton* button;
	QLabel* result;
	bool running = false;

	// Serie (zurueckgesetzt, sobald sich die Stufen oder das Buch aendern)
	QString seriesKey, seriesA, seriesB;
	int wins = 0, losses = 0, draws = 0;
	long long discSum = 0; // Steindifferenz aus Sicht von Reversi
};
