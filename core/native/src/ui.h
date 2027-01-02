// Eingaben der Java-Huelle an den nativen Renderer (Einstellungen, Status, Texte, Apps) und Befehle zurueck.
#pragma once
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "font.h"
#include "gfx.h"
#include "weather.h"

namespace k706 {

/** Persistente Einstellungen (SharedPreferences "k706"), von Java gespiegelt; Aenderungen gehen als Befehl zurueck. */
struct Prefs {
    int theme = 0, accent = 0, surface = 0, overColor = 0, limitSign = 0, overStyle = 0, cockpitDay = 0, cockpitNight = 0;
    uint32_t accentCustom = 0xFF4FC3F7;
    bool oemLogo = true;
    float tankCap = 55.f;
    // v2.7 Flow + Garage: Stufe (0 Aus, 1 Dezent, 2 Lebendig), Bewegung reduzieren, Meilensteine, gesehen, abgewaehlte Kosmetik
    int flow = 1, flowCalm = 0, garage = 0, garageSeen = 0, flowCosOff = 0;
    // v2.8: Beifahrer-Zuordnung (Byte << 16 | invertiert 0x100 | Maske, 0 = keine), Display folgt Kombi-Dimmer
    int pbelt = 0, pseat = 0; bool dimFollow = true;
    // v2.13: Wettereffekte (Open-Meteo an der GPS-Position + Frost aus der CAN-Aussentemperatur), Standard an
    bool weatherFx = true;
    // v2.15 (Astra Rev. 3): genau drei Familien 0 Apex, 1 Maxim, 2 Nitro; eigener Akzent je Familie; (v2.16: kein Verbrauchsprofil mehr – Liter aus Motordaten)
    int family = 0;
    uint32_t famColor[3] = {0xFF83FF32, 0xFFFF5973, 0xFF52F6FF};
    bool famOn[3] = {false, false, false};
};

/** v2.9 Meine Designs: Aktionen fuer CMD_DESIGN (Java besitzt die Liste in den Prefs "my_designs"). */
enum { DESIGN_SAVE = 1, DESIGN_RENAME = 2, DESIGN_DELETE = 3, DESIGN_RENAME_PRESET = 4 };
static const int MY_DESIGNS_MAX = 6;
struct MyDesign { std::string name; int day = 0, night = 0, accent = 0, surface = 0; uint32_t custom = 0xFF4FC3F7;
                  int family = 0; bool colorOn = false; uint32_t color = 0; };   // v2.15: Familie + eigener Akzent

struct AppEntry {
    std::string label, key, pkg;
    int iconW = 0, iconH = 0;
    std::shared_ptr<std::vector<uint32_t>> iconArgb;   // ARGB (nicht vormultipliziert), wird beim Zeichnen zur Textur
};

/** Von Java geschobene Werte (Mutex; der Renderer kopiert einmal je Bild). */
struct HostInfo {
    bool sysNight = true, wifi = false, vpn = false, paused = false;
    std::string version = "v?";
    std::string toastText; int64_t toastStart = 0;     // uptime ms, 0 = nichts
    bool toastAllowed = true;
    std::string target[3]; std::string targetLabel[3];
    std::vector<std::string> diag;                      // Diagnosezeilen (Java baut sie aus Waechter-/Kartenstatus)
    std::string setTorque, setModel, setStand;          // Einstellungsseite
    std::string setDim;                                 // v2.8: Zustand Displayhelligkeit (Kombi-Dimmer)
    WeatherInfo wx; std::string setWeather;             // v2.13: aktuelles Wetter + Statuszeile (setLines 4)
    std::vector<MyDesign> myDesigns;                    // v2.9: eigene Designs (setLines 2)
    std::string myDesignsRev;                           // v2.11: Listenrevision = empfangene Zeilen, mit '\n' verbunden (Java prueft beim Loeschen)
    std::string styleNames[5];                          // v2.9: umbenannte Vorlagen, leer = Originalname (setLines 3)
    std::shared_ptr<std::vector<AppEntry>> apps;        // nullptr = laedt
    uint64_t appsGen = 0;
    int sysTop = 0;
    // v2.15 Fahrtenbuch (setLines 5 Liste, 6 Detail, 7 Verlaufsfenster); Revisionen zaehlen jede Lieferung
    std::vector<std::string> tripList, tripDetail, tripWindow;
    uint64_t tripListRev = 0, tripDetailRev = 0, tripWindowRev = 0;
    bool tripRecording = false;                         // Einstellungszeile "rec=1": Punkt + "Läuft" am Fahrtenbuch
    std::vector<std::string> changelog; uint64_t changelogRev = 0;   // v2.18 Was ist neu (setLines 8, Java Changelog)
};

enum Cmd {
    CMD_PREFS = 1,        // s = "i:key=1;b:key=0;s:key=x;-key"
    CMD_TILE = 2,         // arg = Kachel 0..2 (Java prueft Ziel; fehlt es: setMode(PICK))
    CMD_LAUNCH = 3,       // s = "pkg/act" oder "pkg"
    CMD_LOAD_APPS = 4,
    CMD_PICK_SET = 5,     // arg = Slot, s = Paket
    CMD_ANDROID_SETTINGS = 6,
    CMD_PAGE = 7,         // arg = Seite (Java liefert Diagnose-/Einstellungstexte nur bei Bedarf)
    CMD_DESIGN = 8,       // v2.9 Meine Designs: arg = Aktion * 1000 + Index (DESIGN_*), Java speichert und fragt Namen ab
    CMD_TRIP_LIST = 9,    // v2.15 Fahrtenbuch: arg = Versatz (Zeilen ab)
    CMD_TRIP_OPEN = 10,   // arg = Anfrage-Nr., s = Fahrt-ID
    CMD_TRIP_WINDOW = 11, // arg = ms seit Fahrtbeginn, s = "id\treq"
    CMD_TRIP_CANCEL = 12,
    CMD_TRIP_DELETE = 13, // v2.16: s = Fahrt-ID (zweistufig bestaetigt; Java schuetzt die laufende Fahrt)
    CMD_SPRIT_KEY = 14,   // v2.17: Tankerkoenig-Schluessel von USB importieren (Android-Dateiauswahl)
    CMD_TRIP_LIVE = 15,   // v2.19: arg = Anfrage-Nr., s = Fahrt-ID – Zwischenstand der laufenden Fahrt (hoechstens 1 Hz, ohne Archivlesen)
};

using CommandSink = std::function<void(int, int, const std::string&)>;

enum { F_INTER = 0, F_INTER_B, F_BARLOW_B, F_BARLOW_BI, F_DM, F_DM_B, F_MANROPE, F_MANROPE_B, F_JOST, F_ROBOTO, F_ROBOTO_B, F_COUNT };

/** Schriften: eingebettete OFL-Teilmengen (von Java entpackt) + Systemschriften, mit Ausweichketten. */
struct Fonts {
    FontRef emb[F_COUNT];
    FontRef sysReg, sysBold, sysMed, condB, condBI;
    std::vector<FontRef> extra;    // Symbole/CJK
    Face face[F_COUNT];
    Face regular, bold, medium;
    Face flut;                     // 2.22.3 Flutlicht: Inter Bold an den Stellen der schmalen Barlow
    int gen = 0;
    // v2.9 Maxim: Rennstrecken-Hintergrund (Astra, 960 x 540 ARGB, aus Java dekodiert); fehlt -> Ersatzflaeche bg
    std::shared_ptr<const std::vector<uint32_t>> circuit; int circuitW = 0, circuitH = 0;
    void setCircuit(std::shared_ptr<const std::vector<uint32_t>> px, int w, int h) {
        if (!px || w <= 0 || h <= 0 || px->size() != (size_t)w * h) return;
        circuit = std::move(px); circuitW = w; circuitH = h; gen++;
    }
    void loadSystem(const char* dir);
    void setEmbedded(int id, std::vector<uint8_t> bytes);
    void rebuild();
};

}  // namespace k706
