#include "trainer.h"
#include "engine.h"
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>
#include <vector>

namespace trainer
{
	using namespace bb;
	using namespace pattern;
	namespace fs = std::filesystem;

	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr int VALIDATION_EVERY = 50;   // jede 50. Stellung = 2 % Kontrolldaten
		constexpr int BATCH = 65536;
		constexpr float L2 = 1e-5f;
		constexpr int PATIENCE = 3;            // Epochen ohne Verbesserung bis zum Abbruch
		constexpr int FIRST_PHASE = 10;        // Start in der Mitte (viele Daten), dann nach aussen
		constexpr int MIN_SAMPLES = 2000;
		constexpr size_t MIN_CLEAN_VALIDATION = 500; // genug saubere Kontrollwerte -> danach wird abgebrochen
		// Partien ohne Ordner <N>: Zahl der Zufallszuege unbekannt (Egaroucid_Transcript: 10..19) -> 20 ueberspringen
		constexpr int UNKNOWN_SKIP = 20;
		// Egaroucid hat die ersten Zuege per Negamax durchgerechnet (Stufe 17). Bis 13 Steine sind alle
		// Nachfolger enthalten (gemessen), 14/15 nur teilweise -> nur bis 13 ins Buch (Buch bis Zug 9).
		constexpr int BOOK_MAX_DISCS = 13;      // weniger: Gewichte der Nachbarphase uebernehmen

		std::string fmt(double v, int prec)
		{
			std::ostringstream s;
			s.setf(std::ios::fixed);
			s.precision(prec);
			s << v;
			return s.str();
		}

		// Arbeit auf alle Threads verteilen: fn(begin, end, threadIndex)
		template<class F>
		void parallelFor(int threads, size_t n, F&& fn)
		{
			if (threads <= 1 || n < 4096) { fn(size_t(0), n, 0); return; }
			std::vector<std::thread> pool;
			const size_t chunk = (n + threads - 1) / threads;
			for (int t = 1; t < threads; t++)
			{
				const size_t b = std::min(n, chunk * t), e = std::min(n, chunk * (t + 1));
				pool.emplace_back([&fn, b, e, t]() { fn(b, e, t); });
			}
			fn(size_t(0), std::min(n, chunk), 0);
			for (auto& th : pool) th.join();
		}

		struct PhaseData
		{
			std::vector<u64> P, O;
			std::vector<int8_t> y;
			std::vector<uint8_t> clean; // 1 = bewertete Stellung (exakt bzw. Stufe-17-Selbstspiel), 0 = aus Partien
			long long seen = 0;
		};


		struct DataFile
		{
			fs::path path;
			int skip = 0; // Partien: so viele Zufallszuege am Anfang ueberspringen
		};

		class Run
		{
		public:
			explicit Run(const Options& opt) : o(opt)
			{
				threads = o.threads > 0 ? o.threads : std::max(1, (int)std::thread::hardware_concurrency());
			}

			Report execute();

		private:
			const Options& o;
			int threads = 1;
			PhaseData data[PHASES];
			std::vector<book::Entry> bookEntries;
			std::mt19937_64 rng{ 20261202 };
			Clock::time_point start = Clock::now();

			void log(const std::string& s) const { if (o.log) o.log(s); }
			void progress(double f, const std::string& s) const { if (o.progress) o.progress(std::clamp(f, 0.0, 1.0), s); }
			bool stopped() const { return o.stop && o.stop->load(std::memory_order_relaxed); }
			double elapsed() const { return std::chrono::duration<double>(Clock::now() - start).count(); }

			bool full(int phase) const { return (long long)data[phase].y.size() >= o.positionsPerPhase; }

			void add(u64 P, u64 O, int label, bool reservoir, bool clean)
			{
				PhaseData& d = data[phaseOf(P, O)];
				d.seen++;
				label = std::clamp(label, -64, 64);
				if ((long long)d.y.size() < o.positionsPerPhase)
				{
					d.P.push_back(P); d.O.push_back(O); d.y.push_back((int8_t)label); d.clean.push_back(clean ? 1 : 0);
				}
				else if (reservoir) // gleichmaessige Stichprobe aus allen gelesenen Stellungen
				{
					const u64 r = rng() % (u64)d.seen;
					if (r < (u64)o.positionsPerPhase)
					{
						d.P[r] = P; d.O[r] = O; d.y[r] = (int8_t)label; d.clean[r] = clean ? 1 : 0;
					}
				}
			}

			static bool readFile(const fs::path& p, std::string& out)
			{
				std::ifstream f(p, std::ios::binary);
				if (!f) return false;
				f.seekg(0, std::ios::end);
				out.resize((size_t)f.tellg());
				f.seekg(0);
				f.read(out.data(), (std::streamsize)out.size());
				return (bool)f;
			}

			void findFiles(std::vector<DataFile>& scored, std::vector<std::vector<DataFile>>& games);
			long long loadScored(const std::string& text);
			long long loadGames(const std::string& text, int skip);
			bool loadData();
			void buildBook();
			void shuffleAll();

			// Training
			struct PhaseResult { double mae = 0, cleanMae = 0; size_t nVal = 0, cleanVal = 0; };
			bool trainPhase(int phase, std::vector<float>& w, Weights& out, PhaseResult& res);
			void calibrateProbCut(Weights& wts);
		};

		// ---------------- Daten finden und lesen ----------------

		void Run::findFiles(std::vector<DataFile>& scored, std::vector<std::vector<DataFile>>& games)
		{
			std::map<std::string, std::vector<DataFile>> byFolder;
			std::error_code ec;
			for (const auto& top : fs::directory_iterator(o.dataRoot, ec))
			{
				if (!top.is_directory() || top.path().filename().string().rfind("Egaroucid", 0) != 0)
					continue;
				// Art der Daten je Ordner einmal an der ersten Datei erkennen (0 = unbekannt, 1 = bewertet, 2 = Partien)
				std::map<std::string, int> kindOfFolder;
				for (const auto& e : fs::recursive_directory_iterator(top.path(), ec))
				{
					if (!e.is_regular_file() || e.path().extension() != ".txt")
						continue;
					const std::string folderPath = e.path().parent_path().string();
					auto it = kindOfFolder.find(folderPath);
					if (it == kindOfFolder.end())
					{
						std::ifstream f(e.path(), std::ios::binary);
						std::string line;
						std::getline(f, line);
						if (!line.empty() && line.back() == '\r') line.pop_back();
						int kind = 0;
						if (line.size() >= 66 && line[64] == ' ' && line.find_first_not_of("XO-") >= 64)
							kind = 1;
						else if (line.size() >= 2 && line[0] >= 'a' && line[0] <= 'h' && line[1] >= '1' && line[1] <= '8')
							kind = 2;
						it = kindOfFolder.emplace(folderPath, kind).first;
					}
					if (it->second == 1)
						scored.push_back({ e.path(), 0 });
					else if (it->second == 2)
					{
						DataFile df{ e.path(), UNKNOWN_SKIP };
						const std::string folder = e.path().parent_path().filename().string();
						if (!folder.empty() && folder.find_first_not_of("0123456789") == std::string::npos)
							df.skip = std::stoi(folder);
						byFolder[folderPath].push_back(df);
					}
				}
			}
			std::sort(scored.begin(), scored.end(), [](const DataFile& a, const DataFile& b) { return a.path < b.path; });
			const size_t limit = o.maxFilesPerSource > 0 ? (size_t)o.maxFilesPerSource : SIZE_MAX;
			if (scored.size() > limit) scored.resize(limit);
			for (auto& [name, files] : byFolder)
			{
				std::sort(files.begin(), files.end(), [](const DataFile& a, const DataFile& b) { return a.path < b.path; });
				if (files.size() > limit) files.resize(limit);
				games.push_back(std::move(files));
			}
		}

		// "-XO-...(64) 12": a1, b1, ..., h1, a2, ... ; X = am Zug
		long long Run::loadScored(const std::string& text)
		{
			long long n = 0;
			size_t pos = 0;
			while (pos < text.size())
			{
				size_t end = text.find('\n', pos);
				if (end == std::string::npos) end = text.size();
				const char* l = text.data() + pos;
				const size_t len = end - pos;
				pos = end + 1;
				if (len < 66 || l[64] != ' ') continue;
				u64 P = 0, O = 0;
				bool ok = true;
				for (int i = 0; i < 64; i++)
				{
					const u64 m = bit(i % 8, i / 8);
					if (l[i] == 'X') P |= m;
					else if (l[i] == 'O') O |= m;
					else if (l[i] != '-') { ok = false; break; }
				}
				if (!ok) continue;
				const int label = std::atoi(l + 65);
				if (popcount(P | O) <= BOOK_MAX_DISCS)
					bookEntries.push_back({ P, O, (int8_t)std::clamp(label, -64, 64) });
				add(P, O, label, true, true);
				n++;
			}
			return n;
		}

		// "f5d6c3...": ganze Partie nachspielen, Wert = Endergebnis aus Sicht des Spielers am Zug
		long long Run::loadGames(const std::string& text, int skip)
		{
			struct Rec { u64 P, O; bool black; };
			std::vector<Rec> recs;
			long long n = 0;
			size_t pos = 0;
			while (pos < text.size())
			{
				size_t end = text.find('\n', pos);
				if (end == std::string::npos) end = text.size();
				const char* l = text.data() + pos;
				size_t len = end - pos;
				pos = end + 1;
				while (len > 0 && (l[len - 1] == '\r' || l[len - 1] == ' ')) len--;
				if (len < 2) continue;

				u64 P = START_BLACK, O = START_WHITE;
				bool black = true, ok = true;
				recs.clear();
				for (size_t k = 0; k + 1 < len; k += 2)
				{
					const int c = l[k] - 'a', r = l[k + 1] - '1';
					if (c < 0 || c > 7 || r < 0 || r > 7) { ok = false; break; }
					const u64 m = bit(c, r);
					if (!(moves(P, O) & m)) // Spieler am Zug muss passen
					{
						std::swap(P, O);
						black = !black;
						if (!(moves(P, O) & m)) { ok = false; break; }
					}
					if ((int)(k / 2) >= skip)
						recs.push_back({ P, O, black });
					const Position next = play(P, O, m);
					P = next.P; O = next.O;
					black = !black;
				}
				if (!ok || recs.empty()) continue;
				// Endergebnis aus Sicht von Schwarz, freie Felder an den Sieger
				const u64 blackDiscs = black ? P : O, whiteDiscs = black ? O : P;
				int d = popcount(blackDiscs) - popcount(whiteDiscs);
				const int e = popcount(~(P | O));
				d += d > 0 ? e : (d < 0 ? -e : 0);
				for (const Rec& rc : recs)
				{
					if (full(phaseOf(rc.P, rc.O))) continue;
					add(rc.P, rc.O, rc.black ? d : -d, false, false);
					n++;
				}
			}
			return n;
		}

		bool Run::loadData()
		{
			std::vector<DataFile> scored;
			std::vector<std::vector<DataFile>> games;
			findFiles(scored, games);
			size_t gameFiles = 0;
			for (auto& g : games) gameFiles += g.size();
			log("Daten: " + std::to_string(scored.size()) + " Dateien mit bewerteten Stellungen, " + std::to_string(gameFiles)
			    + " Partie-Dateien in " + std::to_string(games.size()) + " Ordnern");
			if (scored.empty() && gameFiles == 0)
			{
				log("Keine Trainingsdaten gefunden unter " + o.dataRoot);
				return false;
			}

			std::string text;
			for (size_t i = 0; i < scored.size(); i++)
			{
				if (stopped()) return false;
				progress(0.25 * i / scored.size(), "Lese " + scored[i].path.filename().string());
				if (!readFile(scored[i].path, text)) { log("Lesefehler: " + scored[i].path.string()); continue; }
				const long long n = loadScored(text);
				log("  " + scored[i].path.parent_path().filename().string() + "/" + scored[i].path.filename().string()
				    + ": " + std::to_string(n) + " Stellungen (" + fmt(elapsed(), 0) + " s)");
			}

			// Partien reihum aus allen Ordnern, bis die Phasen voll sind (Anfangsphasen fuellen nur Ordner mit wenigen Zufallszuegen)
			if (!games.empty())
			{
				int minSkip = 60;
				for (auto& g : games) minSkip = std::min(minSkip, g.front().skip);
				const int firstFillable = std::min(PHASES - 1, minSkip / 2 + 1);
				auto allFull = [&]() {
					for (int p = firstFillable; p < PHASES; p++)
						if (!full(p)) return false;
					return true;
				};
				size_t done = 0;
				long long added = 0;
				for (size_t i = 0; !allFull(); i++)
				{
					bool any = false, addedThisRound = false;
					for (auto& g : games)
					{
						if (i >= g.size() || allFull()) continue;
						any = true;
						if (stopped()) return false;
						progress(0.25 * (0.5 + 0.5 * std::min(1.0, (double)done / gameFiles)), "Lese Partien " + g[i].path.filename().string());
						if (!readFile(g[i].path, text)) continue;
						const long long n = loadGames(text, g[i].skip);
						added += n;
						addedThisRound |= n > 0;
						done++;
					}
					if (!any || !addedThisRound) break;
					if (i % 5 == 4)
						log("  Partien: " + std::to_string(done) + " Dateien, " + std::to_string(added) + " Stellungen (" + fmt(elapsed(), 0) + " s)");
				}
				log("  Partien gesamt: " + std::to_string(done) + " Dateien, " + std::to_string(added) + " Stellungen");
			}

			std::string line = "Stellungen je Phase (Steine):";
			for (int p = 0; p < PHASES; p++)
				line += " " + std::to_string(4 + 2 * p) + ":" + std::to_string(data[p].y.size());
			log(line);
			return true;
		}

		// Eroeffnungsbuch speichern und beschreiben (Abdeckung: Stellungen, in denen ALLE Zuege im Buch stehen)
		void Run::buildBook()
		{
			std::string path = o.bookPath;
			if (path.empty())
				path = (fs::path(o.outputPath).parent_path() / "reversi_book.bin").string();
			if (bookEntries.empty())
			{
				log("Eroeffnungsbuch: keine Stellungen mit <= " + std::to_string(BOOK_MAX_DISCS) + " Steinen in den Daten");
				return;
			}
			book::Book b;
			b.build(std::move(bookEntries));
			bookEntries.clear();
			int perDiscs[65] = {}, covered[65] = {};
			std::mt19937 r(1);
			// Stichprobe: Zufallspartien entlang des Buchs
			int bookPlies = 0, games = 0;
			std::string sample;
			for (int g = 0; g < 2000; g++)
			{
				u64 P = START_BLACK, O = START_WHITE;
				int ply = 0;
				for (;; ply++)
				{
					const int d = popcount(P | O);
					perDiscs[d]++;
					const book::Choice c = b.choose(P, O, r);
					if (c.move < 0) break;
					covered[d]++;
					if (g == 0)
						sample += std::string(1, char('a' + c.move / 8)) + char('1' + c.move % 8) + "(" + std::to_string(c.value) + ") ";
					// Zufaellig unter den Zuegen, die hoechstens 2 Steine schlechter sind (wie ein Mensch, der abweicht)
					std::vector<int> ok;
					for (u64 mv = moves(P, O); mv; mv &= mv - 1)
					{
						const Position n = play(P, O, mv & (0 - mv));
						int v;
						if (b.lookup(n.P, n.O, v) && -v >= c.value - 2) ok.push_back(lsb(mv));
					}
					const int sq = ok.empty() ? c.move : ok[r() % ok.size()];
					const Position n = play(P, O, 1ULL << sq);
					P = n.P; O = n.O;
				}
				bookPlies += ply;
				games++;
			}
			const std::time_t now = std::time(nullptr);
			char date[32];
			std::strftime(date, sizeof date, "%Y-%m-%d %H:%M", std::localtime(&now));
			b.info = std::string("Buch ") + date + ", " + std::to_string(b.size()) + " Stellungen bis " + std::to_string(b.maxDiscs())
			       + " Steine, Daten: Egaroucid (Takuto Yamana)";
			std::string err;
			std::error_code ec;
			if (fs::path(path).has_parent_path()) fs::create_directories(fs::path(path).parent_path(), ec);
			if (!b.save(path + ".tmp", &err)) { log("Eroeffnungsbuch: " + err); return; }
			fs::rename(path + ".tmp", path, ec);
			log("BUCH stellungen=" + std::to_string(b.size()) + " max_steine=" + std::to_string(b.maxDiscs())
			    + " mittlere_buchtiefe=" + fmt((double)bookPlies / games, 2) + " datei=" + path);
			std::string cov = "BUCH abdeckung (steine:im_buch/erreicht):";
			for (int d = 4; d <= b.maxDiscs(); d++)
				if (perDiscs[d]) cov += " " + std::to_string(d) + ":" + std::to_string(covered[d]) + "/" + std::to_string(perDiscs[d]);
			log(cov);
			log("BUCH beispiel_bestzuege: " + sample);
		}

		void Run::shuffleAll()
		{
			for (PhaseData& d : data)
				for (size_t i = d.y.size(); i > 1; i--)
				{
					const size_t j = rng() % i;
					std::swap(d.P[i - 1], d.P[j]); std::swap(d.O[i - 1], d.O[j]); std::swap(d.y[i - 1], d.y[j]);
					std::swap(d.clean[i - 1], d.clean[j]);
				}
		}

		// ---------------- Training einer Phase ----------------
		// Merkmale werden je Durchlauf neu berechnet (spart viel Speicher; das grosse Modell hat 132 je Stellung).
		// Abgebrochen wird, wenn der Fehler auf den sauberen Kontrollwerten (bewertete Stellungen, nicht
		// Partieergebnisse) nicht mehr sinkt; dieser Fehler ist ueber Trainingslaeufe hinweg vergleichbar.

		bool Run::trainPhase(int phase, std::vector<float>& w, Weights& out, PhaseResult& res)
		{
			const PhaseData& d = data[phase];
			const Model& model = out.model();
			const int F = model.features;
			const size_t n = d.y.size();
			const size_t nVal = n >= 100 ? n / VALIDATION_EVERY : 0;
			const size_t nTrain = n - nVal;
			res = PhaseResult();
			res.nVal = nVal;

			if (n >= MIN_SAMPLES)
			{
				auto predict = [&](size_t k, const float* wt, uint32_t* f) {
					out.features(d.P[k], d.O[k], f);
					float s = 0;
					for (int i = 0; i < F; i++) s += wt[f[i]];
					return s;
				};
				size_t cleanVal = 0;
				for (size_t k = nTrain; k < n; k++) cleanVal += d.clean[k];
				const bool judgeClean = cleanVal >= MIN_CLEAN_VALIDATION;
				struct Val { double mae = 0, cleanMae = 0, judge = 0; };
				auto validate = [&](const float* wt) {
					std::vector<double> ae(threads, 0), se(threads, 0), aeC(threads, 0), seC(threads, 0);
					parallelFor(threads, nVal, [&](size_t b, size_t e, int t) {
						uint32_t f[MAX_FEATURES];
						for (size_t k = nTrain + b; k < nTrain + e; k++)
						{
							const double r = predict(k, wt, f) - d.y[k];
							ae[t] += std::abs(r); se[t] += r * r;
							if (d.clean[k]) { aeC[t] += std::abs(r); seC[t] += r * r; }
						}
					});
					Val v;
					double a = 0, q = 0, aC = 0, qC = 0;
					for (int t = 0; t < threads; t++) { a += ae[t]; q += se[t]; aC += aeC[t]; qC += seC[t]; }
					v.mae = nVal ? a / nVal : 0;
					v.cleanMae = cleanVal ? aC / cleanVal : 0;
					v.judge = judgeClean ? qC / cleanVal : (nVal ? q / nVal : 0);
					return v;
				};

				const size_t W = model.weightsPerPhase;
				const float lr = (float)o.learningRate;
				std::vector<float> m(W, 0), v(W, 0), best = w;
				std::vector<std::vector<float>> grad(threads, std::vector<float>(W, 0));
				Val bestVal = validate(w.data());
				const double startMae = bestVal.mae;
				int worse = 0, step = 0, epochs = 0;
				const size_t batch = std::min<size_t>(BATCH, nTrain);
				const size_t batches = (nTrain + batch - 1) / batch;
				std::vector<size_t> order(batches);
				for (size_t i = 0; i < batches; i++) order[i] = i;

				const int maxEpochs = phase == FIRST_PHASE ? 3 * o.maxEpochs : o.maxEpochs; // erste Phase startet bei 0
				for (int epoch = 0; epoch < maxEpochs && worse < PATIENCE; epoch++)
				{
					std::shuffle(order.begin(), order.end(), rng);
					for (size_t bi : order)
					{
						if (stopped()) return false;
						const size_t b0 = bi * batch, b1 = std::min(nTrain, b0 + batch);
						const float scale = 1.0f / (float)(b1 - b0);
						parallelFor(threads, b1 - b0, [&](size_t b, size_t e, int t) {
							float* g = grad[t].data();
							uint32_t f[MAX_FEATURES];
							for (size_t k = b0 + b; k < b0 + e; k++)
							{
								const float r = (predict(k, w.data(), f) - d.y[k]) * scale;
								for (int i = 0; i < F; i++) g[f[i]] += r;
							}
						});
						step++;
						const float c1 = 1.0f - std::pow(0.9f, (float)step), c2 = 1.0f - std::pow(0.999f, (float)step);
						parallelFor(threads, W, [&](size_t b, size_t e, int) {
							for (size_t j = b; j < e; j++)
							{
								float g = L2 * w[j];
								for (auto& gt : grad) { g += gt[j]; gt[j] = 0; }
								m[j] = 0.9f * m[j] + 0.1f * g;
								v[j] = 0.999f * v[j] + 0.001f * g * g;
								w[j] -= lr * (m[j] / c1) / (std::sqrt(v[j] / c2) + 1e-8f);
							}
						});
					}
					epochs++;
					const Val val = validate(w.data());
					if (val.judge < bestVal.judge - 1e-4) { bestVal = val; best = w; worse = 0; }
					else worse++;
				}
				w = best;
				res.mae = bestVal.mae;
				res.cleanMae = bestVal.cleanMae;
				res.cleanVal = cleanVal;
				log("Phase " + std::to_string(phase) + " (" + std::to_string(4 + 2 * phase) + "-" + std::to_string(5 + 2 * phase)
				    + " Steine): " + std::to_string(nTrain) + " Stellungen, " + std::to_string(epochs) + " Epochen, Fehler "
				    + fmt(startMae, 2) + " -> " + fmt(bestVal.mae, 2) + " Steine, sauber " + fmt(bestVal.cleanMae, 2)
				    + " (" + std::to_string(cleanVal) + ") (" + fmt(elapsed(), 0) + " s)");
			}
			else
				log("Phase " + std::to_string(phase) + ": nur " + std::to_string(n) + " Stellungen -> Gewichte der Nachbarphase");

			int16_t* q = out.phase(phase);
			for (size_t j = 0; j < (size_t)model.weightsPerPhase; j++)
				q[j] = (int16_t)std::clamp((long)std::lround(w[j] * SCALE), -32000L, 32000L);
			return true;
		}

		// ---------------- ProbCut-Kalibrierung ----------------
		// Fuer Stichproben-Stellungen alle Tiefen 1..D rechnen; tief ~ a * flach + b (+- sigma) je Tiefe und Phase.

		int shallowDepth(int depth) { return 2 * (depth / 4) + (depth & 1); }

		void Run::calibrateProbCut(Weights& wts)
		{
			const int D = std::clamp(o.calibrationDepth, 0, 13);
			if (D < 5 || o.calibrationPositions <= 0) return;
			auto shared = std::make_shared<Weights>(wts);
			shared->hasProbCut = false;
			shared->prepare(); // schnelle (inkrementelle) Bewertung in der Kalibriersuche

			// Stellungen aus den Kontrolldaten, gleichmaessig ueber Phasen mit >= 20 freien Feldern
			std::vector<std::pair<u64, u64>> pos;
			const int firstPhase = 2, lastPhase = 19;
			const int perPhase = std::max(1, o.calibrationPositions / (lastPhase - firstPhase + 1));
			for (int p = firstPhase; p <= lastPhase; p++)
			{
				const PhaseData& d = data[p];
				const size_t n = d.y.size(), nVal = n >= 100 ? n / VALIDATION_EVERY : 0;
				for (int i = 0, taken = 0; i < (int)nVal && taken < perPhase; i++)
				{
					const size_t k = n - 1 - i;
					if (popcount(moves(d.P[k], d.O[k])) < 2) continue;
					pos.emplace_back(d.P[k], d.O[k]);
					taken++;
				}
			}
			log("ProbCut-Kalibrierung: " + std::to_string(pos.size()) + " Stellungen bis Tiefe " + std::to_string(D));

			std::vector<std::vector<int>> scores(pos.size());
			std::atomic<size_t> next{ 0 }, done{ 0 };
			std::mutex mtx;
			auto worker = [&]() {
				engine::Engine eng(18);
				for (;;)
				{
					const size_t i = next.fetch_add(1);
					if (i >= pos.size() || stopped()) break;
					engine::Settings s;
					s.maxDepth = D;
					s.endgameEmpties = 0;
					s.threads = 1;
					s.timeMs = 3600 * 1000;
					s.weights = shared;
					std::vector<int> sc(D + 1, INT_MIN);
					s.onProgress = [&sc](const engine::Result& r) {
						if (r.depth >= 1 && r.depth < (int)sc.size() && !engine::isProvenResult(r.score)) sc[r.depth] = r.score;
					};
					eng.clear();
					eng.resetStop();
					eng.search(pos[i].first, pos[i].second, s);
					scores[i] = std::move(sc);
					const size_t dn = ++done;
					progress(0.85 + 0.15 * dn / pos.size(), "ProbCut-Kalibrierung " + std::to_string(dn) + "/" + std::to_string(pos.size()));
				}
			};
			std::vector<std::thread> pool;
			for (int t = 1; t < threads; t++) pool.emplace_back(worker);
			worker();
			for (auto& t : pool) t.join();
			if (stopped()) return;

			for (int ph = 0; ph < 3; ph++)
			{
				std::string line = "  Phase " + std::string(ph == 0 ? ">=44" : ph == 1 ? "32-43" : "<=31") + " frei:";
				ProbCutFit last{ 1, 0, (float)(PHASES) };
				int lastDepth = 0;
				for (int depth = 5; depth <= 13; depth++)
				{
					ProbCutFit f;
					if (depth <= D)
					{
						const int sh = shallowDepth(depth);
						double sx = 0, sy = 0, sxx = 0, sxy = 0;
						std::vector<std::pair<double, double>> xy;
						for (size_t i = 0; i < pos.size(); i++)
						{
							const int e = popcount(~(pos[i].first | pos[i].second));
							const int bucket = e >= 44 ? 0 : (e >= 32 ? 1 : 2);
							if (bucket != ph || scores[i].empty() || scores[i][sh] == INT_MIN || scores[i][depth] == INT_MIN) continue;
							xy.emplace_back(scores[i][sh], scores[i][depth]);
						}
						for (auto& [x, y] : xy) { sx += x; sy += y; sxx += x * x; sxy += x * y; }
						const double k = (double)xy.size();
						if (k >= 10 && k * sxx - sx * sx > 1e-9)
						{
							const double a = (k * sxy - sx * sy) / (k * sxx - sx * sx);
							const double b = (sy - a * sx) / k;
							double se = 0;
							for (auto& [x, y] : xy) { const double r = y - (a * x + b); se += r * r; }
							f = { (float)a, (float)b, (float)std::sqrt(se / k) };
						}
						else
							f = { 1.0f, 0.0f, (float)(3 + 2.5 * ph) * SCALE };
						last = f;
						lastDepth = depth;
					}
					else // tiefer als kalibriert: letzte Werte, vorsichtiger
					{
						f = last;
						f.sigma = last.sigma * (1.0f + 0.1f * (depth - lastDepth));
					}
					wts.probCut[ph][depth - 5] = f;
					line += " T" + std::to_string(depth) + " " + fmt(f.a, 2) + "/" + fmt(f.b / SCALE, 1) + "/" + fmt(f.sigma / SCALE, 1);
				}
				log(line + "  (a/b/sigma, b und sigma in Steinen)");
			}
			wts.hasProbCut = true;
		}

		Report Run::execute()
		{
			Report rep;
			log("Training gestartet: " + std::to_string(threads) + " Threads, bis " + std::to_string(o.positionsPerPhase)
			    + " Stellungen je Phase, Daten unter " + o.dataRoot);
			if (!loadData())
			{
				rep.message = stopped() ? "abgebrochen" : "keine Trainingsdaten gefunden";
				rep.seconds = elapsed();
				return rep;
			}
			buildBook(); // sofort: braucht kein Training
			shuffleAll();
			for (const PhaseData& d : data) rep.positions += (long long)d.y.size();

			auto wts = std::make_unique<Weights>(o.model);
			log("MODELL " + std::to_string(wts->model().id) + " " + wts->model().name + " gewichte_je_phase="
			    + std::to_string(wts->model().weightsPerPhase) + " merkmale=" + std::to_string(wts->model().features));
			std::vector<float> w(wts->model().weightsPerPhase, 0.0f), wMid;
			double maeSum = 0, cleanSum = 0;
			size_t valSum = 0, cleanValSum = 0;
			int doneCount = 0;
			// Mitte -> Ende, dann Mitte -> Anfang; jede Phase startet mit den Gewichten der Nachbarphase
			std::vector<int> order;
			for (int p = FIRST_PHASE; p < PHASES; p++) order.push_back(p);
			for (int p = FIRST_PHASE - 1; p >= 0; p--) order.push_back(p);
			for (int p : order)
			{
				if (p == FIRST_PHASE - 1) w = wMid;
				PhaseResult pr;
				progress(0.25 + 0.6 * doneCount / PHASES, "Trainiere Phase " + std::to_string(p) + " (" + std::to_string(++doneCount) + "/" + std::to_string(PHASES) + ")");
				if (!trainPhase(p, w, *wts, pr))
				{
					rep.message = "abgebrochen";
					rep.seconds = elapsed();
					return rep;
				}
				if (p == FIRST_PHASE) wMid = w;
				maeSum += pr.mae * pr.nVal;
				valSum += pr.nVal;
				cleanSum += pr.cleanMae * pr.cleanVal;
				cleanValSum += pr.cleanVal;
			}
			const double cleanMae = cleanValSum ? cleanSum / cleanValSum : 0;
			rep.validationMae = valSum ? maeSum / valSum : 0;
			rep.cleanMae = cleanMae;
			log("Mittlerer Fehler (Kontrolldaten): " + fmt(rep.validationMae, 2) + " Steine, auf sauberen Werten " + fmt(cleanMae, 2));

			calibrateProbCut(*wts);
			if (stopped()) { rep.message = "abgebrochen"; rep.seconds = elapsed(); return rep; }

			const std::time_t now = std::time(nullptr);
			char date[32];
			std::strftime(date, sizeof date, "%Y-%m-%d %H:%M", std::localtime(&now));
			wts->info = std::string("Training ") + date + ", " + std::to_string(rep.positions) + " Stellungen, Fehler "
			          + fmt(cleanMae, 2) + " Steine (saubere Werte), Modell " + wts->model().name + ", Daten: Egaroucid (Takuto Yamana)";

			std::error_code ec;
			const fs::path outPath(o.outputPath);
			if (outPath.has_parent_path()) fs::create_directories(outPath.parent_path(), ec);
			const std::string tmp = o.outputPath + ".tmp";
			// bisherige Gewichte aufheben: als Gegner "SpeedyPower (vorherige)" im Match PC gegen PC
			if (fs::exists(outPath))
			{
				const fs::path prev = outPath.parent_path() / (outPath.stem().string() + "_prev" + outPath.extension().string());
				fs::copy_file(outPath, prev, fs::copy_options::overwrite_existing, ec);
				if (!ec) log("Vorherige Gewichte gesichert: " + prev.string());
			}
			std::string err;
			if (!wts->save(tmp, &err)) { rep.message = err; rep.seconds = elapsed(); return rep; }
			fs::rename(tmp, outPath, ec);
			if (ec) { rep.message = "Umbenennen fehlgeschlagen: " + ec.message(); rep.seconds = elapsed(); return rep; }

			rep.ok = true;
			rep.seconds = elapsed();
			rep.message = "fertig: " + o.outputPath;
			log("Gespeichert: " + o.outputPath + " (" + fmt(rep.seconds / 60, 1) + " min)");
			log("ERGEBNIS fehler=" + fmt(rep.validationMae, 3) + " stellungen=" + std::to_string(rep.positions) + " threads="
			    + std::to_string(threads) + " je_phase=" + std::to_string(o.positionsPerPhase) + " dauer_s=" + fmt(rep.seconds, 0)
			    + " fehler_sauber=" + fmt(cleanMae, 3) + " saubere_kontrolle=" + std::to_string(cleanValSum) + " modell=" + std::to_string(wts->model().id));
			progress(1.0, "fertig");
			return rep;
		}
	}

	Report run(const Options& o)
	{
		Run r(o);
		return r.execute();
	}
}
