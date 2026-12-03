#include "patterneval.h"
#include <array>
#include <utility>
#include <cstring>
#include <fstream>

namespace pattern
{
	using namespace bb;

	namespace
	{
		// Binaerzahl -> gleiche Ziffern als Zahl zur Basis 3 (fuer bis zu 10 Felder)
		struct Base3Table
		{
			uint16_t v[1024];
			constexpr Base3Table() : v()
			{
				for (int i = 0; i < 1024; i++)
				{
					int r = 0, p = 1;
					for (int b = 0; b < 10; b++, p *= 3)
						if (i >> b & 1) r += p;
					v[i] = (uint16_t)r;
				}
			}
		};
		constexpr Base3Table B3;

		// --- die 8 Symmetrien des Bretts (Feld = x*8 + y; Byte = Spalte, Bit im Byte = Zeile) ---
		inline u64 flipX(u64 b) // Spalten spiegeln = Bytes umdrehen
		{
			b = ((b >> 8) & 0x00FF00FF00FF00FFULL) | ((b & 0x00FF00FF00FF00FFULL) << 8);
			b = ((b >> 16) & 0x0000FFFF0000FFFFULL) | ((b & 0x0000FFFF0000FFFFULL) << 16);
			return (b >> 32) | (b << 32);
		}
		inline u64 flipY(u64 b) // Zeilen spiegeln = Bits in jedem Byte umdrehen
		{
			b = ((b >> 1) & 0x5555555555555555ULL) | ((b & 0x5555555555555555ULL) << 1);
			b = ((b >> 2) & 0x3333333333333333ULL) | ((b & 0x3333333333333333ULL) << 2);
			return ((b >> 4) & 0x0F0F0F0F0F0F0F0FULL) | ((b & 0x0F0F0F0F0F0F0F0FULL) << 4);
		}
		inline u64 transpose(u64 b) // x und y tauschen
		{
			u64 t;
			t = 0x0F0F0F0F00000000ULL & (b ^ (b << 28)); b ^= t ^ (t >> 28);
			t = 0x3333000033330000ULL & (b ^ (b << 14)); b ^= t ^ (t >> 14);
			t = 0x5500550055005500ULL & (b ^ (b << 7));  b ^= t ^ (t >> 7);
			return b;
		}
		inline void symmetries(u64 b, u64 out[SYMMETRIES])
		{
			out[0] = b;
			out[1] = flipX(b);
			out[2] = flipY(b);
			out[3] = flipY(out[1]);
			for (int i = 0; i < 4; i++) out[4 + i] = transpose(out[i]);
		}

		// Diagonale (x == y) bzw. Nebendiagonale y = x + d, Laenge n: Bits nach unten einsammeln
		constexpr u64 DIAG = 0x8040201008040201ULL;
		constexpr u64 GATHER = 0x0101010101010101ULL;
		inline unsigned diag(u64 b, int d, int n)
		{
			const u64 mask = n == 8 ? DIAG : (DIAG & ((1ULL << (9 * (n - 1) + 1)) - 1));
			return (unsigned)((((b >> d) & mask) * GATHER) >> 56) & ((1u << n) - 1);
		}

		// Muster p aus einem (gespiegelten) Brett: Bits der beteiligten Felder, dicht gepackt.
		// Als Template, damit jede Musterschleife ohne Fallunterscheidung uebersetzt wird (schneller).
		template<int p>
		inline unsigned extractT(u64 b)
		{
			switch (p)
			{
			case 0: return (unsigned)((b & 7) | ((b >> 5) & 0x38) | ((b >> 10) & 0x1C0));  // Ecke 3x3
			case 1: return (unsigned)((b & 31) | ((b >> 3) & 0x3E0));                      // Ecke 2x5
			case 2: return (unsigned)((b & 0xFF) | ((b >> 1) & 0x100) | ((b >> 5) & 0x200)); // Rand + 2 X
			case 3: return (unsigned)(b >> 8) & 0xFF;                                      // Linie 2
			case 4: return (unsigned)(b >> 16) & 0xFF;                                     // Linie 3
			case 5: return (unsigned)(b >> 24) & 0xFF;                                     // Linie 4
			case 6: return diag(b, 0, 8);
			case 7: return diag(b, 1, 7);
			case 8: return diag(b, 2, 6);
			case 9: return diag(b, 3, 5);
			case 10: return diag(b, 4, 4);
			case 11: // Ecken-Dreieck: Felder mit x + y <= 3
				return (unsigned)((b & 15) | ((b >> 4) & 0x70) | ((b >> 9) & 0x180) | ((b >> 15) & 0x200));
			case 12: // Rand + Block: Rand x = 0,2,3,4,5,7 und darunter x = 2..5
				return (unsigned)((b & 1) | ((b >> 15) & 2) | ((b >> 22) & 4) | ((b >> 29) & 8) | ((b >> 36) & 16)
				                  | ((b >> 51) & 32) | ((b >> 11) & 64) | ((b >> 18) & 128) | ((b >> 25) & 256) | ((b >> 32) & 512));
			default: // Kreuz: Diagonale a1-d4 und die beiden Nachbardiagonalen
				return (unsigned)((b & 1) | ((b >> 8) & 2) | ((b >> 16) & 4) | ((b >> 24) & 8) | ((b >> 4) & 16)
				                  | ((b >> 12) & 32) | ((b >> 20) & 64) | ((b << 6) & 128) | ((b >> 2) & 256) | ((b >> 10) & 512));
			}
		}

		inline unsigned extract(u64 b, int p)
		{
			switch (p)
			{
			case 0: return extractT<0>(b);   case 1: return extractT<1>(b);   case 2: return extractT<2>(b);
			case 3: return extractT<3>(b);   case 4: return extractT<4>(b);   case 5: return extractT<5>(b);
			case 6: return extractT<6>(b);   case 7: return extractT<7>(b);   case 8: return extractT<8>(b);
			case 9: return extractT<9>(b);   case 10: return extractT<10>(b); case 11: return extractT<11>(b);
			case 12: return extractT<12>(b); default: return extractT<13>(b);
			}
		}

		constexpr std::array<int, PATTERNS> OFFSETS = [] {
			std::array<int, PATTERNS> o{};
			for (int p = 0; p < PATTERNS; p++) o[p] = patternOffset(p);
			return o;
		}();

		// Zugmoeglichkeiten (eigene/Gegner) und potentielle Mobilitaet (freie Felder neben Gegner-/eigenen Steinen)
		inline void extraFeatures(u64 P, u64 O, int* out) // out: 4 Plaetze
		{
			const u64 empty = ~(P | O);
			const int mp = popcount(moves(P, O)), mo = popcount(moves(O, P));
			out[0] = mp < MOBILITY_SIZE ? mp : MOBILITY_SIZE - 1;
			out[1] = mo < MOBILITY_SIZE ? mo : MOBILITY_SIZE - 1;
			if (EXTRA_FEATURES > 2)
			{
				out[2] = popcount(neighbours(O) & empty);
				out[3] = popcount(neighbours(P) & empty);
			}
		}

		constexpr char MAGIC[4] = { 'R', 'V', 'P', 'E' };
		// Dateiversion = Modell (1: 11 Muster + Mobilitaet, sonst 2)
		constexpr uint32_t VERSION = (PATTERNS == 11 && EXTRA_FEATURES == 2) ? 1 : 2;
	}

	void canonical(u64& P, u64& O)
	{
		u64 sp[SYMMETRIES], so[SYMMETRIES];
		symmetries(P, sp);
		symmetries(O, so);
		for (int i = 1; i < SYMMETRIES; i++)
			if (sp[i] < P || (sp[i] == P && so[i] < O)) { P = sp[i]; O = so[i]; }
	}

	// ---------------- inkrementelle Bewertung ----------------

	namespace
	{
		struct SquareUpdate { uint16_t inst; uint16_t coef; };
		constexpr int MAX_UPDATES = INSTANCES; // obere Grenze: jede Instanz enthaelt das Feld hoechstens einmal

		// Fuer jedes Feld: welche Musterinstanzen es enthalten und mit welchem Stellenwert 3^j
		struct UpdateTable
		{
			SquareUpdate u[64][MAX_UPDATES];
			int n[64] = {};
			UpdateTable()
			{
				for (int sq = 0; sq < 64; sq++)
				{
					u64 sym[SYMMETRIES];
					symmetries(1ULL << sq, sym);
					for (int p = 0; p < PATTERNS; p++)
						for (int s = 0; s < SYMMETRIES; s++)
							if (const unsigned bits = extract(sym[s], p))
								u[sq][n[sq]++] = { (uint16_t)(p * SYMMETRIES + s), B3.v[bits] };
				}
			}
		};
		const UpdateTable UPDATES;

		constexpr std::array<int, INSTANCES> INSTANCE_OFFSET = [] {
			std::array<int, INSTANCES> o{};
			for (int i = 0; i < INSTANCES; i++) o[i] = patternOffset(i / SYMMETRIES);
			return o;
		}();
	}

	void initIndices(u64 P, u64 O, uint16_t* idx)
	{
		u64 sp[SYMMETRIES], so[SYMMETRIES];
		symmetries(P, sp);
		symmetries(O, so);
		for (int p = 0; p < PATTERNS; p++)
			for (int s = 0; s < SYMMETRIES; s++)
				idx[p * SYMMETRIES + s] = (uint16_t)(B3.v[extract(sp[s], p)] + 2 * B3.v[extract(so[s], p)]);
	}

	void applyMove(uint16_t* idx, int square, u64 flipped, bool rootMoves)
	{
		// gesetztes Feld: leer -> eigene Ziffer (1 = Wurzelspieler, 2 = Gegner)
		const int n = UPDATES.n[square];
		const SquareUpdate* u = UPDATES.u[square];
		if (rootMoves)
			for (int i = 0; i < n; i++) idx[u[i].inst] += u[i].coef;
		else
			for (int i = 0; i < n; i++) idx[u[i].inst] += 2 * u[i].coef;
		// umgedrehte Steine: 2 -> 1 (Wurzelspieler zieht) bzw. 1 -> 2
		for (; flipped; flipped &= flipped - 1)
		{
			const int sq = lsb(flipped);
			const int m = UPDATES.n[sq];
			const SquareUpdate* v = UPDATES.u[sq];
			if (rootMoves)
				for (int i = 0; i < m; i++) idx[v[i].inst] -= v[i].coef;
			else
				for (int i = 0; i < m; i++) idx[v[i].inst] += v[i].coef;
		}
	}

	void Weights::prepare()
	{
		wOpp = w;
		for (int ph = 0; ph < PHASES; ph++)
		{
			const int16_t* src = phase(ph);
			int16_t* dst = wOpp.data() + (size_t)ph * WEIGHTS_PER_PHASE;
			for (int p = 0; p < PATTERNS; p++)
			{
				const int size = pow3(PATTERN_CELLS[p]), off = patternOffset(p);
				for (int i = 0; i < size; i++)
				{
					int swapped = 0;
					for (int r = i, pw = 1; r; r /= 3, pw *= 3)
						swapped += (r % 3 == 1 ? 2 : r % 3 == 2 ? 1 : 0) * pw;
					dst[off + i] = src[off + swapped];
				}
			}
		}
	}

	int Weights::evaluateIndexed(const uint16_t* idx, u64 P, u64 O, bool rootToMove) const
	{
		const size_t base = (size_t)phaseOf(P, O) * WEIGHTS_PER_PHASE;
		const int16_t* t = (rootToMove ? w.data() : wOpp.data()) + base;
		int sum = 0;
		for (int i = 0; i < INSTANCES; i++)
			sum += t[INSTANCE_OFFSET[i] + idx[i]];
		int extra[4];
		extraFeatures(P, O, extra);
		const int16_t* te = w.data() + base; // Zusatzmerkmale zaehlen schon aus Sicht des Spielers am Zug
		for (int i = 0; i < EXTRA_FEATURES; i++)
			sum += te[EXTRA_OFFSET[i] + extra[i]];
		return sum;
	}

	void features(u64 P, u64 O, uint32_t* out)
	{
		u64 sp[SYMMETRIES], so[SYMMETRIES];
		symmetries(P, sp);
		symmetries(O, so);
		int k = 0;
		for (int p = 0; p < PATTERNS; p++)
			for (int s = 0; s < SYMMETRIES; s++)
				out[k++] = OFFSETS[p] + B3.v[extract(sp[s], p)] + 2 * B3.v[extract(so[s], p)];
		int extra[4];
		extraFeatures(P, O, extra);
		for (int i = 0; i < EXTRA_FEATURES; i++)
			out[k++] = EXTRA_OFFSET[i] + extra[i];
	}

	Weights::Weights() : w((size_t)PHASES * WEIGHTS_PER_PHASE, 0) {}

	int Weights::evaluate(u64 P, u64 O) const
	{
		const int16_t* t = phase(phaseOf(P, O));
		u64 sp[SYMMETRIES], so[SYMMETRIES];
		symmetries(P, sp);
		symmetries(O, so);
		int sum = 0;
		[&]<int... Ps>(std::integer_sequence<int, Ps...>) {
			([&] {
				const int16_t* tp = t + OFFSETS[Ps];
				for (int s = 0; s < SYMMETRIES; s++)
					sum += tp[B3.v[extractT<Ps>(sp[s])] + 2 * B3.v[extractT<Ps>(so[s])]];
			}(), ...);
		}(std::make_integer_sequence<int, PATTERNS>{});
		int extra[4];
		extraFeatures(P, O, extra);
		for (int i = 0; i < EXTRA_FEATURES; i++)
			sum += t[EXTRA_OFFSET[i] + extra[i]];
		return sum;
	}

	// ---------------- Datei ----------------
	// "RVPE", Version, Phasen, Gewichte/Phase, SCALE, ProbCut vorhanden, 3*9*3 float, Infolaenge, Info, int16-Gewichte

	bool Weights::save(const std::string& path, std::string* error) const
	{
		std::ofstream f(path, std::ios::binary | std::ios::trunc);
		if (!f) { if (error) *error = "Datei nicht schreibbar: " + path; return false; }
		const uint32_t head[6] = { VERSION, PHASES, WEIGHTS_PER_PHASE, SCALE, hasProbCut ? 1u : 0u, (uint32_t)info.size() };
		f.write(MAGIC, 4);
		f.write((const char*)head, sizeof head);
		for (const auto& row : probCut)
			for (const ProbCutFit& pf : row)
			{
				const float v[3] = { pf.a, pf.b, pf.sigma };
				f.write((const char*)v, sizeof v);
			}
		f.write(info.data(), (std::streamsize)info.size());
		f.write((const char*)w.data(), (std::streamsize)(w.size() * sizeof(int16_t)));
		if (!f) { if (error) *error = "Schreibfehler: " + path; return false; }
		return true;
	}

	bool Weights::loadFromMemory(const char* data, size_t size, std::string* error)
	{
		auto fail = [&](const std::string& msg) { if (error) *error = msg; return false; };
		size_t pos = 0;
		auto read = [&](void* dst, size_t n) {
			if (pos + n > size) return false;
			std::memcpy(dst, data + pos, n);
			pos += n;
			return true;
		};
		char magic[4];
		uint32_t head[6];
		if (!read(magic, 4) || std::memcmp(magic, MAGIC, 4) != 0) return fail("keine Reversi-Gewichtsdatei");
		if (!read(head, sizeof head)) return fail("Datei zu kurz");
		if (head[0] != VERSION)
			return fail("Gewichtsdatei von einem anderen Modell (Version " + std::to_string(head[0]) + ") - bitte neu trainieren");
		if (head[1] != PHASES || head[2] != WEIGHTS_PER_PHASE || head[3] != SCALE)
			return fail("Gewichtsdatei passt nicht zu dieser Programmversion - bitte neu trainieren");
		ProbCutFit pc[3][9];
		for (auto& row : pc)
			for (ProbCutFit& pf : row)
			{
				float v[3];
				if (!read(v, sizeof v)) return fail("Datei zu kurz");
				pf = { v[0], v[1], v[2] };
			}
		std::string inf(head[5], '\0');
		if (!read(inf.data(), inf.size())) return fail("Datei zu kurz");
		std::vector<int16_t> nw((size_t)PHASES * WEIGHTS_PER_PHASE);
		if (!read(nw.data(), nw.size() * sizeof(int16_t))) return fail("Datei zu kurz");
		w.swap(nw);
		std::memcpy(probCut, pc, sizeof pc);
		hasProbCut = head[4] != 0;
		info = inf;
		prepare();
		return true;
	}

	bool Weights::load(const std::string& path, std::string* error)
	{
		std::ifstream f(path, std::ios::binary);
		if (!f) { if (error) *error = "Datei nicht gefunden: " + path; return false; }
		std::vector<char> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		return loadFromMemory(buf.data(), buf.size(), error);
	}
}
