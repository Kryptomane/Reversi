# Reversi

**Reversi (Othello) für Windows und Android – mit einer Spielstärke, die auch geübte Spieler schlägt.**

<p align="center">
  <img src="Reversi-UI.png" alt="Reversi – Spielansicht" width="340">
</p>

Reversi ist ein Brettspiel für zwei: Wer einen Stein so setzt, dass gegnerische Steine zwischen ihm und einem eigenen
eingeschlossen sind, dreht diese um. Am Ende gewinnt, wer mehr Steine seiner Farbe auf dem Brett hat.

## Funktionen

- **10 Spielstärken** von *Anfänger* bis *Weltklasse* – die Stärke hängt an der Suchtiefe, nicht an der Rechenzeit,
  und ist damit auf jedem Gerät gleich
- **Drei Spielmodi:** gegen den Computer, zu zweit an einem Gerät oder **Bluetooth-Party** mit zwei Handys
- **Bester Zug:** Zugvorschlag, der im Hintergrund immer tiefer rechnet, solange du nachdenkst (über Bluetooth abgeschaltet – fair für beide)
- **„Starker Zug!“** wird kurz eingeblendet, wenn ein Zug die Gewinnchance des Ziehenden deutlich verbessert
- **Gewinnchance** live angezeigt – sobald das Spiel durchgerechnet ist, steht der Sieger fest
- **Zug zurück**, **Farbe tauschen** mitten in der Partie, **Startstellung tauschen** und **Weiß beginnt**
- Der letzte PC-Zug ist rot, die dabei umgedrehten Steine orange markiert; optionale Dreh-Animation
- Für das Handy gemacht: große Bedienelemente, Hochformat, Zurück-Geste mit Nachfrage

## Die Engine

| Baustein | Umsetzung |
|---|---|
| Brett | Bitboards (zwei 64-Bit-Zahlen), Zuggenerator per Bit-Shifts |
| Suche | Negamax mit Alpha-Beta (PVS), iterative Vertiefung, lock-freie Transpositionstabelle |
| Selektive Suche | ProbCut – kalibriert an über 800 Stellungen, bei gleicher Rechenzeit ca. 61 % Siege gegen die Suche ohne |
| Endspiel | perfektes Spiel bis zum Ende (Stufen 9 und 10 ab 24 freien Feldern), Stabilitäts-Schnitt, „fastest first“-Sortierung |
| Bewertung | Stufen 1–9: Mobilität, Frontsteine, Ecken, X-/C-Felder, stabile Steine, Steinzahl im Endspiel |
| Gelernte Bewertung | Stufe 10 und Zugvorschlag: Muster-Tabellen (Ecken, Ränder, Linien, Diagonalen in allen 8 Spiegelungen, 30 Spielphasen), gelernt aus den Trainingsdaten von [Egaroucid](https://www.egaroucid.nyanyan.dev/) – gewann im Test bei gleicher Rechenzeit 15 von 16 Partien gegen die klassische |
| Parallel | alle Prozessorkerne: Lazy SMP und Aufteilung der Wurzelzüge |

### Spielstärken

| Stufe | Tiefe | perfekt ab … freien Feldern |
|---|---|---|
| 1 Anfänger – 5 Mittel+ | 1 – 4 (mit absichtlichen Fehlern) | – bis 6 |
| 6 Fortgeschritten | 5 | 8 |
| 7 Stark | 7 | 10 |
| 8 Meister | 15 | 20 |
| 9 Großmeister | so tief wie in 30 s möglich (Ziel 21) + ProbCut | 24 |
| 10 Weltklasse | 22 + ProbCut, gelernte Bewertung, Eröffnungsbuch (bis Zug 9) | 24 |

## Bauen

Voraussetzungen: **Qt 6** (Widgets), **CMake ≥ 3.19**, ein C++20-Compiler. Für die Bluetooth-Partie zusätzlich
das Modul **Qt Connectivity** (Qt Bluetooth) – fehlt es, wird ohne Bluetooth gebaut.

**Desktop:** Projekt (`CMakeLists.txt`) in Qt Creator öffnen, Kit wählen, *Release* bauen.

**Android:** Qt für Android (arm64-v8a) und in Qt Creator unter *Einstellungen → Geräte → Android* JDK, SDK und NDK
einrichten. Für eine installierbare APK im Schritt *Build Android APK* einen Keystore wählen und *Paket signieren*
aktivieren. Mindestversion ist Android 9. Version und Android-Versionscode kommen aus `project(... VERSION x.y.z)`.

**Gelernte Bewertung (Stufe 10):** Trainingsdaten von Egaroucid herunterladen und in den Projektordner entpacken
(Ordner `Egaroucid_*`, werden nicht eingecheckt – Weitergabe ist nicht erlaubt). In der Desktop-Version
*Training starten* drücken: dauert wenige Minuten, Protokoll in `data/training.log`, Ergebnis `data/reversi_eval.bin`
und das Eröffnungsbuch `data/reversi_book.bin` (die ersten 9 Züge, von Egaroucid durchgerechnet).
Neben dem Knopf wählst du das Modell: **klein** (11 Muster, 2 Mio. Stellungen je Phase, wenige Minuten) oder
**groß** (16 Muster + potentielle Mobilität, 5 Mio. Stellungen je Phase inkl. Partien, ~3 GB RAM). Das Modell steht in der
Gewichtsdatei. Die vorherigen Gewichte werden als `data/reversi_eval_prev.bin` aufgehoben und stehen im Match als
Gegner **SpeedyPower (vorher)** bereit – so lässt sich jedes Training direkt gegen das vorige testen. Vergleichswert
im Log: `fehler_sauber` (Fehler auf den bewerteten Stellungen).
Die Datei wird beim nächsten Build eingebaut und kommt so auch aufs Handy. Ohne Datei spielt Stufe 10 wie Stufe 9.

**PC gegen PC (Desktop):** unter *Gegner* **PC gegen PC (zuschauen)**: der PC (SpeedyPower) spielt mit der
eingestellten Spielstärke gegen SpeedyPower in einer anderen Stufe oder gegen Egaroucid – dafür *Egaroucid for Console*
(GPL-3.0, nicht im Repository) in einen Ordner `Egaroucid_*` im Projektordner entpacken. Egaroucid spielt immer mit
Eröffnungsbuch; jede Partie beginnt mit 4 Zufallszügen und wird mit getauschten Farben wiederholt. Zwischenstand unten,
jede Partie in `data/matches.log` und maschinenlesbar in `data/matches.jsonl`.

**Tests** (nur Desktop, ohne Qt):

```
engine_test   # Perft, Spielablauf, Zug zurück, Endspiel gegen Brute-Force, Stufen, ProbCut, Spielstärke
benchmark     # Rechenzeit + Prüfsumme (bleibt bei reinen Geschwindigkeits-Optimierungen gleich)
train_tool    # Training ohne Oberfläche: train_tool <Projektordner> data/reversi_eval.bin
```

## Aufbau

```
include/  src/
  bitboard.h            Bitboards, Zuggenerator
  evaluation.*          klassische Stellungsbewertung
  patterneval.*         gelernte Muster-Bewertung, Gewichtsdatei
  openingbook.*         Eröffnungsbuch
  trainer.*             Training aus den Egaroucid-Daten (Modell klein/groß), ProbCut-Kalibrierung
  trainingpanel.*       Knopf „Training starten/stoppen“ (Desktop)
  egaroucidplayer.*     Egaroucid als Gegner über GTP (Desktop)
  matchpanel.*          Match-Steuerung und Zwischenstand (Desktop)
  transpositiontable.h  Transpositionstabelle
  engine.*              Suche, ProbCut, Endspiel, Spielstärken
  game.*                Spielstand, Passen, Zug zurück
  boardwidget.*         Brett zeichnen (QPainter), Animation
  messageoverlay.*      Rückfragen und Spielende-Bildschirm
  checkboxstyle.*       gut sichtbare Ankreuzfelder
  reversigui.*          Hauptfenster
tests/                  engine_test, benchmark
```

## Changelog

- **1.2.0** – Neue Stufe 10 mit gelernter Bewertung (Egaroucid-Trainingsdaten), Tiefe 21; die bisherige Stufe 10 ist jetzt Stufe 9. Training per Knopf am Desktop mit eigenem Log. PC gegen PC zum Zuschauen (andere Stufe oder Egaroucid). Eröffnungsbuch für Stufe 10, genaues Endspiel ab 22 freien Feldern. Schnellere Suche: inkrementelle Musterbewertung, Zuggenerator mit AVX2, Umdrehen ohne Schleifen. Großes Bewertungsmodell (16 Muster) wählbar, Vergleich gegen vorherige Gewichte. Desktop-Build mit AVX2 (~12 % schneller).

- **1.0.9** – Eigene, gut sichtbare Checkboxen; neue Statuszeile mit Spielerfarben und Gewinnchance.
- **1.0.8** – ProbCut und doppelt so schnelles Endspiel: Stufe 10 rechnet Tiefe 18, perfekt ab 24 Feldern; Dialog „Neues Spiel“ mit Startoptionen; nummerierte Zugserien.
- **1.0.7** – Eigene Rückfragen statt Systemdialog, „Farbe tauschen“, Spielende-Bildschirm mit Glückwunsch.
- **1.0.6** – APK von 31 auf 14 MB verkleinert.
- **1.0.5** – Erste Version ohne Beta: „Zug zurück“, 10 neu abgestimmte Stufen, lesbarer Steinstand im dunklen Design.
- **1.0.4** – Ringe um den PC-Zug, Dreh-Animation, Gewinnchance-Anzeige, Zugvorschlag erst nach 1 s.
- **1.0.3** – Spielstärke-Stufen nach Suchtiefe, mitwachsender Zugvorschlag, Zwei-Spieler-Modus.
- **1.0.2** – Code komplett neu strukturiert, Version zentral aus CMake.
- **1.0** – Bitboard-Engine mit paralleler Suche, Android-Version, Handy-Oberfläche.

---

© Silas Maile

Die gelernte Bewertung wurde mit den Self-Play-Daten von Egaroucid (Takuto Yamana) trainiert: https://github.com/Nyanyan/Egaroucid
