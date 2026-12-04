// Tests fuer Zuggenerator, Spielablauf, Bewertung und Engine (ohne Qt). Rueckgabe 0 = alles gruen.
//   g++ -O2 -std=c++20 -pthread -Iinclude -Itests tests/engine_test.cpp src/engine.cpp src/evaluation.cpp src/game.cpp src/patterneval.cpp src/openingbook.cpp
#include "testutil.h"
#include "evaluation.h"
#include "game.h"
#include <cstdio>
#include <filesystem>
#include <memory>

using namespace testutil;
static int failures = 0;

static void check(bool ok, const char* what)
{
	printf("%-58s %s\n", what, ok ? "ok" : "FEHLER");
	if (!ok) failures++;
}

static long long perft(u64 P, u64 O, int depth, bool passed)
{
	if (depth == 0) return 1;
	u64 mv = bb::moves(P, O);
	if (!mv) return passed ? 1 : perft(O, P, depth - 1, true);
	long long n = 0;
	for (; mv; mv &= mv - 1)
	{
		const bb::Position next = bb::play(P, O, mv & (0 - mv));
		n += perft(next.P, next.O, depth - 1, false);
	}
	return n;
}

// Minimax ohne Schnitte bis zum Spielende (Referenz fuer die Endspielrechnung).
static int bruteForce(u64 P, u64 O, bool passed)
{
	u64 mv = bb::moves(P, O);
	if (!mv)
	{
		if (!passed) return -bruteForce(O, P, true);
		const int d = bb::popcount(P) - bb::popcount(O), e = bb::popcount(~(P | O));
		return d > 0 ? engine::WIN + d + e : (d < 0 ? -engine::WIN + d - e : 0);
	}
	int best = -engine::INF;
	for (; mv; mv &= mv - 1)
	{
		const bb::Position next = bb::play(P, O, mv & (0 - mv));
		best = std::max(best, -bruteForce(next.P, next.O, false));
	}
	return best;
}

static void testPerft()
{
	const long long expected[] = { 4, 12, 56, 244, 1396, 8200, 55092, 390216, 3005288 };
	bool ok = true;
	for (int d = 1; d <= 9; d++)
		ok &= perft(bb::START_BLACK, bb::START_WHITE, d, false) == expected[d - 1];
	check(ok, "Zuggenerator: perft 1..9 = bekannte Werte");
}

static void testGameFlow()
{
	bool ok = true;
	for (int g = 0; g < 2000 && ok; g++)
	{
		Game game;
		u64 B = bb::START_BLACK, W = bb::START_WHITE;
		bool blackToMove = true;
		while (!game.isOver() && ok)
		{
			u64& P = blackToMove ? B : W;
			u64& O = blackToMove ? W : B;
			ok &= game.legalMoves() == bb::moves(P, O) && (game.toMove() == Color::Black) == blackToMove;
			const int s = randomMove(P, O);
			const bb::Position next = bb::play(P, O, 1ULL << s);
			O = next.P; P = next.O;
			const Game::Turn t = game.play(s);
			const bool opponentCan = bb::moves(O, P) != 0, meCan = bb::moves(P, O) != 0;
			ok &= t == (opponentCan ? Game::Turn::Next : meCan ? Game::Turn::OpponentPasses : Game::Turn::Over);
			ok &= game.discs(Color::Black) == B && game.discs(Color::White) == W;
			if (opponentCan) blackToMove = !blackToMove;
		}
	}
	check(ok, "Spielablauf: Zugwechsel, Passen, Spielende (2000 Partien)");
}

// Zuruecknehmen stellt jede fruehere Stellung exakt wieder her, bis zum Spielanfang.
static void testUndo()
{
	struct Snapshot { u64 black, white; Color toMove; bool over; };
	bool ok = true;
	for (int g = 0; g < 2000 && ok; g++)
	{
		Game game;
		std::vector<Snapshot> seen;
		while (!game.isOver())
		{
			seen.push_back({ game.discs(Color::Black), game.discs(Color::White), game.toMove(), game.isOver() });
			game.play(randomMove(game.own(), game.opponentDiscs()));
		}
		for (int i = (int)seen.size() - 1; i >= 0 && ok; i--)
		{
			game.undo();
			const Snapshot& s = seen[i];
			ok &= game.discs(Color::Black) == s.black && game.discs(Color::White) == s.white
			   && game.toMove() == s.toMove && game.isOver() == s.over;
		}
		ok &= !game.canUndo();
	}
	check(ok, "Zuruecknehmen: jede Stellung bis zum Anfang exakt (2000 Partien)");
}

static void testEvaluationSymmetry()
{
	bool ok = true;
	for (const bb::Position& p : samplePositions(30, 200, 1))
		ok &= eval::evaluate(p.P, p.O) == -eval::evaluate(p.O, p.P);
	check(ok, "Bewertung: evaluate(P,O) == -evaluate(O,P)");
}

static void testEndgameExact(int threads)
{
	engine::Engine e(18);
	engine::Settings s;
	s.threads = threads;
	s.timeMs = 100000;
	bool ok = true;
	for (const bb::Position& p : samplePositions(55, 150, 2)) // 9 freie Felder
	{
		const engine::Result r = e.search(p.P, p.O, s);
		const int truth = bruteForce(p.P, p.O, false);
		const bb::Position next = bb::play(p.P, p.O, 1ULL << r.move);
		ok &= r.exact && r.score == truth && -bruteForce(next.P, next.O, false) == truth;
	}
	char what[80];
	snprintf(what, sizeof what, "Endspiel exakt = Brute-Force, Zug optimal (%d Thread(s))", threads);
	check(ok, what);
}

static void testLevelsAreOrdered()
{
	engine::Engine a(18), b(18);
	bool ok = true;
	for (int level = 1; level < 7; level++)
	{
		engine::Settings stronger = engine::levelSettings(level + 1), weaker = engine::levelSettings(level);
		stronger.threads = weaker.threads = 1;
		const double pts = match(enginePlayer(a, stronger), enginePlayer(b, weaker), 20);
		printf("    Stufe %d gegen Stufe %d: %.1f/20\n", level + 1, level, pts);
		ok &= pts > 10;
	}
	check(ok, "Stufen: jede hoehere schlaegt die niedrigere (1..7)");
}

// Der Tipp meldet Zwischenstaende mit wachsender Tiefe und laesst sich jederzeit stoppen.
static void testProgressAndStop()
{
	engine::Engine e(20);
	engine::Settings s = engine::hintSettings();
	std::vector<int> depths;
	s.onProgress = [&](const engine::Result& r) { depths.push_back(r.depth); if (r.depth >= 10) e.stop(); };
	e.resetStop();
	const engine::Result r = e.search(bb::START_BLACK, bb::START_WHITE, s);
	bool increasing = depths.size() >= 10;
	for (size_t i = 1; i < depths.size(); i++)
		increasing &= depths[i] == depths[i - 1] + 1;
	check(increasing && r.stopped && r.move >= 0 && r.seconds < 5, "Tipp: Zwischenstaende Tiefe 1,2,3,... und Abbruch per stop()");
}

// ProbCut: bei gleicher Tiefe deutlich schneller und meist derselbe Zug.
static void testProbCut()
{
	double plain = 0, selective = 0;
	int same = 0, n = 0;
	for (const bb::Position& p : samplePositions(26, 8, 31))
	{
		engine::Engine a(20), b(20);
		engine::Settings s;
		s.threads = 1; s.maxDepth = 10; s.endgameEmpties = 0; s.timeMs = 1000000;
		const engine::Result r1 = a.search(p.P, p.O, s);
		s.probCut = true;
		const engine::Result r2 = b.search(p.P, p.O, s);
		plain += r1.seconds; selective += r2.seconds;
		same += r1.move == r2.move; n++;
	}
	printf("    Tiefe 10: ohne %.2f s, mit ProbCut %.2f s, gleicher Zug %d/%d\n", plain, selective, same, n);
	check(selective * 2 < plain && same * 4 >= n * 3, "ProbCut: mind. 2x schneller, mind. 75 % gleiche Zuege");
}

static void testStrength()
{
	engine::Engine e(20);
	engine::Settings s;
	s.timeMs = 50;
	const double vsRandom = match(enginePlayer(e, s), randomMove, 20);
	const double vsGreedy = match(enginePlayer(e, s), greedyMove, 20);
	printf("    50 ms gegen Zufall %.1f/20, gegen Gierig %.1f/20\n", vsRandom, vsGreedy);
	check(vsRandom >= 19 && vsGreedy >= 19, "Spielstaerke: Engine (50 ms) schlaegt Zufall und Gierig");
}

// ---------------- gelernte Muster-Bewertung ----------------

// Unabhaengige Referenz: Brett ueber Koordinaten spiegeln/drehen (Symmetrie k = 0..7)
static u64 transformRef(u64 b, int k)
{
	u64 r = 0;
	for (int x = 0; x < 8; x++)
		for (int y = 0; y < 8; y++)
			if (b & bb::bit(x, y))
			{
				int nx = (k & 1) ? 7 - x : x, ny = (k & 2) ? 7 - y : y;
				if (k & 4) std::swap(nx, ny);
				r |= bb::bit(nx, ny);
			}
	return r;
}

static std::shared_ptr<pattern::Weights> randomWeights(int model = pattern::SMALL_MODEL)
{
	auto w = std::make_shared<pattern::Weights>(model);
	std::mt19937 r(99);
	for (int p = 0; p < pattern::PHASES; p++)
		for (int j = 0; j < w->model().weightsPerPhase; j++)
			w->phase(p)[j] = (int16_t)((int)(r() % 401) - 200);
	return w;
}

static void testPatternSymmetry()
{
	bool ok = true;
	for (int model : { pattern::SMALL_MODEL, pattern::LARGE_MODEL })
	{
		auto w = randomWeights(model);
		ok &= w->model().id == model;
		for (int discs = 8; discs <= 60 && ok; discs += 4)
			for (const auto& p : samplePositions(discs, 20, 500 + discs))
			{
				const int v = w->evaluate(p.P, p.O);
				for (int k = 1; k < 8; k++)
					ok &= w->evaluate(transformRef(p.P, k), transformRef(p.O, k)) == v;
			}
	}
	check(ok, "Muster-Bewertung: gleich in allen 8 Spiegelungen (Modell 1 und 3)");
}

static void testPatternFile()
{
	auto w = randomWeights(pattern::LARGE_MODEL);
	w->hasProbCut = true;
	w->probCut[1][3] = { 1.1f, -2.0f, 77.0f };
	w->info = "Test";
	const std::string path = (std::filesystem::temp_directory_path() / "reversi_eval_test.bin").string();
	pattern::Weights l;
	std::string err;
	bool ok = w->save(path, &err) && l.load(path, &err);
	for (const auto& p : samplePositions(30, 50, 77))
		ok &= ok && l.evaluate(p.P, p.O) == w->evaluate(p.P, p.O);
	ok &= l.hasProbCut && l.probCut[1][3].sigma == 77.0f && l.info == "Test" && l.model().id == pattern::LARGE_MODEL;
	pattern::Weights bad;
	ok &= !bad.loadFromMemory("XXXX", 4);
	std::filesystem::remove(path);
	check(ok, "Muster-Bewertung: Datei speichern/laden");
}

static void testPatternSearch()
{
	// Endspiel bleibt exakt, egal welche Bewertung; ohne Gewichte faellt Stufe 10 auf 9 zurueck
	auto w = randomWeights();
	engine::Engine e(18);
	bool ok = true;
	for (const auto& p : samplePositions(54, 8, 321))
	{
		engine::Settings s;
		s.weights = w;
		s.endgameEmpties = 12;
		s.timeMs = 100000;
		s.probCut = true;
		const engine::Result r = e.search(p.P, p.O, s);
		ok &= r.exact && r.score == bruteForce(p.P, p.O, false) && r.pattern;
	}
	engine::setPatternWeights(nullptr);
	const engine::Settings fallback = engine::levelSettings(10);
	ok &= !fallback.patternEval && fallback.maxDepth == engine::levelSettings(9).maxDepth;
	engine::setPatternWeights(w);
	ok &= engine::levelSettings(10).patternEval;
	engine::setPatternWeights(nullptr);
	check(ok, "Muster-Bewertung: Endspiel exakt, Stufe 10 ohne Gewichte = 9");
}

static void testIncrementalEval()
{
	// Inkrementelle Bewertung (vorbereitete Gewichte) muss exakt wie die volle rechnen: gleiche Zuege,
	// Werte und Knotenzahlen. Die Kopie ohne prepare() rechnet voll.
	bool ok = true;
	for (int model : { pattern::SMALL_MODEL, pattern::LARGE_MODEL })
	for (const auto& p : samplePositions(24, 4, 55))
	{
		auto inc = randomWeights(model);
		inc->prepare();
		auto full = std::make_shared<pattern::Weights>(model);
		for (int ph = 0; ph < pattern::PHASES; ph++)
			std::copy(inc->phase(ph), inc->phase(ph) + inc->model().weightsPerPhase, full->phase(ph));
		ok &= inc->prepared() && !full->prepared();
		engine::Engine a(18), b(18);
		engine::Settings s;
		s.maxDepth = 8;
		s.endgameEmpties = 0;
		s.threads = 1;
		s.timeMs = 100000;
		s.probCut = true;
		s.weights = inc;
		const engine::Result ri = a.search(p.P, p.O, s);
		s.weights = full;
		const engine::Result rf = b.search(p.P, p.O, s);
		ok &= ri.move == rf.move && ri.score == rf.score && ri.nodes == rf.nodes;
	}
	check(ok, "Muster-Bewertung: inkrementell == voll (Zug, Wert, Knoten; Modell 1 und 3)");
}

static void testOpeningBook()
{
	// Kleines Buch: Startstellung und alle Nachfolger (die untereinander symmetrisch sind)
	std::vector<book::Entry> e;
	const u64 P = bb::START_BLACK, O = bb::START_WHITE;
	e.push_back({ P, O, 0 });
	int i = 0;
	for (u64 mv = bb::moves(P, O); mv; mv &= mv - 1, i++)
	{
		const bb::Position n = bb::play(P, O, mv & (0 - mv));
		e.push_back({ n.P, n.O, (int8_t)(i == 0 ? -6 : 4) }); // symmetrisch: kanonisch bleibt einer
	}
	book::Book b;
	b.build(e);
	std::mt19937 r(1);
	const book::Choice c = b.choose(P, O, r);
	bool ok = c.move >= 0 && (bb::moves(P, O) & (1ULL << c.move));
	int v;
	ok &= b.lookup(P, O, v) && v == 0;
	const std::string path = (std::filesystem::temp_directory_path() / "reversi_book_test.bin").string();
	book::Book l;
	ok &= b.save(path, nullptr) && l.load(path, nullptr) && l.size() == b.size() && l.maxDiscs() == b.maxDiscs();
	ok &= l.choose(P, O, r).value == c.value;
	std::filesystem::remove(path);
	// kanonische Form ist fuer alle 8 Spiegelungen gleich
	for (const auto& p : samplePositions(20, 20, 9))
	{
		u64 a = p.P, o = p.O;
		pattern::canonical(a, o);
		for (int k = 1; k < 8; k++)
		{
			u64 x = transformRef(p.P, k), y = transformRef(p.O, k);
			pattern::canonical(x, y);
			ok &= x == a && y == o;
		}
	}
	check(ok, "Eroeffnungsbuch: Zugwahl, Datei, kanonische Form");
}

int main()
{
	testPerft();
	testGameFlow();
	testUndo();
	testEvaluationSymmetry();
	testEndgameExact(1);
	testEndgameExact(4);
	testLevelsAreOrdered();
	testProgressAndStop();
	testProbCut();
	testStrength();
	testPatternSymmetry();
	testPatternFile();
	testPatternSearch();
	testIncrementalEval();
	testOpeningBook();
	printf(failures ? "\n%d Test(s) fehlgeschlagen\n" : "\nAlle Tests gruen\n", failures);
	return failures ? 1 : 0;
}
