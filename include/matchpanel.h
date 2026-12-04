#pragma once
// Nur Desktop: Bedienung fuer Matches PC gegen PC (zuschauen im Hauptfenster). Seite A spielt mit der
// Spielstaerke des Hauptfensters, Seite B ist eine andere Reversi-Stufe oder Egaroucid (falls vorhanden).
// Gegner und seine Stufe, Start/Stopp und Zwischenstand der Serie. Egaroucid spielt immer mit Buch, jede
// Partie beginnt mit 4 Zufallszuegen (paarweise mit getauschten Farben).
// Jede fertige Partie wird mit Zugfolge in eine Log-Datei geschrieben.

#include <QWidget>
#include <QJsonArray>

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
	bool usesPreviousWeights() const;   // Gegner "SpeedyPower (vorher)": vorherige Gewichte (Vergleich nach Training)
	void setPreviousAvailable(bool available);
	QString opponentName() const;       // "SpeedyPower 9" bzw. "Egaroucid 11"
	QString opponentShortName() const;  // "SP 9" bzw. "Ega 11" (Steinstand oben)

	// Ergebnis einer Partie (Steine Schwarz/Weiss) aus Sicht von Seite A eintragen und protokollieren.
	// Zusaetzlich eine Zeile JSON je Partie in matches.jsonl (neben dem Log): fuer die Auswertung.
	void recordGame(int reversiLevel, bool reversiBlack, int black, int white, const QString& transcript,
	                const QJsonArray& moves, int randomPlies);
	void showError(const QString& message);

signals:
	void startRequested();
	void stopRequested();
	void opponentChanged();             // Gegner oder seine Stufe gewaehlt

private:
	void updateResult();
	void fillLevels();
	bool isEgaroucid() const;
	void writeLog(const QString& line);

	EgaroucidPlayer* eg;
	QString logPath;
	QComboBox* opponentBox;
	QComboBox* levelBox;
	QPushButton* button;
	QLabel* result;
	bool running = false;
	bool egaroucidAvailable = false;
	bool filling = false;
	int egLevel = 11;
	int speedyLevel = 9;

	// Serie (zurueckgesetzt, sobald sich die Stufen oder das Buch aendern)
	QString seriesKey, seriesA, seriesB;
	int wins = 0, losses = 0, draws = 0;
	long long discSum = 0; // Steindifferenz aus Sicht von Reversi
};
