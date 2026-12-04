#pragma once
// Gelernte Stellungsbewertung (Muster-Tabellen wie Logistello/Edax/Egaroucid). Keine Abhaengigkeit von Qt.
//
// Die Bewertung ist eine Summe von Tabellenwerten: Fuer jedes Muster (Ecke 3x3, Rand + 2 X-Felder, Linien,
// Diagonalen, ...) wird jede der 3^n Belegungen (frei / eigener Stein / Gegnerstein) gewichtet. Jedes Muster
// wird in allen 8 Spiegelungen/Drehungen des Bretts gelesen und teilt sich dabei die Gewichte -> die Bewertung
// ist automatisch symmetrisch. Dazu kommen Tabellen fuer die Zahl der Zugmoeglichkeiten (und je nach Modell
// der "potentiellen" Zuege: freie Felder neben Gegnersteinen). Je Spielphase (2 Steine, 30 Phasen) ein Satz.
// Einheit: SCALE Punkte = 1 Stein Differenz am Spielende.
//
// Modelle (stehen in der Gewichtsdatei; ein Programm kann alle gleichzeitig nutzen, z. B. im Vergleich):
//  1 "klein": 11 Muster + Mobilitaet (88 Musterinstanzen, ~10 MB)
//  3 "gross": 16 Muster (+ Dreieck, Rand + Block, Kreuz, schmales Dreieck, Diagonalband) + Mobilitaet +
//             potentielle Mobilitaet (128 Instanzen, ~28 MB)

#include "bitboard.h"
#include <cstdint>
#include <string>
#include <vector>

namespace pattern
{
	using bb::u64;

	constexpr int PHASES = 30;
	constexpr int SCALE = 32;          // Bewertungspunkte je Stein
	constexpr int SYMMETRIES = 8;
	constexpr int MOBILITY_SIZE = 36;  // 0..35 Zugmoeglichkeiten
	constexpr int POTENTIAL_SIZE = 65; // 0..64 freie Felder neben Gegnersteinen

	constexpr int CATALOG = 16;        // alle Mustertypen; ein Modell nimmt die ersten n davon
	constexpr int CATALOG_CELLS[CATALOG] = { 9, 10, 10, 8, 8, 8, 8, 7, 6, 5, 4, 10, 10, 10, 10, 10 };
	constexpr int MAX_INSTANCES = CATALOG * SYMMETRIES;
	constexpr int MAX_FEATURES = MAX_INSTANCES + 4;
	constexpr int pow3(int n) { return n == 0 ? 1 : 3 * pow3(n - 1); }

	constexpr int SMALL_MODEL = 1;
	constexpr int LARGE_MODEL = 3;

	struct Model
	{
		int id = 0;
		int patterns = 0;        // die ersten `patterns` Mustertypen des Katalogs
		int extras = 0;          // 2: Mobilitaet beider Seiten, 4: + potentielle Mobilitaet
		int instances = 0;       // patterns * SYMMETRIES
		int features = 0;        // aktive Gewichte je Stellung
		int offset[CATALOG] = {};// Beginn jedes Musters in der Phasentabelle
		int extraOffset[4] = {};
		int weightsPerPhase = 0;
		const char* name = "";
	};
	const Model* findModel(int id); // nullptr = unbekannt

	inline int phaseOf(u64 P, u64 O)
	{
		const int p = (bb::popcount(P | O) - 4) / 2;
		return p < 0 ? 0 : (p >= PHASES ? PHASES - 1 : p);
	}

	// Kanonische Form einer Stellung: die kleinste der 8 Spiegelungen/Drehungen (fuer Eroeffnungsbuch).
	void canonical(u64& P, u64& O);

	// Musterindizes je Instanz (inkrementelle Bewertung in der Suche, siehe Weights::initIndices)
	using Indices = uint16_t[MAX_INSTANCES];

	// ProbCut-Kalibrierung fuer diese Bewertung (Tiefe 5..13, Phase freie Felder >=44 / 32-43 / <=31)
	struct ProbCutFit { float a = 1, b = 0, sigma = 0; };

	class Weights
	{
	public:
		explicit Weights(int model = SMALL_MODEL);

		const Model& model() const { return *m; }
		int evaluate(u64 P, u64 O) const; // Sicht des Spielers am Zug, Einheit 1/SCALE Stein
		void features(u64 P, u64 O, uint32_t* out) const; // model().features Indizes (Training)

		// ---------- Inkrementelle Bewertung (Suche) ----------
		// Statt jede Stellung neu zu zerlegen, fuehrt die Suche die Musterindizes mit und aendert bei jedem Zug
		// nur die Muster, die das gesetzte bzw. die umgedrehten Felder enthalten. Die Indizes zaehlen aus Sicht
		// des Spielers, der beim initIndices am Zug war (Ziffer 1 = seine Steine, 2 = Gegner); fuer die andere
		// Seite gibt es gespiegelte Tabellen (prepare, nach dem Laden automatisch). Gleiches Ergebnis wie evaluate().
		void prepare();
		bool prepared() const { return !wOpp.empty(); }
		void initIndices(u64 P, u64 O, uint16_t* idx) const;
		void applyMove(uint16_t* idx, int square, u64 flipped, bool rootMoves) const;
		int evaluateIndexed(const uint16_t* idx, u64 P, u64 O, bool rootToMove) const;

		bool load(const std::string& path, std::string* error = nullptr);
		bool loadFromMemory(const char* data, size_t size, std::string* error = nullptr);
		bool save(const std::string& path, std::string* error = nullptr) const;

		int16_t* phase(int p) { return w.data() + (size_t)p * m->weightsPerPhase; }
		const int16_t* phase(int p) const { return w.data() + (size_t)p * m->weightsPerPhase; }

		ProbCutFit probCut[3][9];
		bool hasProbCut = false;
		std::string info; // Beschreibung des Trainingslaufs (Datum, Fehler, Datenmenge)

	private:
		const Model* m;
		std::vector<int16_t> w;
		std::vector<int16_t> wOpp; // Musterteil mit vertauschten Ziffern 1 <-> 2
	};
}
