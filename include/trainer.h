#pragma once
// Training der Muster-Bewertung aus den Egaroucid-Trainingsdaten. Keine Abhaengigkeit von Qt.
//
// Datenquellen (unterhalb von dataRoot, alle Ordner "Egaroucid*", erkannt am Inhalt der .txt-Dateien):
//  - Stellung + Wert:  "-XO-...(64 Zeichen) 4"  (X = am Zug, Wert = Endergebnis aus Sicht von X)
//  - Partien:          "f5d6c3..."  im Ordner <N>/ (die ersten N Zuege sind zufaellig -> uebersprungen),
//                      Wert = Endergebnis der Partie (Ordner ohne Zahl, z. B. Egaroucid_Transcript: 20 uebersprungen)
// Je Spielphase werden bis zu positionsPerPhase Stellungen genommen, die Gewichte per Adam gelernt
// (2 % der Daten zur Kontrolle zurueckgehalten), danach ProbCut fuer die neue Bewertung kalibriert.
// Aus den bewerteten Stellungen der ersten Zuege (bis 13 Steine) entsteht zusaetzlich das Eroeffnungsbuch.
// Abgebrochen wird je Phase, wenn der Fehler auf den sauberen Kontrollwerten (bewertete Stellungen) nicht mehr
// sinkt; dieser Fehler ("fehler_sauber" im Log) ist der Vergleichswert zwischen Trainingslaeufen.

#include "patterneval.h"
#include "openingbook.h"
#include <atomic>
#include <functional>
#include <string>

namespace trainer
{
	struct Options
	{
		std::string dataRoot;            // Ordner mit den Egaroucid_Train_Data*-Ordnern
		std::string outputPath;          // Ziel der Gewichtsdatei
		std::string bookPath;            // Ziel des Eroeffnungsbuchs (leer = reversi_book.bin neben outputPath)
		int model = pattern::SMALL_MODEL; // Modell der Bewertung (pattern::findModel)
		int positionsPerPhase = 2000000; // je Phase (2 Steine); ~18 Byte RAM je Stellung (2 Mio -> ~1,1 GB)
		int maxEpochs = 40;              // Durchlaeufe je Phase (bricht frueher ab, wenn nichts mehr besser wird)
		double learningRate = 0.02;      // Adam-Schrittweite in Steinen
		int threads = 0;                 // 0 = alle Kerne
		int calibrationDepth = 13;       // ProbCut-Kalibrierung bis zu dieser Tiefe (0 = keine)
		int calibrationPositions = 300;
		int maxFilesPerSource = 0;       // nur fuer Tests: hoechstens so viele Dateien je Quelle/Ordner (0 = alle)
		std::function<void(const std::string&)> log;                     // eine Zeile (Trainings-Thread!)
		std::function<void(double, const std::string&)> progress;        // Anteil 0..1 + Kurztext
		const std::atomic<bool>* stop = nullptr;                         // true = abbrechen
	};

	struct Report
	{
		bool ok = false;
		std::string message;
		long long positions = 0;
		double validationMae = 0; // mittlerer Fehler in Steinen (Kontrolldaten, alle Phasen)
		double cleanMae = 0;      // nur auf bewerteten Stellungen (vergleichbar zwischen Laeufen)
		double seconds = 0;
	};

	Report run(const Options& o);
}
