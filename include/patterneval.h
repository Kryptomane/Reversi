#pragma once
// Gelernte Stellungsbewertung (Muster-Tabellen wie Logistello/Edax/Egaroucid). Keine Abhaengigkeit von Qt.
//
// Die Bewertung ist eine Summe von Tabellenwerten: Fuer 11 Muster (Ecke 3x3, Ecke 2x5, Rand + 2 X-Felder,
// Linien, Diagonalen) wird jede der 3^n Belegungen (frei / eigener Stein / Gegnerstein) gewichtet. Jedes
// Muster wird in allen 8 Spiegelungen/Drehungen des Bretts gelesen und teilt sich dabei die Gewichte ->
// die Bewertung ist automatisch symmetrisch. Dazu kommen Tabellen fuer die Zahl der Zugmoeglichkeiten.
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
	constexpr int PATTERNS = 11;
	constexpr int SYMMETRIES = 8;
	constexpr int MOBILITY_SIZE = 36;  // 0..35 Zugmoeglichkeiten

	// Anzahl Felder je Muster und Offsets in der Gewichtstabelle einer Phase
	constexpr int PATTERN_CELLS[PATTERNS] = { 9, 10, 10, 8, 8, 8, 8, 7, 6, 5, 4 };
	constexpr int pow3(int n) { return n == 0 ? 1 : 3 * pow3(n - 1); }
	constexpr int patternOffset(int p) { return p == 0 ? 0 : patternOffset(p - 1) + pow3(PATTERN_CELLS[p - 1]); }
	constexpr int MOBILITY_OFFSET = patternOffset(PATTERNS);            // eigene Zuege
	constexpr int WEIGHTS_PER_PHASE = MOBILITY_OFFSET + 2 * MOBILITY_SIZE; // + Gegnerzuege
	constexpr int FEATURES = PATTERNS * SYMMETRIES + 2;                    // aktive Gewichte je Stellung

	inline int phaseOf(u64 P, u64 O)
	{
		const int p = (bb::popcount(P | O) - 4) / 2;
		return p < 0 ? 0 : (p >= PHASES ? PHASES - 1 : p);
	}

	// Indizes der FEATURES aktiven Gewichte einer Stellung (innerhalb der Phasentabelle).
	void features(u64 P, u64 O, uint32_t* out);

	// ProbCut-Kalibrierung fuer diese Bewertung (Tiefe 5..13, Phase freie Felder >=44 / 32-43 / <=31)
	struct ProbCutFit { float a = 1, b = 0, sigma = 0; };

	class Weights
	{
	public:
		Weights();

		int evaluate(u64 P, u64 O) const; // Sicht des Spielers am Zug, Einheit 1/SCALE Stein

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
	};
}
