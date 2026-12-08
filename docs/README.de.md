<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite-Symbol">

# sniplite

**Ein winziges, schnelles Werkzeug für Screenshots und Pins, im Kern in Assembler geschrieben**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-1677e5?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![Version](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=Version&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![System](https://img.shields.io/badge/System-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#download) [![Lizenz](https://img.shields.io/badge/Lizenz-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly-Wochenrangliste" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly-Tagesrangliste" width="250" height="55"></a>

[**Download**](#download) | [Standard-Tastenkürzel](#standard-tastenkürzel) | [Häufige Fragen](#häufige-fragen)

<img src="../pics/demo-edit.png" alt="Einen Bereich wählen und direkt darauf Kreise, Pfeile, Text und Nummern zeichnen" width="66%">
<br>
<img src="../pics/demo-select.png" alt="Vor der Aufnahme wird das Fenster oder Element unter der Maus erkannt; die Lupe zeigt Pixel und Farben" width="32.5%"> <img src="../pics/demo-pin.png" alt="Einen Screenshot oder Text über allen Fenstern anheften; das Mausrad zoomt" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="Den Text der Auswahl lesen; eine Tabelle behält ihre Spalten" width="66%">
<br>
<img src="../pics/demo-long.png" alt="Eine Seite scrollen: daraus wird ein einziger langer Screenshot" width="66%">

</div>

## Merkmale

- **Schnell**: mit F1 eine Aufnahme starten
- **Schlank**: etwa 410 KB, nichts weiter zu installieren; der Kern für Aufnahme und Zeichnen ist in Assembler geschrieben
- **Pins**: einen Screenshot über allen Fenstern anheften, damit er beim Arbeiten im Blick bleibt
- **Komplett**: Screenshots, Pins, Pfeile, Text, Verpixeln, Spotlight, Lupe, alles dabei
- **Texterkennung**: liest den Text einer Aufnahme, auch Tabellen; ein optionales Modul, das vollständig auf dem eigenen Computer läuft
- **Scrollaufnahmen**: die Seite scrollt von selbst und wird laufend zusammengesetzt
- **Aufnahme**: Bereich auswählen und Ctrl+Shift+R drücken, um ihn mit dem Mauszeiger als MP4 (H.264, 30 fps) aufzunehmen; die Leiste kann pausieren; das Infobereichsmenü oder eine Taste, die Sie in den Einstellungen auf der Seite Tasten festlegen, startet die Aufnahme direkt nach der Bereichsauswahl
- **Sauber**: keine Werbung, Open Source, keine Protokolle, keine Datensammlung
- **Mehrsprachig**: 8 Sprachen; richtet sich nach Windows, solange Sie keine wählen

## Download

Den neuesten Installer gibt es unter [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

Die portable Standardausgabe heißt `sniplite_<Version>_portable_x64.exe`. Für die Offline-Texterkennung starten Sie `sniplite_<Version>_portable_with_OCR_x64.exe` in einem beschreibbaren Ordner. Bei der ersten Texterkennung legt das Programm dort den Ordner `ocr/` an. Alternativ können Sie die EXE mit 7-Zip entpacken und die enthaltene `sniplite.exe` starten.

> [!TIP]
> Das Symbol sitzt am rechten Ende der Taskleiste; ist es nicht zu sehen, klicken Sie dort auf den kleinen Pfeil. Damit es sichtbar bleibt, suchen Sie in den Windows-Einstellungen nach „Weitere Taskleistensymbole“ und schalten sniplite ein.

## Standard-Tastenkürzel

| Taste | Funktion |
| --- | --- |
| **F1** | Aufnehmen |
| **Shift+F1** | Schnellaufnahme: der Bildschirm unter der Maus direkt in eine Datei (Ordner in den Einstellungen) |
| **C** (beim Aufnehmen) | Die Farbe unter dem Cursor kopieren |
| **F3** | Kopiertes Bild oder kopierten Text anheften |
| **Shift+F3** | Alle Pins aus- / einblenden |
| **F4** | Aufnehmen und Text erkennen (mit dem Texterkennungsmodul) |
| **Shift+F4** | Aufnehmen und Text kopieren |
| **Enter** | Aufnahme kopieren |
| **Ctrl+S** | Aufnahme speichern |
| **Ctrl+T** | Aufnahme anheften |
| **Mittelklick** | Aufnahme anheften |
| **Ctrl+O** | Text der Auswahl erkennen |
| **Ctrl+Shift+C** | Text der Auswahl kopieren |
| **Ctrl+L** | Scrollaufnahme: scrollt von selbst, Klick auf den Statustext pausiert |
| **Ctrl+R** | Position und Größe der Auswahl eingeben oder eine Vorgabe wählen |
| **Ctrl+Shift+G** | Aufnahmeleiste direkt im GIF-Modus öffnen |
| **Ctrl+Shift+R** | Aufnahmeleiste öffnen (MP4, WMV oder GIF); Eingabe startet, Esc bricht vorher ab |
| **Ctrl+Shift+P** | Aufnahme pausieren oder fortsetzen; die Pausenzeit ist nicht im Video |
| **Shift+F10** | Nach der Bereichsauswahl weitere Aktionen öffnen |
| **Tab / Shift+Tab** | Nach der Bereichsauswahl zwischen den Schaltflächen wechseln. Eingabe oder Leertaste aktiviert die fokussierte Schaltfläche. |
| **Esc** | Aufnahme abbrechen |
| **Pfeiltasten**, **W A S D** | Cursor oder Auswahl um 1 Pixel verschieben, mit Shift um 10 |
| **Mausrad** | Bei der Aufnahme: größeres oder kleineres Fenster wählen; auf einem Pin: zoomen |
| **Doppelklick** | Pin schließen |

Die drei Punkte wählen voreingestellte Größen. Mit dem Regler rechts oder dem Mausrad lässt sich die Größe pixelweise anpassen. Im Bildeditor über dem Bild Strg + Mausrad verwenden.

Ein Klick auf die Größenangabe über einer Auswahl öffnet dasselbe Fenster: Position und Größe in Pixeln, wie `sniplite capture --rect` sie nimmt, und Vorgaben wie 1920 × 1080.

Ohne gewähltes Werkzeug lässt sich alles, was auf eine Aufnahme gezeichnet ist, an eine andere Stelle ziehen; mit dem Textwerkzeug bearbeitet ein Klick einen Text, Ziehen verschiebt ihn.

Beim Schreiben eines Textes bewegen die Pfeiltasten, Pos1, Ende und ein Klick die Schreibmarke; mit Umschalt oder durch Ziehen wird markiert, und das Getippte ersetzt die Markierung.

Drücken Sie bei einem fokussierten Pin die Leertaste oder wählen Sie per Rechtsklick **Bild bearbeiten**. Die Eingabetaste übernimmt die Änderungen in den Pin und kopiert das Ergebnis. Ctrl+T übernimmt sie nur in den Pin. Während einer Aufnahme heftet Ctrl+T die Auswahl direkt an und lässt die Zwischenablage unverändert. Außerhalb einer Aufnahme heftet F3 den aktuellen Inhalt der Zwischenablage an.

„Aufnehmen & kopieren“ hat keine Taste, bis Sie in den Einstellungen auf der Seite Tasten eine festlegen: damit wird die Auswahl kopiert, sobald die Maus sie loslässt, ohne Werkzeugleiste dazwischen. Auch der Farbwähler hat keine Taste, bis Sie dort eine festlegen; er steht auch im Tray-Menü, und `sniplite pick` öffnet ihn. Ein Klick kopiert die Farbe unter dem Mauszeiger als #RRGGBB, Umschalt wechselt zu R, G, B, Esc oder ein Rechtsklick schließt ihn.

Um bei der Bereichsauswahl auch Steuerelemente über Windows UI Automation zu erkennen, wählen Sie **Fenster und Oberflächenelemente** unter **Einstellungen → Aufnahme → Erkennung**. Zeigen Sie auf das Ziel und wechseln Sie per Mausrad zwischen den erkannten Bereichen.

## Häufige Fragen

**Wie groß ist es?**

Winzig: unter 1 MB.

**Warum ist es so schnell?**

Die Teile, die schnell sein müssen (Aufnahme, Komposition, Zeichnen und Aufnahmeansicht), sind in x86-64-Assembler geschrieben, der Rest in C, ohne C-Laufzeitbibliothek. Ein Screenshot wird direkt von der Grafikkarte gelesen und Windows zur Komposition auf der GPU übergeben; das ist viel schneller als die üblichen Aufnahmewege unter Windows.

**Wie schneidet es im Vergleich ab?**

| Programm | Download | Speicher im Leerlauf | Vom Tastenkürzel bis bereit |
| --- | --- | --- | --- |
| **sniplite** | 0,4 MB | 11 MB | 12 ms |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 ms |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 ms |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 ms |
| Flameshot 15.0.0 | 18 MB | 6 MB | nicht gemessen |
| ShareX 22.4.0 | 139 MB | 58 MB | nicht gemessen |

<sub>Das ist ein informeller Test, nur zur Orientierung.</sub>

**Wie bekomme ich den Text aus einem Screenshot?**

Einen Bereich auswählen und **Text erkennen** wählen oder Ctrl+O drücken: Der Text erscheint in einem Feld neben der Auswahl und lässt sich markieren, bearbeiten und kopieren. Eine Tabelle behält ihre Spalten und landet in einer Tabellenkalkulation Zelle für Zelle, auf Wunsch auch als Markdown. Ctrl+Shift+C kopiert den Text sofort. Dafür braucht es das Texterkennungsmodul (12 MB; PaddleOCR-Modelle PP-OCRv6 mit ONNX Runtime, vollständig auf dem eigenen Computer): unter Einstellungen → OCR installieren, im Installer ankreuzen oder die portable Version mit OCR nehmen. Nach der Installation erscheinen die Textaktionen in der Werkzeugleiste. F4 und Shift+F4 starten eine Aufnahme, die den Text sofort erkennt oder kopiert.

**Wie nehme ich eine Farbe auf?**

Öffnen Sie den Farbwähler über das Tray-Menü oder mit `sniplite pick`. Standardmäßig ist keine Taste zugewiesen. Für F2 legen Sie die Taste unter **Einstellungen → Tasten** fest. Ein Klick kopiert die Farbe und ermöglicht weitere Aufnahmen. Umschalt wechselt zwischen `#RRGGBB` und `R, G, B`. Esc oder ein Rechtsklick schließt den Farbwähler. Während einer Aufnahme kopiert C die Farbe unter dem Cursor. Die Tastenkürzel des Editors lassen sich unter Einstellungen → Tastenkürzel ändern.

**Wie mache ich eine Scrollaufnahme?**

Den Bereich auswählen und Ctrl+L drücken: sniplite scrollt die Seite selbst und setzt sie dabei zusammen. Ein Klick auf den Statustext der Leiste pausiert oder setzt fort; selbst scrollen geht auch. Ein Streifen neben dem Bereich zeigt das Ergebnis. Enter kopiert, Esc bricht ab; speichern, anheften oder den Text erkennen geht ebenfalls.

Ein Klick auf den Stift in der Leiste öffnet die zusammengesetzte Aufnahme zur Bearbeitung. Das Mausrad verschiebt den Ausschnitt vertikal, mit gedrückter Umschalttaste horizontal. Beim Verschieben werden die Anmerkungen in die Arbeitskopie übernommen. Rückgängig gilt für den aktuellen Ausschnitt. Beim Speichern bleiben die Abmessungen des gesamten Bildes erhalten.

**Wie nehme ich den Bildschirm auf?**

Unter Einstellungen → Bildschirmaufnahme stehen MP4 (H.264), WMV (WMV9) und GIF für die normale Aufnahmeschaltfläche (Ctrl+Shift+R) zur Wahl; über die Schaltfläche GIF (oder Ctrl+Shift+G) lässt sich direkt ein animiertes GIF aufnehmen. Die Auswahl gilt für die nächste Aufnahme.

Bereich auswählen und Ctrl+Shift+R (oder Ctrl+Shift+G für GIF) drücken: Ein anpassbarer Rahmen und eine Aufnahmeleiste erscheinen, über die sich Format (MP4 / WMV / GIF), Bildrate, MP4-Audio (Aus / System / Mikro / Beide), Mauszeiger, Klick-Hervorhebung und ein 3-Sekunden-Countdown umschalten lassen. Eingabe oder Klick auf Start beginnt die Aufnahme (der Countdown lässt sich per Klick überspringen). Während der Aufnahme zeigt die verschiebbare Leiste Laufzeit, Format und Dateigröße samt Tasten für Cursor, Stummschalten, Pause (`Ctrl+Shift+P`), Verwerfen und Stopp. Unter **Einstellungen → Bildschirmaufnahme → Speicherort für Aufnahmen** können Sie einen eigenen Ordner festlegen. Die Aufnahme nutzt DXGI Desktop Duplication (mit GDI-Fallback) sowie Media Foundation (H.264/AAC MP4 oder WMV9) bzw. inkrementelle WIC-GIF-Kodierung unter Windows 10/11; DRM-geschützte Inhalte bleiben schwarz. Alle Aufnahmeleisten und Rahmen sind aus der Aufnahme ausgeschlossen.

**Wo werden die Aufnahmen gespeichert?**

Ctrl+S öffnet den Speichern-Dialog in dem Ordner, in dem Sie zuletzt gespeichert haben; beim ersten Mal, oder wenn es den Ordner nicht mehr gibt, im Standardspeicherort, falls Sie ihn geändert haben, sonst im Ordner Bilder. Schnellaufnahmen (Shift+F1) landen direkt im Standardspeicherort; das ist der Desktop, solange Sie ihn nicht in den Einstellungen auf der Seite Aufnahme ändern. Wer dort „Aufnahmen zusätzlich als Datei speichern“ ankreuzt, bekommt jede kopierte oder angeheftete Aufnahme auch als Datei in diesem Ordner. Unter „Dateinamenformat“ auf derselben Seite lässt sich wählen, wie die Dateien heißen, aus ein paar Mustern mit Datum und Uhrzeit. Mit „Dateinamen beginnen mit:“ darunter beginnt jeder Name mit dem Programm, dessen Fenster Sie aufgenommen haben, etwa `Obsidian_sniplite_2026-12-03_10-15-00.png`, oder mit dem Titel dieses Fensters, je nach Auswahl in der Liste darunter.

**Und wenn die Tastenkürzel ein Spiel stören?**

In den Einstellungen auf der Seite Tasten „Vollbild-Apps (z. B. Spielen) die Tastenkürzel überlassen“ ankreuzen: Solange ein Programm, das den ganzen Bildschirm füllt, im Vordergrund ist, gibt sniplite seine Tastenkürzel frei, und die Tasten gehen an dieses Programm; wechseln Sie zu einem anderen Fenster, holt es sie zurück. Programme, die nicht im Vollbild laufen, lassen sich unter „Tastenkürzel überlassen“ hinzufügen: auf „Verwalten“ klicken, dann mit „Neu“ einen Dateinamen wie `game.exe` eintragen oder mit „Durchsuchen“ das Programm auswählen. Oder im Tray-Menü „Tastenkürzel deaktivieren“ wählen: alle Tastenkürzel sind frei, bis Sie es noch einmal wählen.

**Wie viel Speicher braucht es?**

Meist etwa 50 MB, fast alles davon belegt der Grafiktreiber, direkt nach einer Aufnahme kurz etwas mehr. Wer weniger möchte, wählt in den Einstellungen auf der Seite Aufnahme den Modus Sparsam: etwa 2 MB, dafür langsamere Aufnahmen.

**Kann es beim Öffnen gleich aufnehmen und sich danach beenden?**

Auf der Seite Allgemein der Einstellungen „Beim Öffnen aufnehmen, danach beenden“ ankreuzen. Dann startet das Öffnen von sniplite sofort eine Aufnahme, und sniplite beendet sich, wenn sie fertig ist (und ihre Pins geschlossen sind). Mit Windows gestartet, bleibt es im Tray; Umschalt beim Öffnen gedrückt halten öffnet die Einstellungen. In der Kommandozeile tut `sniplite capture --once` dasselbe.

**Was bleibt auf meinem Rechner zurück?**

Es braucht keine Administratorrechte und fasst die Registrierung nicht an. Wer eine Einstellung ändert oder über den Speichern-Dialog speichert (er merkt sich den Ordner), bekommt eine Einstellungsdatei; wer sie löscht, hat wieder die Standardwerte.

**Wie ändere ich die Sprache?**

sniplite richtet sich nach der Sprache von Windows. Für eine andere öffnen Sie die Einstellungen über das Tray-Symbol und wählen sie unter Sprache.

**Wie aktualisiere ich es?**

Einmal am Tag fragt sniplite bei GitHub nach einer neueren Version. Gibt es eine, erscheint unten rechts ein Hinweis, der die Update-Seite öffnet. Updates verwenden das Installationsprogramm aus dem offiziellen GitHub-Release. Es steht auch unter Releases zum Download bereit. Geprüft wird nur die Versionsnummer, hochgeladen wird nichts; in den Einstellungen lässt sich das abschalten. Die portablen Versionen suchen nicht nach Updates: Die neue Version gibt es unter [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

**Wie deinstalliere ich es?**

Klicken Sie im Startmenü im Ordner sniplite auf „sniplite deinstallieren“. Programm, Einstellungen und Verknüpfungen werden entfernt.

**Gibt es eine Befehlszeile?**

Ja. `sniplite help` zeigt alle Befehle.

## Einstellungen

<img src="../pics/ui/de.png" alt="Einstellungen der Farbpipette">

## Selbst bauen

[w64devkit](https://github.com/skeeto/w64devkit) (oder ein anderes MinGW-w64) installieren, dessen Ordner `bin` in den PATH aufnehmen und `build.bat` ausführen; die Programme entstehen im Ordner `build`. Der Quelltext liegt in `src`: Die schnellen Teile sind Assemblerdateien (`.S`), die gcc mit dem GNU-Assembler übersetzt, der Rest ist C (`.c`). Es wird keine C-Laufzeitbibliothek gelinkt, nur die Systembibliotheken, die Windows mitbringt.

## Lizenz

[MIT](../LICENSE)

## Open Source von Dritten

sniplite selbst nutzt nur die Systembibliotheken von Windows. Das optionale Texterkennungsmodul ist die Arbeit anderer und wird unverändert mit deren Lizenzen oder Links darauf weitergegeben (im Ordner `ocr` des Moduls und auf der [Seite des Moduls](https://github.com/MrTangLuyao/sniplite/releases/tag/ocr-2)):

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) 1.26.0, Copyright (c) Microsoft Corporation, MIT-Lizenz
- Die von ONNX Runtime benötigten Laufzeitbibliotheken von [Microsoft Visual C++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) 14.51.36247 (`msvcp140.dll`, `msvcp140_1.dll`, `vcruntime140.dll`, `vcruntime140_1.dll`), Copyright (c) Microsoft Corporation, nicht Open Source: weitergegeben unter den [Lizenzbedingungen](https://visualstudio.microsoft.com/license-terms/) von Microsoft
- Die PP-OCRv6-Modelle von [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR), Copyright (c) PaddlePaddle Authors, Apache-Lizenz 2.0
- Ihre ONNX-Fassung stammt von [RapidOCR](https://github.com/RapidAI/RapidOCR), Apache-Lizenz 2.0
