#include "trainingpanel.h"
#include "trainer.h"
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QComboBox>
#include <QSettings>
#include <algorithm>
#include "patterneval.h"
#include <QPushButton>
#include <QThread>
#include <filesystem>

TrainingPanel::TrainingPanel(const QString& root, const QString& output, const QString& logFile, QWidget* parent)
	: QWidget(parent), dataRoot(root), outputPath(output), logPath(logFile)
{
	QHBoxLayout* row = new QHBoxLayout(this);
	row->setContentsMargins(0, 0, 0, 0);
	button = new QPushButton(QStringLiteral("Training starten"), this);
	button->setObjectName(QStringLiteral("trainButton"));
	button->setStyleSheet(QStringLiteral(
		"QPushButton#trainButton { background: #6a1b9a; padding: 4px 12px; }"
		"QPushButton#trainButton:pressed { background: #4a148c; }"
		"QPushButton#trainButton:disabled { background: #9e9e9e; }"));
	button->setToolTip(QStringLiteral("Lernt die Bewertung f\u00FCr Stufe 10 aus den Egaroucid-Trainingsdaten in\n")
	                   + QDir::toNativeSeparators(dataRoot) + QStringLiteral("\nLog: ") + QDir::toNativeSeparators(logPath));
	status = new QLabel(this);
	status->setWordWrap(true);
	QFont f = status->font();
	f.setPointSizeF(f.pointSizeF() * 0.85);
	status->setFont(f);
	status->setStyleSheet(QStringLiteral("color: gray;"));
	// Modell: klein (schnell, 2 Mio Stellungen je Phase) oder gross (16 Muster, 5 Mio je Phase, ~3 GB RAM)
	modelBox = new QComboBox(this);
	modelBox->addItem(QStringLiteral("klein"), pattern::SMALL_MODEL);
	modelBox->addItem(QStringLiteral("gro\u00DF"), pattern::LARGE_MODEL);
	modelBox->setToolTip(QStringLiteral("Modell der gelernten Bewertung:\nklein = 11 Muster, 2 Mio Stellungen je Phase (~1 GB RAM, wenige Minuten)\n"
	                                    "gro\u00DF = 16 Muster, 5 Mio Stellungen je Phase (~3 GB RAM, deutlich l\u00E4nger)"));
	modelBox->setCurrentIndex(std::max(0, modelBox->findData(QSettings().value("trainModel", pattern::SMALL_MODEL).toInt())));
	connect(modelBox, &QComboBox::currentIndexChanged, this, [this]() { QSettings().setValue("trainModel", modelBox->currentData().toInt()); });
	row->addWidget(button);
	row->addWidget(modelBox);
	row->addWidget(status, 1);
	connect(button, &QPushButton::clicked, this, &TrainingPanel::toggle);

	const QFileInfo out(outputPath);
	setStatus(out.exists() ? QStringLiteral("Gewichte vom ") + out.lastModified().toString(QStringLiteral("dd.MM.yyyy HH:mm"))
	                       : QStringLiteral("Noch keine gelernten Gewichte (Stufe 10 = Stufe 9)"));
}

TrainingPanel::~TrainingPanel()
{
	stopFlag = true;
	if (worker.joinable())
		worker.join();
}

void TrainingPanel::setStatus(const QString& text)
{
	status->setText(text);
}

void TrainingPanel::toggle()
{
	if (!running)
		return start();
	stopFlag = true;
	button->setEnabled(false);
	button->setText(QStringLiteral("Stoppe ..."));
}

void TrainingPanel::writeLog(const std::string& line)
{
	const std::string stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss  ")).toStdString();
	std::lock_guard<std::mutex> lk(logMutex);
	if (log.is_open())
	{
		log << stamp << line << '\n';
		log.flush();
	}
}

void TrainingPanel::start()
{
	if (worker.joinable())
		worker.join();
	QDir().mkpath(QFileInfo(logPath).absolutePath());
	{
		std::lock_guard<std::mutex> lk(logMutex);
		log.close();
		log.open(std::filesystem::path(logPath.toStdWString()), std::ios::app);
	}
	writeLog("======================================================================");

	stopFlag = false;
	running = true;
	clock.start();
	button->setText(QStringLiteral("Training stoppen"));
	setStatus(QStringLiteral("Training startet ..."));

	trainer::Options o;
	o.dataRoot = QDir::toNativeSeparators(dataRoot).toStdString();
	o.outputPath = QDir::toNativeSeparators(outputPath).toStdString();
	o.threads = std::max(1, QThread::idealThreadCount() - 1); // ein Kern bleibt fuer Oberflaeche und Spiel
	o.model = modelBox->currentData().toInt();
	o.positionsPerPhase = o.model == pattern::SMALL_MODEL ? 2000000 : 5000000;
	modelBox->setEnabled(false);
	o.stop = &stopFlag;
	o.log = [this](const std::string& line) { writeLog(line); };
	o.progress = [this](double fraction, const std::string& text) {
		const QString t = QString::fromStdString(text);
		QMetaObject::invokeMethod(this, [this, fraction, t]() { onProgress(fraction, t); }, Qt::QueuedConnection);
	};
	worker = std::thread([this, o]() {
		const trainer::Report r = trainer::run(o);
		const QString msg = QString::fromStdString(r.message);
		const bool ok = r.ok;
		const double mae = r.validationMae, secs = r.seconds;
		writeLog(std::string(ok ? "Ergebnis: " : "Abbruch: ") + r.message);
		QMetaObject::invokeMethod(this, [this, ok, msg, mae, secs]() { onFinished(ok, msg, mae, secs); }, Qt::QueuedConnection);
	});
}

void TrainingPanel::onProgress(double fraction, const QString& text)
{
	if (!running)
		return;
	const int minutes = (int)(clock.elapsed() / 60000);
	setStatus(QStringLiteral("%1 %  \u2013  %2  (%3 min)").arg((int)(fraction * 100)).arg(text).arg(minutes));
}

void TrainingPanel::onFinished(bool ok, const QString& message, double mae, double seconds)
{
	if (worker.joinable())
		worker.join();
	running = false;
	button->setEnabled(true);
	modelBox->setEnabled(true);
	button->setText(QStringLiteral("Training starten"));
	if (ok)
	{
		setStatus(QStringLiteral("Fertig in %1 min, Fehler %2 Steine \u2013 Stufe 10 nutzt die neuen Gewichte")
		              .arg(seconds / 60, 0, 'f', 1).arg(mae, 0, 'f', 2));
		emit weightsUpdated();
	}
	else
		setStatus(QStringLiteral("Training: ") + message + QStringLiteral(" (alte Gewichte bleiben)"));
}
