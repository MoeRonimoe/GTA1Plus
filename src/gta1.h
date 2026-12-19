#pragma once

#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gta1
{
    struct Player
    {
        float x = 0, y = 0, z = 0;  // Blockkoordinaten (0..256)
        int angle = 0;              // Rohwert aus dem Spiel
        int ctrlType = 0;           // 0 Auto, 1 Zug, 2 zu Fuß, 3/4 fest, 5 Kamera
        int speed = 0;
    };

    // Stellen, an denen MGL Importe per "mov reg, [IAT]" lädt. cnc-ddraw überschreibt diese
    // IAT-Einträge beim Laden mit eigenen Hooks, deshalb biegen wir die Lesebefehle selbst um.
    struct ImportLoads
    {
        uintptr_t iatSlot;
        const uintptr_t* sites;
        size_t count;
    };
    ImportLoads GetProcAddressLoads();
    ImportLoads PeekMessageLoads();

    // Stelle, an der MGL DirectDrawCreate über eine Speicherzelle aufruft ("call [cell]"); 0 = nicht nötig.
    // In der Classics-Ausgabe lädt der ASI-Loader die Mod erst, während das Spiel sich die Funktion holt.
    struct CallCell
    {
        uintptr_t site;
        uintptr_t cell;
    };
    CallCell DirectDrawCreateCall();

    bool Init(HMODULE exe);        // prüft die GTA.exe-Version und installiert die Spiel-Hooks
    bool Supported();
    void SetHudCallback(void (*cb)()); // läuft nach jedem HUD-Zeichnen im Spiel
    bool InGame();                 // HUD wurde in den letzten 500 ms gezeichnet
    unsigned HudCount();
    bool GetPlayer(Player& out);

    void* PrimarySurface();        // IDirectDrawSurface* von MGL
    int PageCount();               // 1 = ohne Backbuffer, 2 = Double-Buffering
    void* DirectDrawObject();      // IDirectDraw* von MGL
    bool IsPageSurface(void* surface); // Primary oder eine der weiteren Seiten, in die MGL zeichnet

    bool IsSinglePlayer();
    int  RunState();               // 1 = läuft, 2 = pausiert
    void Pause();
    void Resume();
    void QuitLevel();              // zurück ins Hauptmenü, wie die bestätigte Beenden-Abfrage
    bool ReloadLevel();            // denselben Level ohne Hauptmenü neu starten; false, wenn die Spielversion es nicht kann

    // Läuft jeden Frame nach der Simulation direkt vor dem Zeichnen der Welt (Spiel-Thread)
    void SetPreRenderCallback(void (*cb)());
    // Schussrichtung des Spielers, wenn sie von der Blickrichtung abweicht (Seitwärtslaufen), sonst -1
    void SetPlayerFireAngle(int angle);

    // Kamera eines Frames, alles in Weltpixeln (64 je Block, z wächst nach unten, 0 = oberste Ebene).
    // Projektion des Spiels: Bild = Bildmitte + (Welt - Kamera) * focal / (height + z)
    struct CameraView
    {
        float x, y;                       // Bildmittelpunkt, wie ihn das Spiel bestimmt hat
        float playerX, playerY, playerZ;  // Spielfigur bzw. ihr Fahrzeug
        float radius;                     // ungefähre halbe Größe der Figur bzw. des Fahrzeugs
        float height, focal;
        float squash;                     // senkrechter Bildfaktor (1 oder 5/6)
        float halfW, halfH;               // halbe Bildgröße in Pixeln der Spielauflösung
        int ctrlType;                     // 0 Auto, 1 Zug, 2 zu Fuß
        int angle;                        // Richtung der Figur bzw. des Fahrzeugs (Rohwert, 1024 = 360°)
        float zoom;                       // Zoomwert des Spiels; der Sichtbereich ist (height + 384) * 160 / zoom breit
    };
    // Kamerasteuerung: der Filter läuft jeden Frame, nachdem das Spiel den Bildmittelpunkt bestimmt hat,
    // und liefert einen zusätzlichen Versatz in Weltpixeln. view = nullptr, solange die Kamera nicht der
    // Spielfigur folgt (Zwischensequenz o.ä.)
    bool SetCameraFilter(void (*filter)(const CameraView* view, float& dx, float& dy));
    // Wo die Spielfigur (bzw. ihr Fahrzeug) im letzten Bild steht, in Pixeln der Spielauflösung
    bool PlayerScreenPos(float& x, float& y);
    // So viele Bildpixel breit und hoch ist ein Texturpunkt des Bodens unter der Spielfigur im gerade gezeichneten Bild
    bool PixelsPerTexel(float& x, float& y);
    bool GetCameraView(CameraView& out);

    // Kippkamera: Rückruf am Ende der Kameraführung, direkt bevor das Spiel das Bild vorbereitet und zeichnet.
    // Nur darin OverrideRenderCamera aufrufen: Mittelpunkt (Weltpixel) und Verkleinerung (>= 1) gelten bis nach
    // dem Zeichnen, dann stellt gta1 alles wieder her. used = tatsächliche Verkleinerung (ganzzahlige Kamerawerte)
    bool SetCameraOverride(void (*cb)());
    // Sichtbereich der Spiellogik um diesen Faktor vergrößern (Verkehr entsteht und verschwindet weiter draußen)
    // und feste Kamera im Fahrzeug und zu Fuß aus Höhe und zoom (0 = wie im Spiel); auch während des Spiels änderbar
    bool SetViewOptions(float viewRectScale, int vehicleHeight, int vehicleZoom, int footHeight, int footZoom);
    bool OverrideRenderCamera(float centerX, float centerY, float shrink, float& used);
    // Läuft, wenn die Welt fertig gezeichnet ist und bevor das Spiel sein HUD darüberlegt
    void SetBeforeHudCallback(void (*cb)());
    // Speicher der Seite, in die das Spiel gerade zeichnet
    struct DrawBuffer
    {
        uint8_t* bits;
        int pitch, width, height, bytesPerPixel;
    };
    bool GetDrawBuffer(DrawBuffer& out);
    bool TiltCameraAvailable();    // Zeichenpuffer und Kamera dieser Spielversion sind bekannt

    // Umschließt das HUD-Zeichnen des Spiels: draw bekommt die Funktion, die das HUD zeichnet
    void SetHudDrawer(void (*draw)(void (*drawHud)()));
    // HUD in ein eigenes, um "factor" kleineres Bild zeichnen lassen (zum Vergrößern): zwischen Begin und End
    // zeichnet das Spiel nach "bits" (Zeilenlänge wie seine eigene Seite, width x height Pixel) und rechnet alle
    // Positionen für dieses kleinere Bild aus. Geht nur, wo die nötigen Stellen des Spiels bekannt sind.
    bool CanRedirectHud();
    bool BeginHudLayer(uint8_t* bits, int width, int height, int factor);
    void EndHudLayer();

    // Im Hauptmenü gewähltes Portrait (0 Ulrika .. 7 Kivlov) bzw. -1
    int PlayerCharacter();
    // Farbvariante, die das Spiel dem Charakter gibt (Haare/Haut je Charakter, Oberteil je Spielerplatz)
    int PlayerDefaultRemap();
    // Farbvariante (0..63) der Spielfigur zu Fuß
    bool GetPlayerPedRemap(int& remap);
    void SetPlayerPedRemap(int remap);

    // Spielregeln ([Gameplay]); false, wenn der Spielcode nicht wie erwartet aussieht
    bool EnableKeepMultiplier();   // Verhaftung halbiert den Multiplikator nicht mehr
    // Bäume, Laternen, Pfosten und die Masten von Schildern und Ampeln halten Fahrzeuge nicht mehr auf; lässt sich
    // im laufenden Level umschalten.
    // Liefert false, wenn die Spielversion es nicht kann.
    bool SetTreeCollision(bool remove);
    // Lenkhilfe: richtet den Wagen der Spielfigur sacht auf die nächste Himmelsrichtung aus, sobald die Lenkung ruht
    // (0 aus, 1 leicht, 2 mittel, 3 stark); lässt sich jederzeit umstellen. false, wenn die Spielversion es nicht kann.
    bool SetSteerAssist(int level);
    // Straßenbahn in San Andreas: die Bahnen, die das Spiel auf den Gleisen der Fahrbahn schon vorsieht, aber
    // abgeschaltet hat; wirkt ab dem nächsten Levelstart. false, wenn die Spielversion es nicht kann.
    bool SetTrams(bool on);
    bool TramsAvailable();         // GTA1-Städte (1.0.0.1, Classics); London hat kein San Andreas

    // Brandbombe: die gestrichene fünfte Waffe (Symbol im Style, Kistentyp 5 ohne Wirkung). Das Spiel selbst kennt
    // nur die Waffen 0 (Faust) bis 4 - Waffe 5 an der Spielfigur bricht es sofort ab -, alles Weitere macht der Mod.
    bool FirebombAvailable();      // 1.0.0.1 und Classics
    // Drive-by aus GTA London: im Fahrzeug schräg nach vorn aus dem Fenster schießen (Feuertaste, aktuelle Waffe).
    // London 1969 hat ihn hinter dem Cheat-Namen DRIVEBY, London 1961 immer (dort nicht abschaltbar). Spiel-Thread.
    bool DriveByAvailable();
    bool SetDriveBy(bool on);
    bool DebugDriveByShot();       // Debug: Schuss aus einer Kopie der Figur wie beim Drive-by
    // Kisten: convert darf beim Aufstellen Typ und Menge ändern (x, y wie im Spiel), picked läuft, wenn ein Spieler
    // eine Kiste vom Typ 5 aufhebt (sonst passiert dabei nichts)
    bool HookCrates(void (*convert)(int& type, int& amount, int x, int y), void (*picked)(int player, int amount));
    // Waffensymbol im HUD des Spiels: solange selected(ammo) true liefert, zeigt es statt der Faust den Kanister
    bool HookFirebombHud(bool (*selected)(int& ammo));
    int  PlayerWeapon();           // Waffe des lokalen Spielers: 0 Faust, 1 Pistole .. 4 Flammenwerfer; -1 unbekannt
    bool PlayerHasWeapons();       // Munition für irgendeine Waffe 1..4
    int  LocalPlayerIndex();
    // Spielfigur zu Fuß: Position in Weltpixeln (64 je Block, z wächst nach unten), Blickrichtung 0..1023
    bool PlayerFoot(float& x, float& y, float& z, int& angle);
    // Weltpixel <-> Pixel der Spielauflösung, mit der Projektion des letzten Bilds
    bool WorldToScreen(float x, float y, float z, float& sx, float& sy);
    bool ScreenToWorld(float sx, float sy, float z, float& x, float& y);
    bool IsBuilding(float x, float y, float z);   // Block an dieser Stelle (Weltpixel) ist ein Gebäude
    int  SpawnCar(int model, int angle = 0);   // Fahrzeug neben der Spielfigur aufstellen (Test); Nummer oder -1
    // Fahrzeug aufstellen wie PARKED in der Missionsdatei: Block x, y, Block des Bodens z; Nummer oder -1
    int  CreateCar(int x, int y, int z, int model, int angle);
    // Hubschrauber: Fahrzeug der Spielfigur (Nummer, Modell) oder false zu Fuß; Orte in Weltpixeln (z kleiner =
    // höher, 0 = Oberkante der Karte); Boden unter einem Punkt ab Höhe z
    bool PlayerCar(int& car, int& model);
    // Texte, die in der Sprachdatei des Spiels fehlen (Name des Hubschraubers "car88"): lookup(Schlüssel) liefert
    // einen eigenen Text oder nullptr, dann sucht das Spiel wie immer
    bool SetExtraTexts(const char* (*lookup)(const char* key));
    bool CarPlace(int car, float& x, float& y, float& z, int& angle);   // angle 0..1023, 0 = Süden, gegen den Uhrzeigersinn
    void SetCarPlace(int car, float x, float y, float z, int angle);
    void SetCarDamage(int car, int damage);                             // 100 = explodiert
    void ScaleCarThrust(int car, float factor);                         // Schub des Modells (car_info) gegenüber dem Original
    int  CarNear(float x, float y, float z, float radius, int exclude); // Fahrzeug im Umkreis (Weltpixel, Höhe ±48)
    void KillPlayer();
    float GroundBelow(float x, float y, float z);
    bool IsSolidBlock(int x, int y, int level);   // Block x, y in Ebene level (0 = oben) ist Gebäude oder hat einen Deckel
    // Ein Fahrzeug bewegt der Mod selbst (-1 = keins): die Physik des Spiels lässt es aus, beim Zeichnen fehlt es;
    // beim Zurückgeben steht es still und die Physik übernimmt Ort und Richtung aus SetCarPlace
    bool ModCarAvailable();
    bool SetModCar(int car);
    void SyncModCar();                                                  // nach SetCarPlace: Physik und Umriss nachziehen
    void SetCameraFlight(float t);                                      // 0..1: Kamera wie bei schneller Fahrt
    void SetModCarDrawn(bool byGame);                                   // doch vom Spiel zeichnen lassen
    bool Explode(float x, float y, float z);      // Explosion wie eine Rakete des lokalen Spielers (Weltpixel)
    int  TriggerGunTriggers();                     // Brandbombenwurf: GUN_TRIG/GUN_SCREEN_TRIG wie bei einem Schuss
    bool ShowPickupMessage(const wchar_t* text);   // roter Text oben wie beim Aufheben einer Waffe
    bool GuardTurretDelete();                      // Absturz beim Zerstören eines Fahrzeugs ohne Turm-Objekt verhindern
    bool EnableAllCharacters();    // Hauptmenü: Frauen auch in nicht-englischen Sprachversionen wählbar
    bool EnableQuickRetry();       // nach "MISSION FEHLGESCHLAGEN" Skriptpausen bis zum Neuaufbau verkürzen
    bool EnableSteadyCamera();     // Kamera folgt enger statt zu schwimmen (Patch aus GTAforums: shl 5 -> shl 2)

    // Ereignisse aus dem Missionsskript (Spiel-Thread): Ansage mit Textnummer, geschaffte Mission (bei Telefonmissionen,
    // sobald das Skript die Telefongruppe wieder einschaltet - in San Andreas also am Ende einer ganzen Kette)
    enum class ScriptEvent { Brief, MissionEnd };
    bool SetScriptEventCallback(void (*cb)(ScriptEvent event, int value));
    // Eine Telefonmission läuft gerade (auch gescheitert, solange der neue Versuch aussteht)
    bool MissionActive();
    // Text zur Nummer aus den Texten des Spiels (FXT), leer wenn unbekannt
    bool LookupText(int id, std::wstring& out);

    // Spielstand zwischen Missionen: Skriptzustand (Objekte, Prozesse, Zeilen) und Spielerwerte
    struct GameState
    {
        uint32_t exeStamp = 0, levelHash = 0;
        int character = -1;
        int32_t score = 0;
        int16_t multiplier = 1, armor = -1;     // Rüstungen; -1 = nicht gespeichert (Stände bis Version 4)
        int16_t firebombs = -1;                 // Brandbomben (vom Mod geführt); -1 = nicht gespeichert (bis Version 5)
        uint8_t jailCard = 0, lives = 0, ammo[4] = {};
        bool hasPos = false, hasAngle = false;
        int32_t x = 0, y = 0, z = 0;    // Festkomma wie im Spiel (22 Nachkommabits = 1 Block)
        int16_t angle = 0;
        std::vector<uint8_t> objects, procBlock, procState, lines;
        std::vector<uint8_t> triggers;          // leer bei Spielständen der Version 1
        std::vector<uint8_t> doors;             // je Tor 1 = aus; leer bei Spielständen bis Version 2
        std::vector<uint8_t> arrows;            // Missionspfeil und roter Pfeil; leer bis Version 3
        std::vector<uint8_t> cars;              // Fahrzeuge der Skriptobjekte (Ort, Modell)
        bool hasCars = false;                   // cars ist gespeichert (ab Version 7)
        std::vector<uint8_t> peds;              // lebende Figuren der Skriptobjekte (Ort, Richtung)
        bool hasPeds = false;                   // peds ist gespeichert (ab Version 8)
        std::vector<uint8_t> crates;            // stehende Kisten (Lage, Typ, Menge)
        bool hasCrates = false;                 // crates ist gespeichert (ab Version 9)
        std::vector<uint8_t> procTriggers;      // je Skriptprozess der Auslöser, der ihn gestartet hat; ab Version 10
        int8_t targetReached = -1;              // Punkteziel erreicht (rote Punktzahl); -1 = nicht gespeichert (bis 10)
        int16_t crimes[20] = {};                // Straftaten der Auswertung: 10 seit der letzten Festnahme, 10 im Level
        bool hasCrimes = false;                 // crimes ist gespeichert (ab Version 12)
        // Objekte, die das Skript erst im Spiel anlegt (KICKSTART): von denen der mission.ini bis zum Tabellenende
        std::vector<uint8_t> sideObjects;
        bool hasSideObjects = false;            // sideObjects ist gespeichert (ab Version 13)
    };
    // Das Skript hat den Level fertig eingerichtet (Waffen, Tore, Kräne; dauert 4 bis 9 Sekunden). Vorher darf
    // kein Stand geladen oder gespeichert werden. msSinceLevelStart zählt nur, wenn der Skript-Hook fehlt.
    bool LevelSetUp(unsigned msSinceLevelStart);
    bool CanUseSaves();                        // im Level, Einzelspieler, Adressen bekannt
    uint32_t LevelHash();                      // erkennt den Level (Abschnitt der mission.ini)
    bool CaptureGameState(GameState& out);     // Spiel-Thread
    const char* RestoreGameState(const GameState& in); // Spiel-Thread; nullptr = geladen, sonst Grund

    // Ziel des Missionspfeils (which 0) bzw. des roten Pfeils (which 1) in Blockkoordinaten
    bool GetArrowTarget(int which, float& x, float& y);
    // Pfeile, die das Spiel zeichnet: Missionspfeil, roter Pfeil, Pfeil auf der Figur unter Brücken und Dächern
    bool SetArrowsShown(bool mission, bool red, bool cover);

    // Fahndung: Stufe 0..4 und die Punkte dahinter (jede Straftat gibt welche)
    bool WantedAvailable();
    bool GetWanted(int& level, int& points);
    bool ChasedWithin(float blocks);   // ein Wagen, der den Spieler gerade verfolgt, ist so nah
    bool LowerWanted();                // eine Stufe weniger, bei 0 endet die Verfolgung

    // Turm des Panzers, in dem der Spieler sitzt, auf eine Richtung drehen (Spielwinkel 0..1023, -1 = nicht mehr)
    bool TurretAvailable();
    bool PlayerInTank();
    void AimTurret(int angle);

    // Zustand der Steuerungstasten, wie ihn das Spiel aus den Tastenereignissen pflegt
    struct KeyboardInput
    {
        int steer;       // -7 .. 7
        int gas, brake;  // 0 .. 3
        bool jump, fire, horn, weaponNext, weaponPrev;
    };
    KeyboardInput GetKeyboardInput();

    // Filter für das Eingabepaket des lokalen Spielers (läuft einmal pro Frame der Hauptschleife)
    void SetInputFilter(uint32_t (*filter)(uint32_t packet));

    bool IsPlayerOnFoot();
    void SetPlayerPedAngle(int angle); // Spielwinkel 0..1023 (0 = Süden, gegen den Uhrzeigersinn)

    // Lebensenergie der Spielfigur 0..100, auch im Fahrzeug, bzw. -1
    int  PlayerHealth();
    // Spielfigur steht in Flammen (verliert dann jeden Frame einen Lebenspunkt)
    bool IsPlayerBurning();
    // Flammen an der Spielfigur entfernen (nur im Spiel-Thread)
    bool ExtinguishPlayer();
    // Brennen gilt für DEAD_ARRESTED nicht mehr als Tod (mit der Löschfunktion überlebt man es)
    bool EnableBurningAlive();
    // Steht eine Kiste auf dem Block (bx, by)?
    bool CrateAt(int bx, int by);
    // Test: Spielfigur anzünden wie eine Flamme im Spiel (nur im Spiel-Thread)
    bool IgnitePlayer();
    // Spielfigur tot oder im Sterben
    bool IsPlayerDead();
    // Schaden statt sofortigem Tod, in Prozent der vollen Lebensenergie: Kugeln aus Pistole und Maschinenpistole
    // treffen so nur die Spielfigur (100 = tödlich wie im Original), ein Faustschlag jede getroffene Figur
    // (0 = kein Schaden wie im Original). EnableDamage einmal beim Start, SetDamage jederzeit
    bool EnableDamage();
    void SetDamage(int pistol, int machineGun, int punch);
    // Für die Controller-Vibration: was sich an der Spielfigur von Schritt zu Schritt ändert
    struct Feedback
    {
        bool onFoot = false;
        int health = 0;                 // Lebensenergie der Figur 0..100, 0 = tot
        unsigned shots = 0;             // zählt jeden eigenen Schuss
        int weapon = 0;                 // Waffe des letzten Schusses: 1 Pistole, 2 Maschinenpistole, 3 Raketen, 4 Flammen
        int car = -1;                   // Nummer des gesteuerten Fahrzeugs, -1 = keins
        int carDamage = 0;              // sein Schaden 0..100
        float x = 0, y = 0;             // Blockkoordinaten
    };
    bool GetFeedback(Feedback& out);
    // Jede Explosion im Level melden (Spiel-Thread, mitten im Spielschritt); false, wenn der Spielcode nicht passt
    bool SetExplosionCallback(void (*cb)(float x, float y));

    // Fortschritt im laufenden Level: die Zahlen aus der Pausenanzeige des Spiels
    struct Progress
    {
        int score = 0, target = 0;      // Ziel: mit so vielen Punkten ist das Level geschafft
        int missionsDone = 0, missionsTotal = 0;
        int secretsFound = 0, secretsTotal = 0;
        int lives = 0, multiplier = 0;
    };
    bool GetProgress(Progress& out);

    // Brennschaden für die Spielfigur aussetzen (Flammen bleiben sichtbar); EnableBurnPause einmal beim Start
    bool EnableBurnPause();
    void SetPlayerBurnPaused(bool paused);
    // Nur fürs Zeichnen dieses Frames: Animationsbild (anim, -1 = das echte) und Blickrichtung (-1 = unverändert)
    // der Spielfigur setzen. Direkt vor dem Zeichnen im Spiel-Thread aufrufen.
    void ShowPlayerPose(int anim, int angle);
    bool GetPlayerPedAngle(int& angle);
    // Scancode der Sprungtaste aus den Spieleinstellungen (+0x100 = erweiterte Taste)
    int  JumpKeyScancode();

    // Läuft beim Levelstart mit der Style-Datei (Grafik der Stadt), die das Spiel öffnen will, und liefert die, die es
    // stattdessen bekommt
    void SetStyleChooser(std::wstring (*choose)(const std::wstring& file));
    std::wstring StyleFile();   // die Style-Datei, die das Spiel geladen hat; leer = noch keine
    std::string MapFile();         // zuletzt vom Spiel geöffnete .cmp (voller Pfad)
    bool IsLondon();   // London 1969 oder 1961
    unsigned MapGeneration();      // zählt hoch, sobald eine andere Karte geöffnet wird
    unsigned LevelLoads();         // zählt bei jedem Levelstart hoch (Karte wird geöffnet)

    // Befehl im Missionsskript des laufenden Levels. Index = Reihenfolge der Befehlszeilen im Abschnitt der mission.ini
    struct ScriptCommand
    {
        uint16_t command = 0;
        int32_t obj = 0, succ = 0, fail = 0, data = 0, score = 0;
    };
    bool GetScriptCommand(int index, ScriptCommand& out);
    // Mehr Zeit für Missionen: marks je Befehl (Index wie oben); TimerBrief = Countdown in Sekunden (P_BRIEF_TIMED,
    // KF_BRIEF_TIMED), TimerDeadline = Frist in Bildern (SURVIVE, LOCATE, STEAL, GOTO). Beim ersten Ausführen bekommt
    // ein markierter Befehl seconds dazu. marks = nullptr: aus. Spiel-Thread.
    enum TimerMark : uint8_t { TimerNone = 0, TimerBrief = 1, TimerDeadline = 2 };
    void SetTimerExtension(const std::vector<uint8_t>* marks, int seconds);
    std::string MissionFile();     // zuletzt gelesenes Missionsskript (voller Pfad)
    // Zeilennummern der Objekte aus dem Missionsskript des laufenden Levels (ohne die erste)
    bool ScriptObjectLines(std::vector<int>& lines);
    // Objekt aus der Zeile <line> des Missionsskripts: Typ und Handle (Auslöser: Platz in der Auslöser-Tabelle,
    // Fahrzeug: Nummer, Telefon: -1 = abgenommen). Spiel-Thread.
    bool ScriptObjectHandle(int line, int32_t& type, int32_t& handle);
    // Auslöser aus der Objektzeile <line> (MPHONES, CARTRIGGER, TRIGGER ...): Art (12 Telefongruppe, 9 Einsteigen in
    // ein Fahrzeug, 4 Ort), Zustand (1 scharf, 3 ausgelöst, 4 aus) und Ort in Blöcken (Mitte). false: keiner. Spiel-Thread.
    bool ScriptTrigger(int line, int& kind, int& state, float& x, float& y);
    // Fahrzeug aus der Objektzeile <line> (PARKED ...): Ort in Blöcken; false, solange es nicht da oder ein Wrack ist
    bool ScriptCarPos(int line, float& x, float& y);
}
