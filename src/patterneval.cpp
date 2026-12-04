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

		// Muster aus einer Feldliste (x, y): Bit j = j-tes Feld (fuer die beiden letzten, unregelmaessigen Muster)
		template<int N>
		inline unsigned gather(u64 b, const int (&cells)[N][2])
		{
			unsigned r = 0;
			for (int j = 0; j < N; j++)
				r |= (unsigned)((b >> (cells[j][0] * 8 + cells[j][1])) & 1) << j;
			return r;
		}
		constexpr int NARROW_TRIANGLE[10][2] = { {0,0},{1,0},{2,0},{3,0},{4,0},{0,1},{1,1},{0,2},{0,3},{0,4} };
		constexpr int DIAGONAL_BAND[10][2] = { {0,0},{1,0},{0,1},{1,1},{2,1},{1,2},{2,2},{3,2},{2,3},{3,3} };

		// Muster p (Katalognummer) aus einem (gespiegelten) Brett: Bits der beteiligten Felder, dicht gepackt.
		inline unsigned extract(u64 b, int p)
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
			case 13: // Kreuz: Diagonale a1-d4 und die beiden Nachbardiagonalen
				return (unsigned)((b & 1) | ((b >> 8) & 2) | ((b >> 16) & 4) | ((b >> 24) & 8) | ((b >> 4) & 16)
				                  | ((b >> 12) & 32) | ((b >> 20) & 64) | ((b << 6) & 128) | ((b >> 2) & 256) | ((b >> 10) & 512));
			case 14: return gather(b, NARROW_TRIANGLE); // schmales Dreieck: Rand a1-e1 und a1-a5
			default: return gather(b, DIAGONAL_BAND);   // Diagonalband: Ecke entlang der Hauptdiagonale
			}
		}

		// Zugmoeglichkeiten (eigene/Gegner) und potentielle Mobilitaet (freie Felder neben Gegner-/eigenen Steinen)
		inline void extraFeatures(u64 P, u64 O, int extras, int* out)
		{
			const int mp = popcount(moves(P, O)), mo = popcount(moves(O, P));
			out[0] = mp < MOBILITY_SIZE ? mp : MOBILITY_SIZE - 1;
			out[1] = mo < MOBILITY_SIZE ? mo : MOBILITY_SIZE - 1;
			if (extras > 2)
			{
				const u64 empty = ~(P | O);
				out[2] = popcount(neighbours(O) & empty);
				out[3] = popcount(neighbours(P) & empty);
			}
		}

		// ---------------- Modelle ----------------
		Model makeModel(int id, int patterns, int extras, const char* name)
		{
			Model m;
			m.id = id;
			m.patterns = patterns;
			m.extras = extras;
			m.instances = patterns * SYMMETRIES;
			m.features = m.instances + extras;
			m.name = name;
			int off = 0;
			for (int p = 0; p < patterns; p++) { m.offset[p] = off; off += pow3(CATALOG_CELLS[p]); }
			m.extraOffset[0] = off;
			m.extraOffset[1] = off + MOBILITY_SIZE;
			m.extraOffset[2] = off + 2 * MOBILITY_SIZE;
			m.extraOffset[3] = off + 2 * MOBILITY_SIZE + POTENTIAL_SIZE;
			m.weightsPerPhase = off + 2 * MOBILITY_SIZE + (extras > 2 ? 2 * POTENTIAL_SIZE : 0);
			return m;
		}
		const Model MODELS[] = {
			makeModel(1, 11, 2, "klein (11 Muster)"),
			makeModel(3, 16, 4, "gross (16 Muster)"),
		};

		// Fuer jedes Feld: welche Musterinstanzen es enthalten und mit welchem Stellenwert 3^j (gilt fuer alle
		// Modelle: Instanz i = Muster i / 8, Spiegelung i % 8; ein Modell nutzt nur die ersten Instanzen)
		struct SquareUpdate { uint16_t inst; uint16_t coef; };
		struct UpdateTable
		{
			SquareUpdate u[64][MAX_INSTANCES];
			int n[64][CATALOG + 1] = {}; // n[sq][k] = Eintraege fuer die ersten k Muster
			UpdateTable()
			{
				for (int sq = 0; sq < 64; sq++)
				{
					u64 sym[SYMMETRIES];
					symmetries(1ULL << sq, sym);
					int c = 0;
					for (int p = 0; p < CATALOG; p++)
					{
						for (int s = 0; s < SYMMETRIES; s++)
							if (const unsigned bits = extract(sym[s], p))
							{
								unsigned pw = 1;
								for (unsigned b = bits; b > 1; b >>= 1) pw *= 3; // genau ein Bit gesetzt
								u[sq][c++] = { (uint16_t)(p * SYMMETRIES + s), (uint16_t)pw };
							}
						n[sq][p + 1] = c;
					}
				}
			}
		};
		const UpdateTable UPDATES;

		constexpr char MAGIC[4] = { 'R', 'V', 'P', 'E' }; // Dateiversion = Modellnummer
	}

	const Model* findModel(int id)
	{
		for (const Model& m : MODELS)
			if (m.id == id) return &m;
		return nullptr;
	}

	void canonical(u64& P, u64& O)
	{
		u64 sp[SYMMETRIES], so[SYMMETRIES];
		symmetries(P, sp);
		symmetries(O, so);
		for (int i = 1; i < SYMMETRIES; i++)
			if (sp[i] < P || (sp[i] == P && so[i] < O)) { P = sp[i]; O = so[i]; }
	}

	Weights::Weights(int model) : m(findModel(model) ? findModel(model) : findModel(SMALL_MODEL))
	{
		w.assign((size_t)PHASES * m->weightsPerPhase, 0);
	}

	void Weights::features(u64 P, u64 O, uint32_t* out) const
	{
		u64 sp[SYMMETRIES], so[SYMMETRIES];
		symmetries(P, sp);
		symmetries(O, so);
		int k = 0;
		for (int p = 0; p < m->patterns; p++)
			for (int s = 0; s < SYMMETRIES; s++)
				out[k++] = m->offset[p] + B3.v[extract(sp[s], p)] + 2 * B3.v[extract(so[s], p)];
		int extra[4];
		extraFeatures(P, O, m->extras, extra);
		for (int i = 0; i < m->extras; i++)
			out[k++] = m->extraOffset[i] + extra[i];
	}

	int Weights::evaluate(u64 P, u64 O) const
	{
		uint32_t f[MAX_FEATURES];
		features(P, O, f);
		const int16_t* t = phase(phaseOf(P, O));
		int sum = 0;
		for (int i = 0; i < m->features; i++)
			sum += t[f[i]];
		return sum;
	}

	void Weights::initIndices(u64 P, u64 O, uint16_t* idx) const
	{
		u64 sp[SYMMETRIES], so[SYMMETRIES];
		symmetries(P, sp);
		symmetries(O, so);
		for (int p = 0; p < m->patterns; p++)
			for (int s = 0; s < SYMMETRIES; s++)
				idx[p * SYMMETRIES + s] = (uint16_t)(B3.v[extract(sp[s], p)] + 2 * B3.v[extract(so[s], p)]);
	}

	void Weights::applyMove(uint16_t* idx, int square, u64 flipped, bool rootMoves) const
	{
		const int patterns = m->patterns;
		// gesetztes Feld: leer -> eigene Ziffer (1 = Wurzelspieler, 2 = Gegner)
		const int n = UPDATES.n[square][patterns];
		const SquareUpdate* u = UPDATES.u[square];
		if (rootMoves)
			for (int i = 0; i < n; i++) idx[u[i].inst] += u[i].coef;
		else
			for (int i = 0; i < n; i++) idx[u[i].inst] += 2 * u[i].coef;
		// umgedrehte Steine: 2 -> 1 (Wurzelspieler zieht) bzw. 1 -> 2
		for (; flipped; flipped &= flipped - 1)
		{
			const int sq = lsb(flipped);
			const int k = UPDATES.n[sq][patterns];
			const SquareUpdate* v = UPDATES.u[sq];
			if (rootMoves)
				for (int i = 0; i < k; i++) idx[v[i].inst] -= v[i].coef;
			else
				for (int i = 0; i < k; i++) idx[v[i].inst] += v[i].coef;
		}
	}

	void Weights::prepare()
	{
		wOpp = w;
		for (int ph = 0; ph < PHASES; ph++)
		{
			const int16_t* src = phase(ph);
			int16_t* dst = wOpp.data() + (size_t)ph * m->weightsPerPhase;
			for (int p = 0; p < m->patterns; p++)
			{
				const int size = pow3(CATALOG_CELLS[p]), off = m->offset[p];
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
		const size_t base = (size_t)phaseOf(P, O) * m->weightsPerPhase;
		const int16_t* t = (rootToMove ? w.data() : wOpp.data()) + base;
		int sum = 0;
		for (int p = 0; p < m->patterns; p++)
		{
			const int16_t* tp = t + m->offset[p];
			const uint16_t* ip = idx + p * SYMMETRIES;
			sum += tp[ip[0]] + tp[ip[1]] + tp[ip[2]] + tp[ip[3]] + tp[ip[4]] + tp[ip[5]] + tp[ip[6]] + tp[ip[7]];
		}
		int extra[4];
		extraFeatures(P, O, m->extras, extra);
		const int16_t* te = w.data() + base; // Zusatzmerkmale zaehlen schon aus Sicht des Spielers am Zug
		for (int i = 0; i < m->extras; i++)
			sum += te[m->extraOffset[i] + extra[i]];
		return sum;
	}

	// ---------------- Datei ----------------
	// "RVPE", Version (= Modell), Phasen, Gewichte/Phase, SCALE, ProbCut vorhanden, 3*9*3 float, Infolaenge, Info,
	// int16-Gewichte

	bool Weights::save(const std::string& path, std::string* error) const
	{
		std::ofstream f(path, std::ios::binary | std::ios::trunc);
		if (!f) { if (error) *error = "Datei nicht schreibbar: " + path; return false; }
		const uint32_t head[6] = { (uint32_t)m->id, PHASES, (uint32_t)m->weightsPerPhase, SCALE, hasProbCut ? 1u : 0u, (uint32_t)info.size() };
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
		const Model* model = findModel((int)head[0]);
		if (!model) return fail("unbekanntes Modell " + std::to_string(head[0]) + " - bitte neu trainieren");
		if (head[1] != PHASES || head[2] != (uint32_t)model->weightsPerPhase || head[3] != SCALE)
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
		std::vector<int16_t> nw((size_t)PHASES * model->weightsPerPhase);
		if (!read(nw.data(), nw.size() * sizeof(int16_t))) return fail("Datei zu kurz");
		m = model;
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
