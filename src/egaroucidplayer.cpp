#include "egaroucidplayer.h"
#include "bitboard.h"
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QProcess>
#include <QThread>
#include <QTimer>
#include <QDebug>
#include <algorithm>

namespace
{
	constexpr int MOVE_TIMEOUT_MS = 10 * 60 * 1000; // haengt Egaroucid, gibt es nach 10 min eine Fehlermeldung
}

EgaroucidPlayer::EgaroucidPlayer(QObject* parent) : QObject(parent)
{
	timeout = new QTimer(this);
	timeout->setSingleShot(true);
	connect(timeout, &QTimer::timeout, this, [this]() { fail(QStringLiteral("Egaroucid antwortet nicht")); });
}

EgaroucidPlayer::~EgaroucidPlayer()
{
	stopProcess();
}

QString EgaroucidPlayer::findExecutable(const QString& root)
{
	const QDir dir(root);
	for (const QFileInfo& sub : dir.entryInfoList({ QStringLiteral("Egaroucid*") }, QDir::Dirs | QDir::NoDotAndDotDot))
	{
		QDirIterator it(sub.absoluteFilePath(), { QStringLiteral("Egaroucid_for_Console*") }, QDir::Files, QDirIterator::Subdirectories);
		while (it.hasNext())
		{
			const QFileInfo f(it.next());
			if (f.isExecutable() || f.suffix().compare(QStringLiteral("exe"), Qt::CaseInsensitive) == 0)
				return f.absoluteFilePath();
		}
	}
	return QString();
}

void EgaroucidPlayer::setLevel(int l)
{
	if (l != level) { level = l; restartNeeded = true; }
}

void EgaroucidPlayer::setBook(bool on)
{
	if (on != book) { book = on; restartNeeded = true; }
}

bool EgaroucidPlayer::ensureRunning()
{
	if (proc && !restartNeeded && proc->state() == QProcess::Running)
		return true;
	stopProcess();
	restartNeeded = false;
	if (exe.isEmpty() || !QFileInfo::exists(exe))
	{
		fail(QStringLiteral("Egaroucid nicht gefunden"));
		return false;
	}
	proc = new QProcess(this);
	proc->setWorkingDirectory(QFileInfo(exe).absolutePath()); // findet dort resources/ (Bewertung, Buch)
	proc->setProcessChannelMode(QProcess::SeparateChannels);
	connect(proc, &QProcess::readyReadStandardOutput, this, &EgaroucidPlayer::onOutput);
	connect(proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
		if (busy) fail(QStringLiteral("Egaroucid: ") + (proc ? proc->errorString() : QString()));
	});
	QStringList args = { QStringLiteral("-gtp"), QStringLiteral("-level"), QString::number(level),
	                     QStringLiteral("-threads"), QString::number(std::max(1, QThread::idealThreadCount())) };
	if (!book)
		args << QStringLiteral("-nobook");
	qDebug() << "Starte Egaroucid:" << exe << args;
	proc->start(exe, args);
	if (!proc->waitForStarted(10000))
	{
		fail(QStringLiteral("Egaroucid startet nicht: ") + proc->errorString());
		stopProcess();
		return false;
	}
	buffer.clear();
	inResponse = false;
	return true;
}

void EgaroucidPlayer::stopProcess()
{
	if (!proc)
		return;
	proc->disconnect(this);
	if (proc->state() == QProcess::Running)
	{
		proc->write("quit\n");
		if (!proc->waitForFinished(500))
		{
			proc->kill();
			proc->waitForFinished(2000);
		}
	}
	proc->deleteLater();
	proc = nullptr;
	busy = false;
}

void EgaroucidPlayer::requestMove(const Moves& m, bool black, int id)
{
	if (busy) // alte Anfrage laeuft noch: Programm neu starten, sonst kommen ihre Antworten dazwischen
		stopProcess();
	moves = m;
	blackToMove = black;
	requestId = id;
	if (!ensureRunning())
		return;
	buildCommands();
	timeout->start(MOVE_TIMEOUT_MS);
	sendNext();
}

void EgaroucidPlayer::cancel()
{
	requestId = -1;
	timeout->stop();
	if (busy)
		stopProcess(); // GTP kennt kein "Stopp": beim naechsten Zug startet Egaroucid neu
}

QString EgaroucidPlayer::coord(int square) const
{
	const int x = square / 8, y = square % 8;
	return QString(QLatin1Char(char('A' + x))) + QString::number(flipRows ? 8 - y : y + 1);
}

int EgaroucidPlayer::parseCoord(QString t, bool flipped) const
{
	t = t.trimmed().toLower();
	if (t.size() < 2)
		return -1;
	const int x = t[0].unicode() - 'a', row = t[1].unicode() - '1';
	if (x < 0 || x > 7 || row < 0 || row > 7)
		return -1;
	return bb::square(x, flipped ? 7 - row : row);
}

void EgaroucidPlayer::buildCommands()
{
	commands.clear();
	next = 0;
	commands.push_back({ Kind::Clear, QStringLiteral("clear_board") });
	bool lastBlack = false; // vor dem ersten Zug "hat Weiss gezogen": Schwarz beginnt
	auto colorName = [](bool black) { return black ? QStringLiteral("black") : QStringLiteral("white"); };
	for (const auto& [black, sq] : moves)
	{
		if (explicitPass && black == lastBlack) // der andere musste passen
			commands.push_back({ Kind::Pass, QStringLiteral("play ") + colorName(!black) + QStringLiteral(" PASS") });
		commands.push_back({ Kind::Play, QStringLiteral("play ") + colorName(black) + QStringLiteral(" ") + coord(sq) });
		lastBlack = black;
	}
	if (explicitPass && blackToMove == lastBlack && !moves.empty())
		commands.push_back({ Kind::Pass, QStringLiteral("play ") + colorName(!blackToMove) + QStringLiteral(" PASS") });
	commands.push_back({ Kind::Genmove, QStringLiteral("genmove ") + colorName(blackToMove) });
}

void EgaroucidPlayer::sendNext()
{
	if (!proc || next >= commands.size())
		return;
	busy = true;
	proc->write((commands[next].text + QStringLiteral("\n")).toLatin1());
}

void EgaroucidPlayer::onOutput()
{
	if (!proc)
		return;
	buffer += QString::fromLatin1(proc->readAllStandardOutput());
	int nl;
	while ((nl = buffer.indexOf(QLatin1Char('\n'))) >= 0)
	{
		QString line = buffer.left(nl);
		buffer.remove(0, nl + 1);
		line.remove(QLatin1Char('\r'));
		if (!inResponse)
		{
			if (line.startsWith(QLatin1Char('=')) || line.startsWith(QLatin1Char('?')))
			{
				inResponse = true;
				responseOk = line.startsWith(QLatin1Char('='));
				responseText = line.mid(1).trimmed();
			}
			// alles andere (Begruessung, Hinweise) ignorieren
		}
		else if (line.trimmed().isEmpty())
		{
			inResponse = false;
			onResponse(responseOk, responseText);
		}
		else
			responseText += QLatin1Char('\n') + line;
	}
}

void EgaroucidPlayer::onResponse(bool ok, const QString& text)
{
	busy = false;
	if (requestId < 0 || next >= commands.size())
		return; // verworfene Anfrage
	const Command cmd = commands[next];
	if (!ok)
	{
		qDebug() << "Egaroucid lehnt ab:" << cmd.text << text;
		if (cmd.kind == Kind::Play && !flipChecked) // erster Versuch: Zeilen andersherum gezaehlt?
		{
			flipChecked = true;
			flipRows = !flipRows;
			buildCommands();
			return sendNext();
		}
		if ((cmd.kind == Kind::Play || cmd.kind == Kind::Genmove || cmd.kind == Kind::Pass) && !explicitPass)
		{
			explicitPass = !explicitPass;
			buildCommands();
			return sendNext();
		}
		return fail(QStringLiteral("Egaroucid: \"") + cmd.text + QStringLiteral("\" abgelehnt (") + text + ")");
	}
	if (cmd.kind == Kind::Play)
		flipChecked = true; // Zeilenzaehlung passt
	if (cmd.kind != Kind::Genmove)
	{
		next++;
		return sendNext();
	}

	// genmove: Antwort pruefen (Zug muss in unserer Stellung legal sein)
	timeout->stop();
	bb::u64 P = bb::START_BLACK, O = bb::START_WHITE;
	bool black = true;
	for (const auto& [b, sq] : moves)
	{
		if (b != black) { std::swap(P, O); black = b; }
		const bb::Position n = bb::play(P, O, 1ULL << sq);
		P = n.P; O = n.O;
		black = !black;
	}
	if (black != blackToMove) std::swap(P, O);
	const bb::u64 legal = bb::moves(P, O);
	int sq = parseCoord(text, flipRows);
	if (sq < 0 || !(legal & (1ULL << sq)))
	{
		const int other = parseCoord(text, !flipRows);
		if (!flipChecked && other >= 0 && (legal & (1ULL << other)))
		{
			flipRows = !flipRows;
			flipChecked = true;
			sq = other;
		}
		else
			return fail(QStringLiteral("Egaroucid: unerwarteter Zug \"") + text + "\"");
	}
	flipChecked = true;
	const int id = requestId;
	requestId = -1;
	emit moveReady(sq, id);
}

void EgaroucidPlayer::fail(const QString& message)
{
	timeout->stop();
	requestId = -1;
	busy = false;
	qDebug() << message;
	emit failed(message);
}
