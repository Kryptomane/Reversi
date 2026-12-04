// Training ohne Oberflaeche (Modell per Umgebungsvariable REVERSI_MODEL=1|3): train_tool <Datenordner> <Ausgabe.bin> [Stellungen/Phase] [Kalibrier-Tiefe] [Threads] [max. Dateien]
#include "trainer.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>

int main(int argc, char** argv)
{
	if (argc < 3)
	{
		std::cerr << "train_tool <Datenordner> <Ausgabe.bin> [Stellungen/Phase] [Kalibrier-Tiefe] [Threads] [max. Dateien]\n";
		return 2;
	}
	trainer::Options o;
	o.dataRoot = argv[1];
	o.outputPath = argv[2];
	if (argc > 3) o.positionsPerPhase = std::atoi(argv[3]);
	if (argc > 4) o.calibrationDepth = std::atoi(argv[4]);
	if (argc > 5) o.threads = std::atoi(argv[5]);
	if (argc > 6) o.maxFilesPerSource = std::atoi(argv[6]);
	if (const char* lr = std::getenv("REVERSI_LR")) o.learningRate = std::atof(lr);
	if (const char* m = std::getenv("REVERSI_MODEL")) o.model = std::atoi(m);
	if (const char* cp = std::getenv("REVERSI_CALPOS")) o.calibrationPositions = std::atoi(cp);
	if (const char* ep = std::getenv("REVERSI_EPOCHS")) o.maxEpochs = std::atoi(ep);
	const auto t0 = std::chrono::steady_clock::now();
	o.log = [t0](const std::string& s) {
		const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		std::printf("[%6.1f s] %s\n", t, s.c_str());
		std::fflush(stdout);
	};
	const trainer::Report r = trainer::run(o);
	std::printf("%s: %s, %lld Stellungen, Fehler %.2f Steine, %.0f s\n", r.ok ? "OK" : "FEHLER", r.message.c_str(), r.positions, r.validationMae, r.seconds);
	return r.ok ? 0 : 1;
}
