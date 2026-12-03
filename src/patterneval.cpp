#include "patterneval.h"
#include <array>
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

		// Muster p aus einem (gespiegelten) Brett: Bits der beteiligten Felder, dicht gepackt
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
			default: return diag(b, 4, 4);
			}
		}

		constexpr std::array<int, PATTERNS> OFFSETS = [] {
			std::array<int, PATTERNS> o{};
			for (int p = 0; p < PATTERNS; p++) o[p] = patternOffset(p);
			return o;
		}();

		constexpr char MAGIC[4] = { 'R', 'V', 'P', 'E' };
		constexpr uint32_t VERSION = 1;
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
		const int mp = popcount(moves(P, O)), mo = popcount(moves(O, P));
		out[k++] = MOBILITY_OFFSET + (mp < MOBILITY_SIZE ? mp : MOBILITY_SIZE - 1);
		out[k++] = MOBILITY_OFFSET + MOBILITY_SIZE + (mo < MOBILITY_SIZE ? mo : MOBILITY_SIZE - 1);
	}

	Weights::Weights() : w((size_t)PHASES * WEIGHTS_PER_PHASE, 0) {}

	int Weights::evaluate(u64 P, u64 O) const
	{
		const int16_t* t = phase(phaseOf(P, O));
		u64 sp[SYMMETRIES], so[SYMMETRIES];
		symmetries(P, sp);
		symmetries(O, so);
		int sum = 0;
		for (int p = 0; p < PATTERNS; p++)
		{
			const int16_t* tp = t + OFFSETS[p];
			for (int s = 0; s < SYMMETRIES; s++)
				sum += tp[B3.v[extract(sp[s], p)] + 2 * B3.v[extract(so[s], p)]];
		}
		const int mp = popcount(moves(P, O)), mo = popcount(moves(O, P));
		sum += t[MOBILITY_OFFSET + (mp < MOBILITY_SIZE ? mp : MOBILITY_SIZE - 1)];
		sum += t[MOBILITY_OFFSET + MOBILITY_SIZE + (mo < MOBILITY_SIZE ? mo : MOBILITY_SIZE - 1)];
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
		auto fail = [&](const char* msg) { if (error) *error = msg; return false; };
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
		if (head[0] != VERSION || head[1] != PHASES || head[2] != WEIGHTS_PER_PHASE || head[3] != SCALE)
			return fail("Gewichtsdatei passt nicht zu dieser Programmversion");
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
