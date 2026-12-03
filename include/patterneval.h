#pragma once
// Gelernte Stellungsbewertung (Muster-Tabellen wie Logistello/Edax/Egaroucid). Keine Abhaengigkeit von Qt.
//
// Die Bewertung ist eine Summe von Tabellenwerten: Fuer 14 Muster (Ecke 3x3, Ecke 2x5, Rand + 2 X-Felder,
// Linien, Diagonalen, Ecken-Dreieck, Rand + Block, Kreuz) wird jede der 3^n Belegungen (frei / eigener Stein /
// Gegnerstein) gewichtet. Jedes Muster wird in allen 8 Spiegelungen/Drehungen des Bretts gelesen und teilt sich
// dabei die Gewichte -> die Bewertung ist automatisch symmetrisch. Dazu kommen Tabellen fuer die Zahl der
// Zugmoeglichkeiten und der "potentiellen" Zuege (freie Felder neben Gegnersteinen).
//
// Zwei Modelle (CMake-Option REVERSI_EVAL_MODEL, Gewichtsdatei passt nur zum eigenen Modell):
//  1 (Standard): 11 Muster + Mobilitaet. ~135 ns je Bewertung.
//  2: + Dreieck, Rand + Block, Kreuz (wie Egaroucid) + potentielle Mobilitaet. Gemessen (600k Stellungen/Phase):
//     Fehler 4,22 statt 4,30 Steine, aber ~215 ns je Bewertung -> bei gleicher Zeit schwaecher (7:17).
//     Lohnt erst mit schnellerer (inkrementeller) Bewertung.
// Fuer jede Spielphase (2 Steine = 1 Phase, 30 Phasen) gibt es einen eigenen Gewichtssatz.
// Einheit: SCALE Punkte = 1 Stein Differenz am Spielende.

#include "bitboard.h"
#include <cstdint>
#include <string>
#include <vector>

namespace pattern
{
	using bb::u64;

	constexpr int PHASES = 30;
	constexpr int SCALE = 32;          // Bewertungspunkte je Stein
#ifndef REVERSI_EVAL_MODEL
#define REVERSI_EVAL_MODEL 1
#endif
#ifndef PE_PATTERNS // Experimente: Musterzahl (11..14) und Zusatzmerkmale (2 oder 4) einzeln setzbar
#define PE_PATTERNS (REVERSI_EVAL_MODEL == 2 ? 14 : 11)
#endif
#ifndef PE_EXTRA
#define PE_EXTRA (REVERSI_EVAL_MODEL == 2 ? 4 : 2)
#endif
	constexpr int PATTERNS = PE_PATTERNS;
	constexpr int SYMMETRIES = 8;
	constexpr int MOBILITY_SIZE = 36;  // 0..35 Zugmoeglichkeiten
	constexpr int POTENTIAL_SIZE = 65; // 0..64 freie Felder neben Gegnersteinen

	// Anzahl Felder je Muster und Offsets in der Gewichtstabelle einer Phase
	constexpr int PATTERN_CELLS[14] = { 9, 10, 10, 8, 8, 8, 8, 7, 6, 5, 4, 10, 10, 10 };
	constexpr int pow3(int n) { return n == 0 ? 1 : 3 * pow3(n - 1); }
	constexpr int patternOffset(int p) { return p == 0 ? 0 : patternOffset(p - 1) + pow3(PATTERN_CELLS[p - 1]); }
	constexpr int MOBILITY_OFFSET = patternOffset(PATTERNS);                    // eigene Zuege, dann Gegnerzuege
	constexpr int POTENTIAL_OFFSET = MOBILITY_OFFSET + 2 * MOBILITY_SIZE;       // eigene, dann Gegner
	constexpr int WEIGHTS_PER_PHASE = PE_EXTRA > 2 ? POTENTIAL_OFFSET + 2 * POTENTIAL_SIZE : POTENTIAL_OFFSET;
	constexpr int EXTRA_FEATURES = PE_EXTRA;
	constexpr int FEATURES = PATTERNS * SYMMETRIES + EXTRA_FEATURES;            // aktive Gewichte je Stellung
	constexpr int EXTRA_OFFSET[4] = { MOBILITY_OFFSET, MOBILITY_OFFSET + MOBILITY_SIZE,
	                                  POTENTIAL_OFFSET, POTENTIAL_OFFSET + POTENTIAL_SIZE };

	inline int phaseOf(u64 P, u64 O)
	{
		const int p = (bb::popcount(P | O) - 4) / 2;
		return p < 0 ? 0 : (p >= PHASES ? PHASES - 1 : p);
	}

	// Kanonische Form einer Stellung: die kleinste der 8 Spiegelungen/Drehungen (fuer Eroeffnungsbuch).
	void canonical(u64& P, u64& O);

	// Indizes der FEATURES aktiven Gewichte einer Stellung (innerhalb der Phasentabelle).
	void features(u64 P, u64 O, uint32_t* out);

	// ---------- Inkrementelle Bewertung (Suche) ----------
	// Statt jede Stellung neu zu zerlegen, fuehrt die Suche die INSTANCES Musterindizes mit und aendert bei
	// jedem Zug nur die Muster, die das gesetzte bzw. die umgedrehten Felder enthalten. Die Indizes zaehlen
	// aus Sicht des Spielers, der an der Wurzel am Zug war (Ziffer 1 = seine Steine, 2 = Gegner); fuer die
	// andere Seite gibt es gespiegelte Gewichtstabellen (Weights::prepare).
	constexpr int INSTANCES = PATTERNS * SYMMETRIES;
	using Indices = uint16_t[INSTANCES];
	void initIndices(u64 P, u64 O, uint16_t* idx);                 // P = Wurzelspieler
	void applyMove(uint16_t* idx, int square, u64 flipped, bool rootMoves);

	// ProbCut-Kalibrierung fuer diese Bewertung (Tiefe 5..13, Phase freie Felder >=44 / 32-43 / <=31)
	struct ProbCutFit { float a = 1, b = 0, sigma = 0; };

	class Weights
	{
	public:
		Weights();

		int evaluate(u64 P, u64 O) const; // Sicht des Spielers am Zug, Einheit 1/SCALE Stein

		// Fuer die inkrementelle Bewertung: Tabellen fuer die Gegenseite anlegen (nach dem Laden automatisch;
		// nach Aenderungen an phase() erneut aufrufen). Gleiches Ergebnis wie evaluate().
		void prepare();
		bool prepared() const { return !wOpp.empty(); }
		int evaluateIndexed(const uint16_t* idx, u64 P, u64 O, bool rootToMove) const;

		bool load(const std::string& path, std::string* error = nullptr);
		bool loadFromMemory(const char* data, size_t size, std::string* error = nullptr);
		bool save(const std::string& path, std::string* error = nullptr) const;

		int16_t* phase(int p) { return w.data() + (size_t)p * WEIGHTS_PER_PHASE; }
		const int16_t* phase(int p) const { return w.data() + (size_t)p * WEIGHTS_PER_PHASE; }

		ProbCutFit probCut[3][9];
		bool hasProbCut = false;
		std::string info; // Beschreibung des Trainingslaufs (Datum, Fehler, Datenmenge)

	private:
		std::vector<int16_t> w;
		std::vector<int16_t> wOpp; // Musterteil mit vertauschten Ziffern 1 <-> 2
	};
}
