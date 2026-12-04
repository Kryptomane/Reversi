#pragma once
// Nur Desktop: Knopf "Training starten/stoppen" + Statuszeile. Das Training (trainer.h) laeuft in einem
// eigenen Thread; jede Meldung landet zusaetzlich mit Uhrzeit in einer Log-Datei.

#include <QWidget>
#include <QElapsedTimer>
#include <atomic>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

class QLabel;
class QPushButton;
class QComboBox;
namespace trainer { struct Report; }

class TrainingPanel : public QWidget
{
	Q_OBJECT

public:
	// dataRoot: Ordner mit den Egaroucid_Train_Data*-Ordnern; outputPath: Ziel der Gewichtsdatei
	TrainingPanel(const QString& dataRoot, const QString& outputPath, const QString& logPath, QWidget* parent = nullptr);
	~TrainingPanel() override;

	bool isRunning() const { return running; }

signals:
	void weightsUpdated(); // neue Gewichtsdatei geschrieben -> neu laden

private:
	void toggle();
	void start();
	void onProgress(double fraction, const QString& text);
	void onFinished(bool ok, const QString& message, double mae, double seconds);
	void writeLog(const std::string& line); // aus dem Trainings-Thread
	void setStatus(const QString& text);

	QString dataRoot, outputPath, logPath;
	QPushButton* button;
	QComboBox* modelBox;
	QLabel* status;
	std::thread worker;
	std::atomic<bool> stopFlag{ false };
	bool running = false;
	QElapsedTimer clock;
	std::mutex logMutex;
	std::ofstream log;
};
