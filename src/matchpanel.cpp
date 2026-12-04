#include "matchpanel.h"
#include "egaroucidplayer.h"
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QTextStream>
#include <QVBoxLayout>
#include <algorithm>

MatchPanel::MatchPanel(const QString& executable, const QString& log, QWidget* parent)
	: QWidget(parent), logPath(log)
{
	eg = new EgaroucidPlayer(this);
	eg->setExecutable(executable);

	egaroucidAvailable = !executable.isEmpty();
	QVBoxLayout* box = new QVBoxLayout(this);
	box->setContentsMargins(0, 0, 0, 0);
	// Zeile 1: Gegner (Egaroucid oder die eigene Engine SpeedyPower) und seine Stufe
	QHBoxLayout* row0 = new QHBoxLayout();
	QLabel* opponentLabel = new QLabel(QStringLiteral("Gegner des PCs:"), this);
	opponentBox = new QComboBox(this);
	if (egaroucidAvailable)
		opponentBox->addItem(QStringLiteral("Egaroucid"), 0);
	opponentBox->addItem(QStringLiteral("SpeedyPower"), 1);
	opponentBox->setToolTip(QStringLiteral("Der PC spielt mit der Spielst\u00E4rke oben gegen diesen Gegner"));
	QLabel* levelLabel = new QLabel(QStringLiteral("Stufe:"), this);
	levelBox = new QComboBox(this);
	row0->addWidget(opponentLabel);
	row0->addWidget(opponentBox, 2);
	row0->addSpacing(8);
	row0->addWidget(levelLabel);
	row0->addWidget(levelBox, 1);
	box->addLayout(row0);

	QHBoxLayout* row2 = new QHBoxLayout();
	button = new QPushButton(QStringLiteral("Match starten"), this);
	button->setObjectName(QStringLiteral("matchButton"));
	button->setStyleSheet(QStringLiteral(
		"QPushButton#matchButton { background: #c62828; padding: 4px 12px; }"
		"QPushButton#matchButton:pressed { background: #8e0000; }"));
	result = new QLabel(this);
	result->setWordWrap(true);
	row2->addWidget(button);
	row2->addWidget(result, 1);
	box->addLayout(row2);

	QSettings s;
	egLevel = s.value("egLevel", 11).toInt();
	speedyLevel = std::clamp(s.value("speedyLevel", 9).toInt(), 1, 10);
	opponentBox->setCurrentIndex(std::max(0, opponentBox->findData(s.value("matchOpponentType", egaroucidAvailable ? 0 : 1).toInt())));
	fillLevels();
	eg->setLevel(egLevel);
	eg->setBook(true); // Egaroucid immer mit Eroeffnungsbuch (volle Staerke)

	connect(levelBox, &QComboBox::currentIndexChanged, this, [this]() {
		if (filling) return;
		const int l = levelBox->currentData().toInt();
		if (isEgaroucid())
		{
			egLevel = l;
			QSettings().setValue("egLevel", l);
			eg->setLevel(l); // gilt ab dem naechsten Zug von Egaroucid
		}
		else
		{
			speedyLevel = l;
			QSettings().setValue("speedyLevel", l);
		}
		emit opponentChanged();
	});
	connect(opponentBox, &QComboBox::currentIndexChanged, this, [this]() {
		QSettings().setValue("matchOpponentType", opponentBox->currentData().toInt());
		fillLevels();
		emit opponentChanged();
	});
	connect(button, &QPushButton::clicked, this, [this]() {
		if (running) emit stopRequested(); else emit startRequested();
	});
	updateResult();
}

// Stufenliste passend zum Gegner: Egaroucid 1-30 und 35-60, SpeedyPower 1-10 (jeweils zuletzt gewaehlte)
void MatchPanel::fillLevels()
{
	filling = true;
	levelBox->clear();
	if (isEgaroucid())
	{
		for (int l = 1; l <= 30; l++)
			levelBox->addItem(QString::number(l), l);
		for (int l : { 35, 40, 50, 60 })
			levelBox->addItem(QString::number(l), l);
		levelBox->setToolTip(QStringLiteral("Stufe von Egaroucid (Suchtiefe im Mittelspiel, h\u00F6her = st\u00E4rker und langsamer)"));
	}
	else
	{
		for (int l = 1; l <= 10; l++)
			levelBox->addItem(QString::number(l), l);
		levelBox->setToolTip(QStringLiteral("Spielst\u00E4rke von SpeedyPower (wie oben)"));
	}
	levelBox->setCurrentIndex(std::max(0, levelBox->findData(isEgaroucid() ? egLevel : speedyLevel)));
	filling = false;
}

// Nach einem Training gibt es die vorherigen Gewichte (data/reversi_eval_prev.bin) als eigenen Gegner.
void MatchPanel::setPreviousAvailable(bool available)
{
	const int idx = opponentBox->findData(2);
	if (available && idx < 0)
	{
		opponentBox->addItem(QStringLiteral("SpeedyPower (vorher)"), 2);
		if (QSettings().value("matchOpponentType").toInt() == 2)
			opponentBox->setCurrentIndex(opponentBox->findData(2));
	}
	else if (!available && idx >= 0)
		opponentBox->removeItem(idx);
}

bool MatchPanel::usesPreviousWeights() const
{
	return opponentBox->currentData().toInt() == 2;
}

bool MatchPanel::isEgaroucid() const
{
	return opponentBox->currentData().toInt() == 0;
}

int MatchPanel::opponentLevel() const
{
	return isEgaroucid() ? 0 : speedyLevel;
}

QString MatchPanel::opponentName() const
{
	if (isEgaroucid())
		return QStringLiteral("Egaroucid ") + QString::number(egLevel);
	return (usesPreviousWeights() ? QStringLiteral("SpeedyPower vorher ") : QStringLiteral("SpeedyPower ")) + QString::number(speedyLevel);
}

QString MatchPanel::opponentShortName() const
{
	if (isEgaroucid())
		return QStringLiteral("Ega ") + QString::number(egLevel);
	return (usesPreviousWeights() ? QStringLiteral("SPv ") : QStringLiteral("SP ")) + QString::number(speedyLevel);
}

int MatchPanel::egaroucidLevel() const
{
	return egLevel;
}

bool MatchPanel::randomOpening() const
{
	return true; // immer: ohne Zufall wiederholen zwei Programme dieselbe Partie
}

void MatchPanel::setRunning(bool on)
{
	running = on;
	button->setText(on ? QStringLiteral("Match stoppen") : QStringLiteral("Match starten"));
	if (!on)
		eg->cancel();
}

void MatchPanel::updateResult()
{
	const int games = wins + losses + draws;
	if (games == 0)
	{
		result->setText(QStringLiteral("PC (Spielst\u00E4rke oben) gegen den Gegner \u2013 Log: data/matches.log"));
		return;
	}
	result->setText(QStringLiteral("<b>%1 &nbsp;%2 : %3&nbsp; %4</b>, %5 Remis &nbsp; (%6 Partien, \u00D8 %7 Steine f\u00FCr %1)")
	                    .arg(seriesA).arg(wins).arg(losses).arg(seriesB).arg(draws).arg(games)
	                    .arg(QString::asprintf("%+.1f", (double)discSum / games)));
}

void MatchPanel::recordGame(int reversiLevel, bool reversiBlack, int black, int white, const QString& transcript,
                            const QJsonArray& moves, int randomPlies)
{
	const QString nameA = QStringLiteral("Stufe ") + QString::number(reversiLevel);
	const QString nameB = opponentName() + (opponentLevel() == 0 ? QStringLiteral(" mit Buch") : QString());
	const QString key = nameA + QStringLiteral("/") + nameB;
	if (key != seriesKey) // andere Stufen: neue Serie
	{
		seriesKey = key;
		seriesA = nameA;
		seriesB = nameB;
		wins = losses = draws = 0;
		discSum = 0;
	}
	int diff = black - white;
	const int empty = 64 - black - white; // freie Felder gehen an den Sieger
	diff += diff > 0 ? empty : (diff < 0 ? -empty : 0);
	if (!reversiBlack) diff = -diff;
	(diff > 0 ? wins : diff < 0 ? losses : draws)++;
	discSum += diff;
	updateResult();
	writeLog(QStringLiteral("%1 (%2) gegen %3: %4:%5 -> %1 %6 | %7")
	             .arg(nameA).arg(reversiBlack ? QStringLiteral("Schwarz") : QStringLiteral("Weiss"))
	             .arg(nameB).arg(black).arg(white).arg(QString::asprintf("%+d", diff)).arg(transcript));

	// Maschinenlesbar: eine Zeile JSON je Partie
	QJsonObject a, b, g;
	a[QStringLiteral("stufe")] = reversiLevel;
	a[QStringLiteral("farbe")] = reversiBlack ? QStringLiteral("S") : QStringLiteral("W");
	b[QStringLiteral("name")] = nameB;
	b[QStringLiteral("egaroucid")] = opponentLevel() == 0;
	b[QStringLiteral("stufe")] = opponentLevel() == 0 ? egaroucidLevel() : opponentLevel();
	b[QStringLiteral("buch")] = opponentLevel() == 0;
	g[QStringLiteral("zeit")] = QDateTime::currentDateTime().toString(Qt::ISODate);
	g[QStringLiteral("version")] = QStringLiteral(APP_VERSION);
	g[QStringLiteral("a")] = a;
	g[QStringLiteral("b")] = b;
	g[QStringLiteral("zufallszuege")] = randomPlies;
	g[QStringLiteral("schwarz")] = black;
	g[QStringLiteral("weiss")] = white;
	g[QStringLiteral("diff_a")] = diff;
	g[QStringLiteral("zuege")] = moves;
	QFile f(QFileInfo(logPath).absolutePath() + QStringLiteral("/matches.jsonl"));
	if (f.open(QIODevice::Append))
		f.write(QJsonDocument(g).toJson(QJsonDocument::Compact) + "\n");
}

void MatchPanel::showError(const QString& message)
{
	result->setText(QStringLiteral("<span style=\"color:#c62828\">") + message.toHtmlEscaped() + QStringLiteral("</span>"));
	writeLog(QStringLiteral("Fehler: ") + message);
}

void MatchPanel::writeLog(const QString& line)
{
	QDir().mkpath(QFileInfo(logPath).absolutePath());
	QFile f(logPath);
	if (!f.open(QIODevice::Append | QIODevice::Text))
		return;
	QTextStream(&f) << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss  ")) << line << '\n';
}
