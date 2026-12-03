#include "openingbook.h"
#include "patterneval.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

namespace book
{
	using namespace bb;

	namespace
	{
		constexpr char MAGIC[4] = { 'R', 'V', 'B', 'K' };
		constexpr uint32_t VERSION = 2;
		constexpr size_t RECORD = 9;
		u64 mix(u64 x)
		{
			x ^= x >> 33; x *= 0xff51afd7ed558ccdULL;
			x ^= x >> 33; x *= 0xc4ceb9fe1a85ec53ULL;
			return x ^ (x >> 33);
		}
		bool lessKey(const Stored& a, const Stored& b) { return a.key < b.key; }
	}

	u64 Book::key(u64 P, u64 O)
	{
		pattern::canonical(P, O);
		return mix(P ^ mix(O + 0x9E3779B97F4A7C15ULL));
	}

	void Book::build(std::vector<Entry> e)
	{
		maxDiscCount = 0;
		std::vector<Stored> s;
		s.reserve(e.size());
		for (const Entry& x : e)
		{
			s.push_back({ key(x.P, x.O), x.value });
			maxDiscCount = std::max(maxDiscCount, popcount(x.P | x.O));
		}
		std::sort(s.begin(), s.end(), lessKey);
		s.erase(std::unique(s.begin(), s.end(), [](const Stored& a, const Stored& b) { return a.key == b.key; }), s.end());
		entries = std::move(s);
	}

	bool Book::lookup(u64 P, u64 O, int& value) const
	{
		const Stored k{ key(P, O), 0 };
		auto it = std::lower_bound(entries.begin(), entries.end(), k, lessKey);
		if (it == entries.end() || it->key != k.key)
			return false;
		value = it->value;
		return true;
	}

	Choice Book::choose(u64 P, u64 O, std::mt19937& rng) const
	{
		Choice c;
		if (entries.empty() || popcount(P | O) + 1 > maxDiscCount)
			return c;
		int best = -1000;
		std::vector<int> bestMoves;
		for (u64 mv = moves(P, O); mv; mv &= mv - 1)
		{
			const int sq = lsb(mv);
			const Position n = play(P, O, 1ULL << sq);
			int v;
			if (!lookup(n.P, n.O, v))
			{
				// Gegner muss passen: dann steht die Stellung mit uns am Zug im Buch
				if (moves(n.P, n.O) || !lookup(n.O, n.P, v))
					return Choice(); // Luecke im Buch -> lieber rechnen
				v = -v;
			}
			v = -v; // Wert aus unserer Sicht
			if (v > best) { best = v; bestMoves.clear(); }
			if (v == best) bestMoves.push_back(sq);
		}
		if (bestMoves.empty())
			return c;
		c.move = bestMoves[rng() % bestMoves.size()];
		c.value = best;
		c.candidates = (int)bestMoves.size();
		return c;
	}

	bool Book::save(const std::string& path, std::string* error) const
	{
		std::ofstream f(path, std::ios::binary | std::ios::trunc);
		if (!f) { if (error) *error = "Datei nicht schreibbar: " + path; return false; }
		const uint32_t head[4] = { VERSION, (uint32_t)entries.size(), (uint32_t)info.size(), (uint32_t)maxDiscCount };
		f.write(MAGIC, 4);
		f.write((const char*)head, sizeof head);
		f.write(info.data(), (std::streamsize)info.size());
		for (const Stored& e : entries)
		{
			f.write((const char*)&e.key, 8);
			f.write((const char*)&e.value, 1);
		}
		if (!f) { if (error) *error = "Schreibfehler: " + path; return false; }
		return true;
	}

	bool Book::loadFromMemory(const char* data, size_t size, std::string* error)
	{
		auto fail = [&](const char* msg) { if (error) *error = msg; return false; };
		uint32_t head[4];
		if (size < 4 + sizeof head || std::memcmp(data, MAGIC, 4) != 0) return fail("keine Reversi-Buchdatei");
		std::memcpy(head, data + 4, sizeof head);
		if (head[0] != VERSION) return fail("Buchdatei passt nicht zu dieser Programmversion");
		size_t pos = 4 + sizeof head;
		if (pos + head[2] + (size_t)head[1] * RECORD > size) return fail("Buchdatei zu kurz");
		std::string inf(data + pos, head[2]);
		pos += head[2];
		std::vector<Stored> e(head[1]);
		for (Stored& x : e)
		{
			std::memcpy(&x.key, data + pos, 8);
			std::memcpy(&x.value, data + pos + 8, 1);
			pos += RECORD;
		}
		entries.swap(e);
		info = inf;
		maxDiscCount = (int)head[3];
		return true;
	}

	bool Book::load(const std::string& path, std::string* error)
	{
		std::ifstream f(path, std::ios::binary);
		if (!f) { if (error) *error = "Datei nicht gefunden: " + path; return false; }
		std::vector<char> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		return loadFromMemory(buf.data(), buf.size(), error);
	}
}
