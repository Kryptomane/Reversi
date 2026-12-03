#pragma once
// Eroeffnungsbuch: Wert jeder Stellung der ersten Zuege aus Sicht des Spielers am Zug (Endergebnis in
// Steinen, durchgerechnet von Egaroucid Stufe 17 und per Negamax zusammengefasst). Gespeichert in
// kanonischer Form (kleinste der 8 Spiegelungen) -> jede Stellung nur einmal; je Stellung nur ein 64-Bit-
// Schluessel (Hash) + Wert = 9 Byte. Keine Abhaengigkeit von Qt.

#include "bitboard.h"
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace book
{
	using bb::u64;

	struct Entry { u64 P, O; int8_t value; };  // fuer build()
	struct Stored { u64 key; int8_t value; };

	struct Choice
	{
		int move = -1;    // -1 = Stellung/Nachfolger nicht (vollstaendig) im Buch
		int value = 0;    // erwartetes Endergebnis in Steinen aus Sicht des Spielers am Zug
		int candidates = 0; // so viele Zuege sind gleich gut (Zufallsauswahl darunter)
	};

	class Book
	{
	public:
		// Eintraege in beliebiger Reihenfolge (P,O werden kanonisiert, Doppelte entfernt).
		void build(std::vector<Entry> entries);

		bool lookup(u64 P, u64 O, int& value) const;
		// Bester Zug, wenn ALLE Nachfolger im Buch stehen; bei Gleichstand zufaellig.
		Choice choose(u64 P, u64 O, std::mt19937& rng) const;

		size_t size() const { return entries.size(); }
		int maxDiscs() const { return maxDiscCount; }

		bool load(const std::string& path, std::string* error = nullptr);
		bool loadFromMemory(const char* data, size_t size, std::string* error = nullptr);
		bool save(const std::string& path, std::string* error = nullptr) const;

		std::string info;

	private:
		static u64 key(u64 P, u64 O); // kanonisieren + hashen
		std::vector<Stored> entries;  // sortiert nach key
		int maxDiscCount = 0;
	};
}
