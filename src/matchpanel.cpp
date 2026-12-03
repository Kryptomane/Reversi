#include "matchpanel.h"
#include "egaroucidplayer.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QTextStream>
#include <QVBoxLayout>

MatchPanel::MatchPanel(const QString& executable, const QString& log, QWidget* parent)
	: QWidget(parent), logPath(log)
{
	eg = new EgaroucidPlayer(this);
	eg->setExecutable(executable);

	QVBoxLayout* box = new QVBoxLayout(this);
	box->setContentsMargins(0, 0, 0, 0);
	QHBoxLayout* row0 = new QHBoxLayout();
	QLabel* opponentLabel = new QLabel(QStringLiteral("Gegner des PCs:"), this);
	opponentBox = new QComboBox(this);
	if (!executable.isEmpty())
		opponentBox->addItem(QStringLiteral("Egaroucid"), 0);
	for (int l = 10; l >= 1; l--)
		opponentBox->addItem(QStringLiteral("Reversi Stufe ") + QString::number(l), l);
	opponentBox->setToolTip(QStringLiteral("Der PC spielt mit der Spielst\u00E4rke oben gegen diesen Gegner"));
	row0->addWidget(opponentLabel);
	row0->addWidget(opponentBox, 1);
	box->addLayout(row0);

	QHBoxLayout* row1 = new QHBoxLayout();
	QLabel* label = new QLabel(QStringLiteral("Egaroucid-Stufe:"), this);
	levelBox = new QComboBox(this);
	for (int l = 1; l <= 30; l++)
		levelBox->addItem(QString::number(l), l);
	for (int l : { 35, 40, 50, 60 })
		levelBox->addItem(QString::number(l), l);
	levelBox->setToolTip(QStringLiteral("Stufe von Egaroucid (Suchtiefe im Mittelspiel, h\u00F6her = st\u00E4rker und langsamer)"));
	bookBox = new QCheckBox(QStringLiteral("Buch"), this);
	bookBox->setToolTip(QStringLiteral("Egaroucid spielt die Er\u00F6ffnung aus seinem Er\u00F6ffnungsbuch"));
	randomBox = new QCheckBox(QStringLiteral("Zufallser\u00F6ffnung"), this);
	randomBox->setToolTip(QStringLiteral("Die ersten 4 Z\u00FCge zuf\u00E4llig; jede Er\u00F6ffnung wird zweimal mit getauschten Farben gespielt"));
	row1->addWidget(label);
	row1->addWidget(levelBox);
	row1->addWidget(bookBox);
	row1->addWidget(randomBox, 1);
	box->addLayout(row1);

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
	opponentBox->setCurrentIndex(std::max(0, opponentBox->findData(s.value("matchOpponent", executable.isEmpty() ? 9 : 0).toInt())));
	levelBox->setCurrentIndex(std::max(0, levelBox->findData(s.value("egLevel", 11).toInt())));
	bookBox->setChecked(s.value("egBook", true).toBool());
	randomBox->setChecked(s.value("egRandom", true).toBool());
	eg->setLevel(egaroucidLevel());
	eg->setBook(bookBox->isChecked());

	connect(levelBox, &QComboBox::currentIndexChanged, this, [this]() {
		QSettings().setValue("egLevel", egaroucidLevel());
		eg->setLevel(egaroucidLevel()); // gilt ab dem naechsten Zug von Egaroucid
	});
	connect(bookBox, &QCheckBox::toggled, this, [this](bool on) {
		QSettings().setValue("egBook", on);
		eg->setBook(on);
	});
	connect(opponentBox, &QComboBox::currentIndexChanged, this, [this]() {
		QSettings().setValue("matchOpponent", opponentLevel());
		updateEnabled();
	});
	connect(randomBox, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue("egRandom", on); });
	connect(button, &QPushButton::clicked, this, [this]() {
		if (running) emit stopRequested(); else emit startRequested();
	});
	updateEnabled();
	updateResult();
}

void MatchPanel::updateEnabled()
{
	const bool eg = opponentLevel() == 0;
	levelBox->setEnabled(eg);
	bookBox->setEnabled(eg);
}

int MatchPanel::opponentLevel() const
{
	return opponentBox->currentData().toInt();
}

QString MatchPanel::opponentName() const
{
	return opponentLevel() == 0 ? QStringLiteral("Egaroucid ") + QString::number(egaroucidLevel())
	                            : QStringLiteral("Stufe ") + QString::number(opponentLevel());
}

int MatchPanel::egaroucidLevel() const
{
	return levelBox->currentData().toInt();
}

bool MatchPanel::randomOpening() const
{
	return randomBox->isChecked();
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

void MatchPanel::recordGame(int reversiLevel, bool reversiBlack, int black, int white, const QString& transcript)
{
	const QString nameA = QStringLiteral("Stufe ") + QString::number(reversiLevel);
	const QString nameB = opponentName() + (opponentLevel() == 0 && bookBox->isChecked() ? QStringLiteral(" mit Buch") : QString());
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
