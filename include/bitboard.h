#pragma once
// Bitboard-Grundlagen: ein Brett ist ein Paar 64-Bit-Zahlen (eigene Steine P, gegnerische O).
// Feldindex s = x*8 + y  (x = Spalte, y = Zeile). Keine Abhaengigkeit von Qt.

#include <cstdint>
#include <bit>
#if defined(__AVX2__)
#include <immintrin.h>
#endif

namespace bb
{
	using u64 = uint64_t;

	constexpr int SIZE = 8;

	constexpr u64 Y0 = 0x0101010101010101ULL; // y == 0
	constexpr u64 Y7 = 0x8080808080808080ULL; // y == 7
	constexpr u64 X0 = 0x00000000000000FFULL; // x == 0
	constexpr u64 X7 = 0xFF00000000000000ULL; // x == 7

	constexpr int square(int x, int y) { return x * SIZE + y; }
	constexpr u64 bit(int x, int y) { return 1ULL << square(x, y); }
	inline int popcount(u64 b) { return std::popcount(b); }
	inline int lsb(u64 b) { return std::countr_zero(b); }

	// Startaufstellung: Schwarz auf d5/e4, Weiss auf d4/e5.
	constexpr u64 START_BLACK = bit(3, 4) | bit(4, 3);
	constexpr u64 START_WHITE = bit(3, 3) | bit(4, 4);

	// Verschiebt jedes Bit von (x,y) nach (x+DX, y+DY); was vom Brett faellt, verschwindet.
	template<int DX, int DY>
	constexpr u64 shift(u64 b)
	{
		constexpr int d = DX * 8 + DY;
		u64 r;
		if constexpr (d > 0) r = b << d;
		else r = b >> (-d);
		if constexpr (DY > 0) r &= ~Y0;
		if constexpr (DY < 0) r &= ~Y7;
		return r;
	}

	// Zuege in einer Richtung: zusammenhaengende Gegnersteine ab einem eigenen Stein, dahinter ein leeres Feld.
	template<int DX, int DY>
	inline u64 movesInDirection(u64 P, u64 O, u64 empty)
	{
		u64 t = shift<DX, DY>(P) & O;
		t |= shift<DX, DY>(t) & O;
		t |= shift<DX, DY>(t) & O;
		t |= shift<DX, DY>(t) & O;
		t |= shift<DX, DY>(t) & O;
		t |= shift<DX, DY>(t) & O;
		return shift<DX, DY>(t) & empty;
	}

	// Alle legalen Zuege fuer P gegen O.
#if defined(__AVX2__)
	// AVX2: die 4 Richtungsachsen (Verschiebung 1, 8, 9, 7) gleichzeitig, je nach oben und unten; die
	// Gegnerkette wird mit Verdopplung (Kogge-Stone) in 4 statt 6 Schritten verlaengert. Gleiches Ergebnis.
	inline u64 moves(u64 P, u64 O)
	{
		const __m256i shift1 = _mm256_set_epi64x(7, 9, 8, 1);
		const __m256i shift2 = _mm256_set_epi64x(14, 18, 16, 2);
		// Randmasken: Ketten in Zeilenrichtung (y) duerfen nicht ueber den Rand laufen
		const __m256i mask = _mm256_set_epi64x(0x007E7E7E7E7E7E00LL, 0x007E7E7E7E7E7E00LL, 0x00FFFFFFFFFFFF00LL, 0x7E7E7E7E7E7E7E7ELL);
		const __m256i PP = _mm256_set1_epi64x((long long)P);
		const __m256i mO = _mm256_and_si256(_mm256_set1_epi64x((long long)O), mask);
		__m256i fl = _mm256_and_si256(mO, _mm256_sllv_epi64(PP, shift1));
		__m256i fr = _mm256_and_si256(mO, _mm256_srlv_epi64(PP, shift1));
		fl = _mm256_or_si256(fl, _mm256_and_si256(mO, _mm256_sllv_epi64(fl, shift1)));
		fr = _mm256_or_si256(fr, _mm256_and_si256(mO, _mm256_srlv_epi64(fr, shift1)));
		const __m256i preL = _mm256_and_si256(mO, _mm256_sllv_epi64(mO, shift1));
		const __m256i preR = _mm256_srlv_epi64(preL, shift1);
		fl = _mm256_or_si256(fl, _mm256_and_si256(preL, _mm256_sllv_epi64(fl, shift2)));
		fr = _mm256_or_si256(fr, _mm256_and_si256(preR, _mm256_srlv_epi64(fr, shift2)));
		fl = _mm256_or_si256(fl, _mm256_and_si256(preL, _mm256_sllv_epi64(fl, shift2)));
		fr = _mm256_or_si256(fr, _mm256_and_si256(preR, _mm256_srlv_epi64(fr, shift2)));
		__m256i mm = _mm256_or_si256(_mm256_sllv_epi64(fl, shift1), _mm256_srlv_epi64(fr, shift1));
		__m128i m = _mm_or_si128(_mm256_castsi256_si128(mm), _mm256_extracti128_si256(mm, 1));
		m = _mm_or_si128(m, _mm_unpackhi_epi64(m, m));
		return (u64)_mm_cvtsi128_si64(m) & ~(P | O);
	}
#else
	inline u64 moves(u64 P, u64 O)
	{
		const u64 e = ~(P | O);
		return movesInDirection<-1, -1>(P, O, e) | movesInDirection<-1, 0>(P, O, e) | movesInDirection<-1, 1>(P, O, e)
			| movesInDirection<0, -1>(P, O, e) | movesInDirection<0, 1>(P, O, e)
			| movesInDirection<1, -1>(P, O, e) | movesInDirection<1, 0>(P, O, e) | movesInDirection<1, 1>(P, O, e);
	}
#endif

	// Umgedrehte Steine in einer Richtung beim Setzen auf m.
	template<int DX, int DY>
	inline u64 flipsInDirection(u64 P, u64 O, u64 m)
	{
		u64 line = 0;
		u64 x = shift<DX, DY>(m);
		while (x & O)
		{
			line |= x;
			x = shift<DX, DY>(x);
		}
		return (x & P) ? line : 0;
	}

	// Strahlen ab jedem Feld in die 8 Richtungen (ohne das Feld selbst): 4 mit steigenden, 4 mit fallenden Bitnummern.
	struct RayTable
	{
		u64 up[64][4] = {}, down[64][4] = {};
		constexpr RayTable()
		{
			constexpr int DIRS[8][2] = { { 0, 1 }, { 1, 0 }, { 1, 1 }, { 1, -1 }, { 0, -1 }, { -1, 0 }, { -1, -1 }, { -1, 1 } };
			for (int sq = 0; sq < 64; sq++)
				for (int d = 0; d < 8; d++)
				{
					u64 ray = 0;
					for (int x = sq / 8 + DIRS[d][0], y = sq % 8 + DIRS[d][1]; x >= 0 && x < 8 && y >= 0 && y < 8;
					     x += DIRS[d][0], y += DIRS[d][1])
						ray |= 1ULL << (x * 8 + y);
					(d < 4 ? up[sq][d] : down[sq][d - 4]) = ray;
				}
		}
	};
	inline constexpr RayTable RAYS{};

	// Steine, die beim Setzen auf das Feld m (genau ein Bit) umgedreht werden. Ohne Schleifen und Spruenge:
	// je Richtung das erste Feld auf dem Strahl, das kein Gegnerstein ist; ist es ein eigener Stein, wird
	// alles davor umgedreht (steigend: niedrigstes Bit, fallend: hoechstes Bit).
	inline u64 flips(u64 P, u64 O, u64 m)
	{
		const int sq = lsb(m);
		u64 f = 0;
		for (int d = 0; d < 4; d++)
		{
			const u64 up = RAYS.up[sq][d];
			const u64 x = ~O & up;
			const u64 first = x & (0 - x);
			f |= (first - 1) & up & (0 - (u64)((first & P) != 0));

			const u64 down = RAYS.down[sq][d];
			const u64 y = ~O & down;
			const u64 last = y ? (1ULL << (63 - std::countl_zero(y))) : 0;
			f |= down & (0 - (last << 1)) & (0 - (u64)((last & P) != 0));
		}
		return f;
	}

	// Alle Felder, die an ein Feld aus b angrenzen.
	inline u64 neighbours(u64 b)
	{
		return shift<-1, -1>(b) | shift<-1, 0>(b) | shift<-1, 1>(b) | shift<0, -1>(b)
			| shift<0, 1>(b) | shift<1, -1>(b) | shift<1, 0>(b) | shift<1, 1>(b);
	}

	// Bit s gesetzt, wenn das Nachbarfeld (s + Richtung) in b liegt oder ausserhalb des Bretts.
	template<int DX, int DY>
	constexpr u64 neighbourInOrOffBoard(u64 b)
	{
		constexpr u64 off = (DX < 0 ? X0 : 0) | (DX > 0 ? X7 : 0) | (DY < 0 ? Y0 : 0) | (DY > 0 ? Y7 : 0);
		return shift<-DX, -DY>(b) | off;
	}

	// Ein Zug als Ergebnis: neue Stellung aus Sicht des naechsten Spielers (Rollen getauscht).
	struct Position { u64 P, O; };
	inline Position play(u64 P, u64 O, u64 m)
	{
		const u64 f = flips(P, O, m);
		return { O & ~f, P | f | m };
	}
}
