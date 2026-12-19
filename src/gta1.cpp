#include "gta1.h"
#include "hooks.h"
#include "log.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <unordered_map>
#include <vector>

namespace gta1
{
    namespace addr
    {
        constexpr int       PedCount      = 620;      // Figuren in der Tabelle (die Spielfigur liegt um 300)
        constexpr int       ObjectCount   = 0xDAC;
        constexpr int16_t   ObjFlames     = 0x2E;     // o_lfire
        constexpr int       ScriptProcs   = 32;
    }

    // Aufbau der Spieldaten. GTA.exe 1.0.0.1 und London packen ihre Strukturen lückenlos (die Vorgabewerte hier);
    // die Classics-Ausgabe von 2002 richtet sie aus, dort sind alle Strukturen größer und die Felder verschoben.
    struct Layout
    {
        // Fußgänger (PedStruct + ID * PedStride)
        int PedStride   = 235;
        int PedId       = 0x00;
        int PedAnim     = 0x17;     // int16 Animationsbild (0x88 steht, 0xAF..0xB2 fällt, 0xE9..0xED liegt)
        int PedCanFire  = 0x41;     // byte: darf schießen
        int PedHealth   = 0x44;     // byte Lebensenergie 0..100
        int PedArmor    = 0x45;     // byte 1: Rüstung hält Kugeln ab (gesetzt beim Einsammeln, 0x4425F0)
        int PedFlames   = 0x52;     // int16 Handle der Flammen an der Figur (-1 = brennt nicht)
        int PedWeapon   = 0x59;     // int32 Waffe: 0 Faust, 1 Pistole, 2 Maschinenpistole, 3 Raketen, 4 Flammen
        int PedFireWait = 0x5D;     // int16 Schritte bis zum nächsten Schuss
        int PedPose     = 0x66;     // int32 Zustand: 2 zu Fuß, 5 erschossen, 0x15 getroffen/stirbt, 0x17 tot, 0x18 im Wasser
        int PedTarget   = 0x7C;     // int16 Figur, die ein Passant gerade angreift
        int PedPos      = 0x83;     // int32 x, y, z
        int PedAngleOfs = 0x99;     // int16 Blickrichtung
        int BulletOwner = 0x1E;     // Geschoss: int16 Figur, die es abgefeuert hat
        // Objekt-Plätze: +0 Handle, Typ, belegt, Besitzer, Art des Besitzers (2 = Fußgänger), nächstes aktives Objekt
        int ObjectSize = 130, ObjType = 0x0A, ObjUsed = 0x0C, ObjOwner = 0x14, ObjOwnerKind = 0x18, ObjNext = 0x22;
        int ObjPos = 0x2A;            // x, y, z des Objekts (je int32, 22 Nachkommabits = 1 Block)
        int PlayerStride  = 417;    // Spieler-Struktur
        int ScriptObjSize = 29;     // Objekte aus mission.ini: +0 Typ, +4 Wert/Handle
        int LineSize = 22, LineFields = 2;  // Skriptzeile: Befehl (uint16), ab LineFields fünf int32
        int TriggerSize = 29;       // Auslöser (ENABLE/DISABLE): +0 Zustand
        int TriggerRadius = 0x13;   // int Umkreis in Blöcken (Lage: byte x, y, z ab +0x10)
        // Tore und Schranken (DOOR, BARRIER ...) liegen bei der Auslöser-Tabelle, Abstände ab A.Triggers
        // (1.0.0.1: Tor-Logik 0x4905A0, DOOR_ON 0x48A5F0, DOOR_OFF 0x48A5B0)
        int DoorCount = -0x520;     // int32 Anzahl der Tore
        int DoorsOn   = -0x0C;      // int32, zählt mit jedem Einschalten hoch; bei 0 läuft die Tor-Logik nicht
        int DoorTable = 0x1988;
        int DoorSize  = 36, DoorState = 1, DoorOff = 5;   // int32 Zustand (2, 3 = in Bewegung), int32 aus 1 / an 0
        // Ziel eines Pfeils (A.ArrowMain, A.ArrowRed): int32 Typ, int16 Index, Position x, y, z, int32
        int ArrowSize = 22;
    };

    // Adressen je Spielversion, per Disassembler ermittelt. 0 = in dieser Version (noch) nicht bekannt;
    // die Funktion des Mods, die sie braucht, bleibt dann aus.
    struct Addresses
    {
        const char* name = "";
        uint32_t  timestamp = 0;      // Zeitstempel im PE-Kopf der exe

        uintptr_t HudDraw = 0;        // zeichnet HUD; läuft jeden Frame im Spiel, auch pausiert
        uintptr_t HudCallJmp = 0;     // jmp HudDraw
        uintptr_t HudCallCall = 0;    // call HudDraw
        uintptr_t GetPlayerPos = 0;   // GtaPos* __cdecl(int player), je nach Steuerungstyp Auto/Zug/Fußgänger
        uintptr_t PauseOn = 0, PauseOff = 0;         // "paused"-Anzeige
        uintptr_t SoundPause = 0, SoundResume = 0;
        uintptr_t PauseAll = 0, ResumeAll = 0;       // London: Anzeige, RunState und Ton in einer Funktion
        uintptr_t QuitLevel = 0;      // wie Enter in der Beenden-Abfrage des Spiels
        uintptr_t ArrowResolve = 0;   // GtaPos* __cdecl(ArrowTarget*), Typ 0 Auto, 1 Position, 3 Fußgänger, 4 Spieler
        // Telefone (aus MPHONE, 1.0.0.1: 0x4771B0): PhoneState(Objekt, Zustand) 1 = still, 2/3 = klingelt und blinkt;
        // PhoneQuiet(Objekt) beendet den Klingelton; PhoneRinging: byte, MPHONE hat seine Gruppe klingeln lassen
        uintptr_t PhoneState = 0, PhoneQuiet = 0, PhoneRinging = 0;
        // Befehl PED_ON (Sprungtabelle, Befehl 31): stellt die Figur des Objekts in <obj> der aktuellen Zeile auf
        // (ScriptLine = int Index der aktuellen Skriptzeile) und macht aus FUTUREPED den Typ 0x63 mit der Figur in +4
        uintptr_t PedOn = 0, ScriptLine = 0;
        // Kisten: eigene Tabelle des Spiels (CrateTable, 256 Einträge zu 0x1C Byte: x, y, z als GtaPos, +0x0C Objekt,
        // -1 = frei, +0x14 Typ, +0x18 Menge). CrateAdd(Typ, Menge, x, y, z) wie POWERUP_ON, CrateRemove(x, y) wie
        // POWERUP_OFF; das Skriptobjekt einer Kiste merkt sich keine Nummer
        uintptr_t CrateAdd = 0, CrateRemove = 0;
        // int16 je Skriptprozess: Auslöser, der ihn gestartet hat (-1 = keiner). Endet der Prozess, macht das Spiel diesen
        // Auslöser wieder scharf (1.0.0.1: 0x4748F0); Prozesse startet ein Auslöser in 0x472E61
        uintptr_t ProcTrigger = 0;
        // Meldung oben im Bild, wie beim Aufheben einer Waffe ("Pistol"): void __cdecl(const char* Text, int 0)
        uintptr_t ShowMessage = 0;
        // Fahrzeug mit Turm (Wasserwerfer, Panzer) zerstört: "mov r16,[edi+Turm] / push r32 / call ObjectDelete" ohne
        // Prüfung auf -1 (TurretDelete, 10 Byte); ObjectDelete(-1) liest über eine ungültige Typnummer und stürzt ab
        uintptr_t TurretDelete = 0, ObjectDeleteFn = 0;
        // byte je Spieler: Punkteziel des Levels erreicht, die Punktzahl steht dann rot im HUD. Setzt SCORE_CHECK
        // (1.0.0.1: 0x464CA0), steht direkt vor PlayerPedId
        uintptr_t TargetReached = 0;
        // DEAD_ARRESTED fragt die Lebensenergie eines Skriptobjekts ab (0 = tot, eine brennende Figur zählt als tot):
        // Stelle des Aufrufs und Funktion bzw. ihr Thunk
        uintptr_t DeadArrestedHealthCall = 0, ObjectHealth = 0;
        // Drive-by aus GTA London: Feuer im Fahrzeug (Paketbit 8, Bit 0x200000 gedrückt) ruft VehicleFire(feuer) auf
        // (1.0.0.1: 0x465730 aus 0x4654EC). London hat den Drive-by darin selbst: 1969 nur mit dem Cheat-Namen DRIVEBY
        // (Merker DriveByFlag, gesetzt in der Namensprüfung 0x43A6ED), 1961 mit dem Merker oder wenn das int32 an
        // DriveByCar im Fahrzeug gesetzt ist (-1 = gibt es nicht).
        // Classics hat die Routine in die Eingabe eingebaut: DriveByInline = "mov edi,ebx / mov byte [esp+10h],0" am Anfang
        // des Feuer-Zweigs (ebx = Eingabepaket). CarSize: int16 Lage der Fahrertür je Modell, längs und (+2) seitlich
        // (dort steht die Figur, aus der London schießt)
        uintptr_t VehicleFire = 0, VehicleFireCall = 0, DriveByFlag = 0, DriveByInline = 0;
        int       CarSize = 0x24, DriveByCar = -1;
        uintptr_t ArrowMainOn = 0, ArrowMain = 0;    // Missionspfeil (ARROW/ARROWCAR/ARROWPED)
        uintptr_t ArrowRedOn = 0, ArrowRed = 0;      // roter Pfeil (RED_ARROW)
        // Das HUD zeichnet die Pfeile einzeln über SpriteDraw(Sprite*): Missionspfeil, roter Pfeil und der Pfeil auf
        // der eigenen Figur, wenn über ihr eine Brücke oder ein Dach liegt. ArrowSprites = deren Sprites
        uintptr_t ArrowDraw = 0, ArrowDrawCalls[3] = {}, ArrowSprites[3] = {};
        // Fahndung je Spieler: int16 Punkte, int32 Stufe 0..4. Die Stufe folgt aus den Punkten; die Grenzen dafür
        // hängen von der Stadt ab: WantedCheck[k](Figur, Verfolgung) setzt sie neu und beendet bei 0 die Verfolgung.
        // k = 0 in den Abschnitten 1 und 2 der mission.ini, 1 in 102 und 103, sonst 2 (LevelNumber = Abschnitt).
        // Chases: 4 Sätze zu 44 Byte, Figur bei +8. ChaseUnits: 4 Trupps zu 58 Byte (+2 aktiv, +0x0A Verfolgung,
        // +0x0C Nummern der KI-Fahrer, +0x37 deren Zahl); KiGet(Nummer) = Datensatz, bei KiCar dessen Fahrzeug
        uintptr_t WantedPoints = 0, WantedLevel = 0, WantedCheck[3] = {}, LevelNumber = 0, Chases = 0, ChaseUnits = 0, KiGet = 0;
        int       KiCar = 0x3A;
        // Panzer: int16 Winkel des Turms gegenüber dem Wagen. Das Spiel dreht ihn nur beim Lenken mit gehaltener
        // Hupentaste, um 0x20 je Takt, und setzt daraus das Turm-Objekt (1.0.0.1: 0x497474)
        int       CarTurret = 0;

        uintptr_t RenderFrame = 0;    // zeichnet Welt und HUD
        uintptr_t RenderCall = 0;     // call RenderFrame in der Hauptschleife, nach der Simulation
        uintptr_t PedFire = 0;        // Fußgänger feuert, die Waffen lesen die Richtung aus Ped+0x99
        uintptr_t PedFireCall = 0;
        uintptr_t PedStruct = 0;      // Beginn der Fußgänger-Struktur
        uintptr_t PedAngle = 0;       // PedStruct + 0x99
        uintptr_t PedRemap = 0;       // PedStruct + 0x58, Farbvariante 0..63
        uintptr_t PedDrawRemap = 0;   // PedStruct + 0x93, dieselbe Farbvariante in den Zeichendaten
        uintptr_t PedSprite = 0;      // void __cdecl(Ped*): Sprite aus Ped+0x17 bestimmen (für das Zeichnen)
        uintptr_t BurnDamage = 0;     // cmp word [esi+52h],-1 / je / dec byte [esi+44h]: Brennschaden je Frame

        uintptr_t Camera = 0;         // CameraData je Spieler (Abstand wie die Spieler-Struktur)
        uintptr_t ViewRect = 0;       // void __cdecl(int player), Sichtbereich aus der Kamera
        uintptr_t ViewRectCall = 0;   // call ViewRect am Ende der Kameraführung
        // Classics: kein ViewRect, die Kameraführung rechnet den Sichtbereich selbst aus und holt direkt davor
        // die Kamera (call CameraGet) - dort hängen wir uns stattdessen ein
        uintptr_t CameraGet = 0, CameraGetCall = 0;
        // Kameraführung: "lea eax,[eax+eax*4] / shl eax,5 / cdq" berechnet, wie weit sich die Figur vom
        // Bildmittelpunkt entfernen darf, bevor die Kamera nachzieht (Abstand * 160 / Tempo)
        uintptr_t SteadyCamera[2] = {};

        uintptr_t ReadInput = 0;      // liefert das Eingabepaket des lokalen Spielers
        uintptr_t ReadInputCall = 0;  // call ReadInput in der Hauptschleife
        // Tastenzustände aus der Eingabe des Spiels (1.0.0.1: 0x436A99 ff.). Die Namen folgen der Wirkung im Paket:
        // Hupe/Pfiff setzt 0x20, nächste Waffe 0x10, vorherige Waffe 0x100 (Auswertung 0x465628 / 0x4656A0)
        uintptr_t InSteer = 0, InGas = 0, InBrake = 0, InJump = 0, InFire = 0, InHorn = 0, InWeaponNext = 0, InWeaponPrev = 0;
        uintptr_t KeyScancodes = 0;   // int je Steuerung (Scancode, +0x100 erweitert), 4 = Springen

        uintptr_t PlayerCharacter = 0;  // byte, im Hauptmenü gewähltes Portrait (0 Ulrika .. 7 Kivlov)
        uintptr_t CharacterColors = 0;  // byte [Charakter * 4 + Spieler]: Farbnummer wie in mission.ini
        uintptr_t ColorToRemap = 0;     // byte [Farbnummer]: Farbvariante 0..63

        uintptr_t ObjectCreate = 0;   // int16 __cdecl(x, y, z, Typ, Besitzer-ID, Besitzerart 1 Auto/2 Fußgänger)
        uintptr_t ObjectDelete = 0;   // void __cdecl(int16 handle), wie beim Ablauf eines Objekts
        uintptr_t Objects = 0;        // Objekt-Plätze
        uintptr_t ActiveObjects = 0;  // Liste, die das Entfernen durchsucht
        // Objektarten des Levels: Zeiger auf eine Tabelle mit je einem Zeiger auf object_info aus der Style-Datei
        // (Breite, Höhe, Tiefe als 16.16, ab +0x0C Sprite, Gewicht, aux, +0x12 Status, +0x13 Anzahl Bruchstücke);
        // die Anzahl der Arten steht 0x0C davor. Die Nummern der Arten sind in allen Städten dieselben.
        uintptr_t ObjInfo = 0;
        bool      London = false;     // London-Erweiterung: eigene Grafik für einige Objektarten

        uintptr_t LocalPlayer = 0;    // int
        uintptr_t NumPlayers = 0;     // int, 1 = Einzelspieler
        uintptr_t PlayerPedId = 0;    // int16 ID der Spielfigur, auch im Fahrzeug
        uintptr_t PlayerCtrl = 0;     // int Steuerungstyp
        uintptr_t PlayerObject = 0;   // Index des gesteuerten Objekts
        uintptr_t RunState = 0;       // 1 = läuft, 2 = pausiert

        uintptr_t MultHalve = 0;      // shr ax,1: Multiplikator halbieren (Strafe bei Verhaftung)
        uintptr_t NotEnglish = 0;     // Hauptmenü: "nicht Englisch" -> Frauen überspringen
        uintptr_t PickPrevCheck = 0, PickNextCheck = 0;

        uintptr_t ScriptDispatch = 0; // jmp [Befehl*4+ScriptJumps] im Interpreter
        uintptr_t ScriptJumps = 0;
        // Register an dieser Stelle (3 ebx, 6 esi, 7 edi / 1 ecx, 5 ebp): 1.0.0.1 ebx = Befehl, ecx = Zeile;
        // London edi, ebp; Classics esi, ebp
        uint8_t   ScriptCmdReg = 3, ScriptLineReg = 1;
        uintptr_t ScriptSurvive = 0;  // Befehl SURVIVE
        uintptr_t ScriptProc = 0, ScriptState = 0, ScriptActive = 0, ScriptObjSlot = 0, ScriptObjects = 0;
        uintptr_t ScriptLines = 0;     // 5000 Zeilen zu 22 Byte (ScriptLine), SURVIVE zählt darin herunter
        uintptr_t ScriptProcBlock = 0; // Tabellen je Prozess (aktuelle Zeile, Verkettung ...), 0x4A0 Byte
        uintptr_t Triggers = 0;        // 210 Einträge zu 29 Byte, +0 Zustand (1 an, 4 aus): ENABLE/DISABLE z.B. auf
                                       // Telefongruppen (1.0.0.1: 0x48AB30 / 0x48AB90)

        // Spielerwerte (Spieler 0, weitere im Abstand PlayerStride); PlayerArmor: int16 Zahl der Rüstungen (0..3)
        uintptr_t PlayerScore = 0, PlayerMultiplier = 0, PlayerJailCard = 0, PlayerLives = 0, PlayerAmmo = 0, PlayerArmor = 0;
        // Straftaten der Auswertung (Unfälle, Fahrerflucht, Autodiebstahl, Mord ...): zweimal 10 int16, seit der letzten
        // Verhaftung bzw. dem letzten Tod und für den ganzen Level; gezählt in 0x463BC0 (1.0.0.1)
        uintptr_t PlayerCrimes = 0;

        // Zeichenpuffer: das Spiel schreibt Welt und HUD direkt in den Speicher der aktiven MGL-Seite und legt
        // Zeiger und Zeilenlänge nach jedem Seitenwechsel hier ab (1.0.0.1: 0x42F890)
        uintptr_t DrawBits = 0, DrawPitch = 0, DrawBytes = 0, DrawWidth = 0, DrawHeight = 0;

        // HUD in ein eigenes Bild umleiten (nur wo nötig, 0 = geht nicht). Die Zeichenroutinen holen sich die Zeilen
        // aus einer Tabelle von Zeilenanfängen und kennen Bildmaße und Bildzeiger noch einmal für sich:
        // DrawSetRows(bits, pitch, height) füllt die Tabelle, DrawSetTarget(width, height, bits) setzt das Übrige.
        // Wo etwas hingehört, rechnet das HUD aus dem Sichtfenster des Spielers, das das Spiel je Bild aus dessen
        // Kamera hierher kopiert: Breite, Höhe, Bildmitte und der Maßstab, mit dem Weltpunkte ins Bild fallen.
        uintptr_t DrawSetRows = 0, DrawSetTarget = 0;
        uintptr_t ViewWidth = 0, ViewHeight = 0, ViewCenterX = 0, ViewCenterY = 0, ViewZoom = 0;

        // Treffer. Kugel trifft Figur (edi = Figur, esi = Geschoss): das Spiel prüft "stirbt schon?" (Animation >= 0x89)
        // und lässt sie sonst tot umfallen, ohne die Lebensenergie anzufassen; BulletHitSkip ist das Ziel dieses jge.
        // Faustschlag: das Opfer bekommt Animation 0xAF (zweite Stelle: Gegenschlag, der Angreifer fällt).
        // Passant greift sein Ziel (Figur +0x7C) an: es bekommt Animation 0x2B.
        uintptr_t BulletHit = 0, BulletHitSkip = 0;
        bool      BulletHitMovEcx = false;  // London: die Prüfung beginnt mit "mov ecx,89h"
        uintptr_t PunchHit[2] = {};
        uint8_t   PunchReg[2] = {};         // Register mit dem Opfer: 5 ebp, 6 esi, 7 edi
        uintptr_t NpcHit = 0;
        uint8_t   NpcHitReg = 0;            // Register mit dem Angreifer
        int       NpcHitLen = 10;           // Länge dieses Befehls (Classics adressiert ohne Indexregister: 9)

        // Fortschritt, wie ihn die Pausenanzeige des Spiels abwechselnd einblendet (1.0.0.1: 0x473470 ff.): Zielpunktzahl,
        // Zahl der Missionen und Geheimnisse sowie je ein Zähler aus dem Missionsskript (Platz in ScriptObjects, -1 =
        // keiner), der vom Startwert (+8) herunterzählt (+4)
        uintptr_t TargetScore = 0, MissionsTotal = 0, MissionsCounter = 0, SecretsTotal = 0, SecretsCounter = 0;
        uintptr_t CarDamage = 0;      // byte je Fahrzeug: Schaden 0..100 (bei 100 explodiert es)
        int       CarStride = 664;
        // Fahrzeug eines Skriptobjekts (PARKED legt es an und trägt seine Nummer ins Objekt ein): CarScriptLine int16
        // Zeile der mission.ini, -1 = keine. Daran erkennt CARTRIGGER sein Fahrzeug (1.0.0.1: 0x490D39); räumt das
        // Spiel das Fahrzeug weg, setzt es den Verweis im Objekt dieser Zeile auf -1 (0x48CA3B -> 0x473520).
        // CarScriptFlag: byte, das PARKED auf 0 setzt
        int       CarScriptLine = 0, CarScriptFlag = 0;
        // Fahrzeuge und darin die Fahrphysik (1.0.0.1: 0x46A940): float Richtung der Vorderräder im Bogenmaß, dahinter
        // Ort x, y (+4, +8), Kurs der Karosserie (+0x0C) und Geschwindigkeit x, y (+0x10, +0x14); CarPos = Ort als
        // GtaPos. Die Physik richtet den Wagen der Spielfigur auf Fahrbahn selbst gerade: Straighten = das "jle" hinter
        // "cmp word [Auto+Tempo],6", das diesen Teil überspringt. BlockTypes = Art jedes Blocks der Karte
        // (Index z*65536 + y*256 + x, Bits 4..6: 2 Fahrbahn, 3 Gehweg)
        uintptr_t Cars = 0, Straighten = 0, BlockTypes = 0;
        int       CarWheel = 0x180, CarPos = 0x23C;
        // Zeiger auf die geladene Karte: Spalten und gleich dahinter die Blockarten (wie in der .cmp, 8 Byte je Art)
        uintptr_t MapColumns = 0, MapBlocks = 0;
        // Der Kartenlader holt einen Speicher für die Offsets der Spalten (256 x 256 uint32 relativ zu MapColumns,
        // Zeiger in MapBase), die Spalten, die Blockarten und zwei Puffer (0x4000 Byte): MapAllocAdd = disp32 von
        // "lea reg,[a+b+44000h]". Die Lesegröße rechnet er daraus zurück: MapReadAdd = imm32 von "sub reg,4000h"
        // (1.0.0.1) bzw. "add reg,-4000h" (Classics)
        uintptr_t MapAllocAdd = 0, MapReadAdd = 0, MapBase = 0;
        uintptr_t CarCreate = 0;      // int16 __cdecl(x, y, z Block des Bodens, Modell, Winkel 0..1023, 0), wie PARKED
        int       CarModel = 0x22;    // int16 Modell im Fahrzeug
        // Je Fahrzeug und Bild: CarUpdate(Fahrzeug*) = Fahrphysik, Bewegung, Wände (Aufruf an CarUpdateCall).
        // CarPhysX: float-Ort der Physik, 0.0 = beim nächsten Mal aus CarPos neu holen; CarAngle: int16 Winkel, aus
        // dem sie dann ihre Richtung nimmt (sonst nur bei Ereignissen nachgeführt); CarHeading: float Richtung der
        // Physik = -Winkel * 2π/1024; CarStop: Bewegungsfelder (float), die das Spiel beim Anhalten nullt.
        // CarPlaced(Fahrzeug*): übernimmt Ort und CarAngle in die Physik, wie nach dem Erzeugen; CarBounds(Fahrzeug*)
        // rechnet daraus den Umriss für Zusammenstöße neu, CarBoundsCommit(Fahrzeug*) übernimmt ihn als gültig
        uintptr_t CarUpdate = 0, CarUpdateCall = 0, CarPlaced = 0, CarBounds = 0, CarBoundsCommit = 0;
        int       CarPhysX = 0x184, CarAngle = 0x252, CarHeading = 0x18C, CarDrawAngle = 0x90;
        // CarUsed: int16, -1 = Platz frei (Erzeugen 0x494950); CarInfo: Zeiger auf die car_info des Modells, darin
        // InfoThrust: float Schub, mit dem die Fahrphysik Gas gibt (0x494E3C)
        int       CarUsed = 8, CarInfo = 0x294, InfoThrust = 0x80;
        int       CarId = 0;          // int16 eigene Nummer des Fahrzeugs (London 1961: alles 4 Byte weiter hinten)
        // Gezeichnet wird, was im Raster (128 x 128 Zellen zu 2 x 2 Blöcken) in einer sichtbaren Zelle steht.
        // GridRemove(Besitzer, Positionssatz) trägt aus, GridAdd(Art, Nummer, Besitzer, Positionssatz, x, y) ein;
        // die eingetragene Stelle steht im Positionssatz bei +0x1E/+0x22. Fahrzeuge: Art 6, Positionssatz = CarPos
        uintptr_t GridRemove = 0, GridAdd = 0;
        uint16_t  CarStop[10] = {};
        uintptr_t GroundZ = 0;        // int32 __cdecl(x, y, z als GtaPos): Boden unter dem Punkt (sucht ab Ebene z abwärts)
        uintptr_t Explode = 0;        // __cdecl(x, y, z, Auslöser): Explosion erzeugen, alle Explosionen laufen hier durch
        uintptr_t ExplodeThunk = 0;   // London: jmp Explode
        uint8_t   ExplodeProlog[8] = { 0x83, 0xEC, 0x04, 0x33, 0xC9 };   // ohne Thunk: erste ganze Befehle der Funktion
        int       ExplodeLen = 5;     // (1.0.0.1: sub esp,4 / xor ecx,ecx), werden in ein Sprungstück ausgelagert

        // Straßenbahn: Gleise auf Fahrbahn (nur San Andreas) legt das Spiel als Zugart 2 mit einem Wagen an, überspringt
        // sie aber beim Anlegen und in jedem Bild mit je einem "je" (6 Byte, TramSkipInit / TramSkipUpdate). Die Gleis-
        // und Zuglogik fragt Blöcke über BlockQuery(x, y, z) ab (typeMap | typeMapExt << 16), Aufruf an BlockQueryCall.
        uintptr_t TramSkipInit = 0, TramSkipUpdate = 0, BlockQuery = 0, BlockQueryCall = 0;
        // Byte 0x0C ("an Station angekommen"): Folgezustand, wenn die Bahn vor einem Hindernis bremst
        uintptr_t TramObstacleNext = 0;
        // Bremsen vor einem Hindernis: TramBrakeLen Byte ohne relative Operanden (Zustand, Folgezustand, Ende der
        // Objektliste); TramBrakeReg = Register mit dem Abstand des Bahn-Datensatzes (Datensätze je TramStride Byte),
        // eax = Eintrag der Objektliste (Byte 0: Art, 1 = Fahrzeug)
        uintptr_t TramBrake = 0;
        int       TramBrakeLen = 0, TramStride = 0;
        uint8_t   TramBrakeReg = 0;
        // Berührt ein Wagen ein Fahrzeug, halbiert das Spiel sein Tempo (Datensatz +4): "shr al,1 / mov [reg+..],al"
        // (8 Byte) an TramContact, TramContactReg = Register mit dem Abstand des Datensatzes ab TramRecords
        uintptr_t TramRecords = 0, TramContact = 0;
        // Kisten (Waffen, Rüstung, ...): CrateCreate(Typ, Menge, x, y, z) stellt eine auf, die ersten CrateCreateLen
        // Byte ohne relative Operanden. Beim Aufheben verteilt CratePickup nach Typ ("lea reg,[Typ-1] ... cmp reg,0Eh",
        // CratePickupLen Byte ohne relative Operanden, danach ja rel32); Typ, Menge und Spieler stehen in Registern,
        // CratePickupDone = Ende ohne Wirkung
        uintptr_t CrateCreate = 0, CratePickup = 0, CratePickupDone = 0;
        int       CrateCreateLen = 0, CratePickupLen = 0;
        uint8_t   CratePickupType = 0, CratePickupAmount = 0, CratePickupPlayer = 0;
        uintptr_t PlayerWeapon = 0;   // int32 aktuelle Waffe (Munition je Waffe w bei PlayerAmmo + w - 1)
        // Zerstörte Kiste öffnen: Sprungtabelle nach Typ, Eintrag CrateOpenSlot für Typ 5 zeigt auf "kein Inhalt".
        // Inhalt = Objekt (Pistole 0x4E .. Flammenwerfer 0x51, gestrichene Brandbombe 0x52: roter Kanister).
        // 1.0.0.1: die Fälle legen "push 0 / push Objekt" ab und springen nach CrateOpenJoin. Classics: jeder Fall
        // ruft CrateOpenCreate(x, y, z, Objekt, 0) selbst (esi = Abstand in der Kistentabelle CrateTable, ebx = 0),
        // merkt den Griff und springt nach CrateOpenDone
        uintptr_t CrateOpenSlot = 0, CrateOpenJoin = 0, CrateOpenCreate = 0, CrateOpenDone = 0, CrateTable = 0;
        // Den Kanister hat das Spiel überall aus dem Aufheben genommen, wo es nach Objektart über eine Bytetabelle
        // verteilt: Figur trifft Objekt, Fahrzeug trifft Objekt, und die beiden Tabellen, nach denen es entscheidet,
        // ob ein Fahrzeug ein Objekt überhaupt berührt. CanPickup = Byte für 0x52, die Waffen 0x4E..0x51 stehen in
        // jeder Tabelle direkt davor und haben den Wert, den der Kanister bekommt
        uintptr_t CanPickup[4] = {};
        // Waffensymbol im HUD: HudWeaponCall ruft HudWeaponGet(Spieler) (0 = Faust, kein Symbol), HudSwitch verteilt
        // nach Waffe ("lea eax,[ebp-1] / cmp eax,3 / ja", HudSwitchLen Byte, danach jmp [Tabelle]). Jeder Fall setzt
        // den Symbolindex (Waffe - 1, in ebx oder [esp+HudIndexStack]) und den Abstand der Munitionsziffern von der
        // rechten unteren Ecke (edi, esi; Vielfache des Bytes HudScale) und springt nach HudJoin. Dort holt
        // HudAmmoCall die Munition über HudAmmoGet(Spieler, Waffe). Danach rückt das Spiel Rüstung usw. nach unten
        uintptr_t HudWeaponCall = 0, HudWeaponGet = 0, HudSwitch = 0, HudJoin = 0, HudScale = 0, HudAmmoCall = 0, HudAmmoGet = 0;
        int       HudSwitchLen = 0, HudIndexStack = -1;
        uint8_t   TramContactReg = 0;

        uintptr_t TextReady = 0;      // int: FXT-Texte entschlüsselt
        uintptr_t TextBuffer = 0;     // char*: "[Schlüssel]Text\0..." bis "[]"
        // const char* __cdecl GetText(Schlüssel): bricht mit "text identifier not found" ab, wenn er fehlt.
        // Die ersten GetTextLen Byte (ohne relative Operanden) enden mit "mov eax,[TextReady]"
        uintptr_t GetText = 0;
        int       GetTextLen = 0;
        uintptr_t MglPrimary = 0;     // IDirectDrawSurface* (Primary von MGL)
        uintptr_t MglPageCount = 0;   // Anzahl Seiten der Flip-Kette
        uintptr_t IatGetProcAddress = 0, IatPeekMessageA = 0;
        uintptr_t LoadGetProcAddress[1] = {};   // "mov reg,[IAT]", holt DirectDrawCreate
        uintptr_t DDCreateCall = 0, DDCreateCell = 0;   // "call [Zelle]": MGL ruft DirectDrawCreate (nur wo nötig)
        uintptr_t LoadPeekMessageA[3] = {};     // "mov reg,[IAT]" in den Nachrichtenschleifen

        Layout lay;                   // Aufbau der Strukturen in dieser Version

        struct Sig { uintptr_t at; uint8_t bytes[10]; size_t len; };
        Sig sigs[16] = {};            // Stichproben zur Erkennung
    };

    // GTA.exe 1.0.0.1 (Windows-Version vom 10.10.1997, z.B. Ready2Play; GTA_Intro.exe ist bis auf das Intro gleich)
    static Addresses AddressesR2P()
    {
        Addresses a;
        a.name = "GTA.exe 1.0.0.1";
        a.timestamp = 0x343DFF8B;
        a.HudDraw = 0x46DBB0; a.HudCallJmp = 0x42F002; a.HudCallCall = 0x42F02B;
        a.GetPlayerPos = 0x463FF0;
        a.PauseOn = 0x46B9C0; a.PauseOff = 0x46B9E0; a.SoundPause = 0x4583B0; a.SoundResume = 0x4583E0;
        a.QuitLevel = 0x42EB60;   // wie Enter in der Beenden-Abfrage (0x46D701)
        a.ArrowResolve = 0x470A90;
        a.PhoneState = 0x48EC10; a.PhoneQuiet = 0x48F0F0; a.PhoneRinging = 0x738184;
        a.PedOn = 0x4799C0; a.ScriptLine = 0x6DB400;
        a.CrateTable = 0x4CB8D8; a.CrateAdd = 0x40BD60; a.CrateRemove = 0x40BFD0;   // POWERUP_ON 0x47DEB0, _OFF 0x484B16
        a.ProcTrigger = 0x736C80;
        a.ShowMessage = 0x46BFC0;                                  // Kiste aufheben 0x40C1D2
        a.TurretDelete = 0x42E835; a.ObjectDeleteFn = 0x41D380;    // in der Fahrzeugwaffe 0x42D9A0
        a.TargetReached = 0x6575C9;
        a.DeadArrestedHealthCall = 0x487736; a.ObjectHealth = 0x474F20;   // DEAD_ARRESTED 0x487629
        a.VehicleFire = 0x465730; a.VehicleFireCall = 0x4654EC;
        a.ArrowMainOn = 0x677F0C; a.ArrowMain = 0x678418; a.ArrowRedOn = 0x678400; a.ArrowRed = 0x678DD8;
        a.ArrowDraw = 0x435320; a.ArrowDrawCalls[0] = 0x46DD21; a.ArrowDrawCalls[1] = 0x46DD40; a.ArrowDrawCalls[2] = 0x46DD5F;
        a.ArrowSprites[0] = 0x678448; a.ArrowSprites[1] = 0x678330; a.ArrowSprites[2] = 0x678398;   // gestellt in 0x4706AC
        a.WantedPoints = 0x657712; a.WantedLevel = 0x657714; a.LevelNumber = 0x5FF7D0;              // 0x462280, 0x462360
        a.WantedCheck[0] = 0x4237D0; a.WantedCheck[1] = 0x423900; a.WantedCheck[2] = 0x423A30;      // Verteiler 0x424483
        a.Chases = 0x57F980; a.ChaseUnits = 0x4CD4D8; a.KiGet = 0x4121A0;                           // 0x40C740
        a.CarTurret = 0xEB;
        a.RenderFrame = 0x42EFE0; a.RenderCall = 0x45D057;
        a.PedFire = 0x4470B0; a.PedFireCall = 0x451AA5;
        a.PedStruct = 0x600C48; a.PedAngle = 0x600CE1; a.PedRemap = 0x600CA0; a.PedDrawRemap = 0x600CDB;
        a.PedSprite = 0x442790; a.BurnDamage = 0x451AF7;
        // Kameraführung 0x42B910 (je Spiel-Frame nach der Simulation): glättet in 0x65760D + Spieler * 417,
        // schreibt den Bildmittelpunkt in die Kamera und berechnet daraus in ViewRect den Sichtbereich für die
        // Spiellogik (0x6575CC). Zeichnen und Ton lesen danach die Kamera (0x42B780/0x42B7E0).
        a.Camera = 0x6575E0; a.ViewRect = 0x42BB40; a.ViewRectCall = 0x42BB0B;
        a.SteadyCamera[0] = 0x42B9F2; a.SteadyCamera[1] = 0x42C761;
        a.ReadInput = 0x4365E0; a.ReadInputCall = 0x45CFD3;
        a.InSteer = 0x600A80; a.InGas = 0x6008FC; a.InBrake = 0x600A18; a.InJump = 0x600900;
        a.InFire = 0x6008F8; a.InHorn = 0x600A1C; a.InWeaponNext = 0x600A48; a.InWeaponPrev = 0x600A84;
        a.KeyScancodes = 0x600A50;
        a.PlayerCharacter = 0x657764; a.CharacterColors = 0x4C1668; a.ColorToRemap = 0x4C0110;
        // Flammen an Figuren: 0x41CB30/0x404FD0 erzeugen mit ObjectCreate ein o_lfire an der Figur und merken
        // das Handle in Ped+0x52; solange es gesetzt ist, zieht 0x451AFE jeden Frame 1 Lebenspunkt ab.
        // Endet das Objekt, löst 0x41D200 es von der Figur (Ped+0x52 = -1).
        a.ObjectCreate = 0x41BAA0; a.ObjectDelete = 0x41D380; a.Objects = 0x50F5F8; a.ActiveObjects = 0x57E750;
        a.ObjInfo = 0x4C9E8C;         // gefüllt in 0x404020
        a.LocalPlayer = 0x657C50; a.NumPlayers = 0x657C4C; a.PlayerPedId = 0x6575CA;
        a.PlayerCtrl = 0x657695; a.PlayerObject = 0x657699; a.RunState = 0x5F3A90;
        a.MultHalve = 0x464649;   // in der Strafe bei Verhaftung (0x464570)
        // Außer in der englischen Sprachversion überspringt die Charakterauswahl die Frauen (0 Ulrika, 2 Katie,
        // 3 Mikki, 4 Divine); 0x4201B0 liefert "nicht Englisch"
        a.NotEnglish = 0x4201B0; a.PickPrevCheck = 0x40991E; a.PickNextCheck = 0x409976;
        // Missionsskript (mission.ini): 0x482250 führt eine Zeile des laufenden Prozesses aus
        a.ScriptDispatch = 0x4822EA; a.ScriptJumps = 0x487FDC; a.ScriptSurvive = 0x476120;
        a.ScriptProc = 0x736A08; a.ScriptState = 0x6DB660; a.ScriptActive = 0x6FB768;
        a.ScriptObjSlot = 0x6DB768; a.ScriptObjects = 0x6796F8;
        a.ScriptLines = 0x6FBC08; a.ScriptProcBlock = 0x6FB768; a.Triggers = 0x7386A0;
        a.PlayerScore = 0x6576B8; a.PlayerMultiplier = 0x6576BC; a.PlayerJailCard = 0x6576BE; a.PlayerCrimes = 0x6576BF;
        a.PlayerLives = 0x65774C; a.PlayerAmmo = 0x657718; a.PlayerArmor = 0x657758;   // Rüstung weniger 0x464B90
        a.DrawBits = 0x737034; a.DrawPitch = 0x5F3AB4; a.DrawBytes = 0x5F3AB8; a.DrawWidth = 0x5F5560; a.DrawHeight = 0x5F5564;
        a.BulletHit = 0x425065; a.BulletHitSkip = 0x425108;
        a.PunchHit[0] = 0x44ED70; a.PunchReg[0] = 5; a.PunchHit[1] = 0x44EE01; a.PunchReg[1] = 7;
        a.NpcHit = 0x44C0B1; a.NpcHitReg = 7;
        a.TargetScore = 0x736A20; a.MissionsTotal = 0x736A10; a.MissionsCounter = 0x6FB930;
        a.SecretsTotal = 0x6FB934; a.SecretsCounter = 0x7169C0;
        a.CarDamage = 0x73B077;   // 0x497220
        a.Cars = 0x73AF80; a.Straighten = 0x46AE99; a.BlockTypes = 0x590798;
        a.MapColumns = 0x5F395C; a.MapBlocks = 0x5F18E4;
        a.MapAllocAdd = 0x42824C; a.MapReadAdd = 0x4282B1; a.MapBase = 0x5F2904;   // Lader 0x428249 / 0x4282AF
        a.CarCreate = 0x48B760;                                    // Missionsobjekt PARKED 0x480D26
        a.CarScriptLine = 0x12B; a.CarScriptFlag = 0x130;          // dort gleich dahinter
        a.GroundZ = 0x448460;                                      // Fahrzeug bewegen 0x410220
        a.CarUpdate = 0x497690; a.CarUpdateCall = 0x4983C2;        // Physik 0x46A940, angehalten in 0x4978FE
        a.CarPlaced = 0x492960;                                    // aus dem Erzeugen 0x494950
        a.CarBounds = 0x4928A0; a.CarBoundsCommit = 0x492740;      // Zusammenstöße 0x43A069, Bewegung 0x497AF6
        a.GridRemove = 0x40FD40; a.GridAdd = 0x40FB20;             // Fahrzeug bewegen 0x4105E9
        { const uint16_t stop[10] = { 0x190, 0x194, 0x198, 0x1B4, 0x1B8, 0x1BC, 0x1C0, 0x1C4, 0x1C8, 0x17C };
          memcpy(a.CarStop, stop, sizeof(stop)); }
        a.TramSkipInit = 0x45E173; a.TramSkipUpdate = 0x45EDCD;   // Züge anlegen 0x45E0A0, jedes Bild 0x45ED80
        a.BlockQuery = 0x428A20; a.BlockQueryCall = 0x437137;      // in der Abfrage 0x4370C0 (Gleis-Suchlauf 0x432A00)
        a.TramObstacleNext = 0x4611E6;                             // mov ecx,0Ch in 0x461100
        a.TramBrake = 0x4611F9; a.TramBrakeLen = 16; a.TramBrakeReg = 3; a.TramStride = 1407;   // ebx
        a.TramRecords = 0x655450; a.TramContact = 0x46070C; a.TramContactReg = 7;               // edi, in 0x460630
        a.CrateCreate = 0x40BD60; a.CrateCreateLen = 6;            // push ebx / mov edx,-1; Tabelle 0x4CB8D8
        a.CratePickup = 0x40C19B; a.CratePickupLen = 6; a.CratePickupDone = 0x40C458;   // in 0x40C0B0
        a.CratePickupType = 5; a.CratePickupAmount = 7; a.CratePickupPlayer = 6;   // ebp, edi, esi
        a.PlayerWeapon = 0x65771E;                                 // Waffenwechsel 0x462440 / 0x4623E0
        a.CrateOpenSlot = 0x40BF9C; a.CrateOpenJoin = 0x40BEF4;   // Kiste öffnen 0x40BE30, Tabelle 0x40BF8C
        // Figur trifft Objekt 0x44D380 (Tabelle 0x44D758, Art - 6), Fahrzeug trifft Objekt 0x4399C9 (0x439FC4),
        // berühren sich zwei Dinge? 0x439180 (0x4392CC, Art - 1, und 0x439380)
        a.CanPickup[0] = 0x44D7A4; a.CanPickup[1] = 0x43A016; a.CanPickup[2] = 0x43931D; a.CanPickup[3] = 0x4393D2;
        a.HudWeaponCall = 0x46EBAF; a.HudWeaponGet = 0x4624B0; a.HudSwitch = 0x46EBDE; a.HudSwitchLen = 8;   // HUD 0x46EB80
        a.HudJoin = 0x46EC64; a.HudScale = 0x4C17D0; a.HudAmmoCall = 0x46EC6B; a.HudAmmoGet = 0x4624D0;   // Index in ebx
        a.Explode = 0x404100;
        a.TextReady = 0x57EC60; a.TextBuffer = 0x57EC8C;   // aus GetText 0x4200D0
        a.GetText = 0x4200D0; a.GetTextLen = 8;            // sub esp,4 / mov eax,[TextReady]
        a.MglPrimary = 0x4C2FEC; a.MglPageCount = 0x4C2FE8;
        a.IatGetProcAddress = 0x787474; a.IatPeekMessageA = 0x78754C;
        a.LoadGetProcAddress[0] = 0x49AFC3;
        a.LoadPeekMessageA[0] = 0x43082C; a.LoadPeekMessageA[1] = 0x49A2DC; a.LoadPeekMessageA[2] = 0x49C54B;
        const Addresses::Sig sigs[] = {
            { 0x46DBB0, { 0x53, 0xA1, 0x74, 0x50, 0x65, 0x00 }, 6 },                         // HudDraw
            { 0x463FF0, { 0x8B, 0x44, 0x24, 0x04, 0x56, 0x33, 0xF6, 0x8D, 0x0C, 0x40 }, 10 }, // GetPlayerPos
            { 0x46B9C0, { 0xC6, 0x05, 0x8C, 0x83, 0x67, 0x00, 0x01 }, 7 },                   // PauseOn
            { 0x46B9E0, { 0xC6, 0x05, 0x8C, 0x83, 0x67, 0x00, 0x00, 0xC3 }, 8 },             // PauseOff
            { 0x4583B0, { 0xA0, 0x38, 0x02, 0x4C, 0x00, 0x84, 0xC0 }, 7 },                   // SoundPause
            { 0x4583E0, { 0xA0, 0x38, 0x02, 0x4C, 0x00, 0x84, 0xC0 }, 7 },                   // SoundResume
            { 0x42F30A, { 0xA1, 0x4C, 0x7C, 0x65, 0x00, 0x83, 0xF8, 0x01 }, 8 },             // F6-Handler: NumPlayers
            { 0x42F318, { 0xA1, 0x90, 0x3A, 0x5F, 0x00, 0x83, 0xF8, 0x01 }, 8 },             // F6-Handler: RunState
            { 0x46DBF0, { 0xA1, 0x50, 0x7C, 0x65, 0x00, 0x50, 0xE8 }, 7 },                   // Debug-Anzeige: LocalPlayer
            { 0x42EB60, { 0xC7, 0x05, 0x7C, 0x3A, 0x5F, 0x00, 0x02, 0x00, 0x00, 0x00 }, 10 }, // QuitLevel
            { 0x470A90, { 0x8B, 0x4C, 0x24, 0x04, 0x56, 0x57, 0x8B, 0x01, 0x83, 0xF8 }, 10 }, // ArrowResolve
            { 0x436AC0, { 0xA0, 0x88, 0x0A, 0x60, 0x00 }, 5 },                               // Steuerung 6 (Ein-/Aussteigen)
            { 0x436A99, { 0xA0, 0xF8, 0x08, 0x60, 0x00 }, 5 },                               // Steuerung 5 (Feuern) liest InFire
            { 0x452B9E, { 0x0F, 0xBF, 0x85, 0xE1, 0x0C, 0x60, 0x00 }, 7 },                   // Fußgänger-Bewegung liest PedAngle
        };
        std::copy(std::begin(sigs), std::end(sigs), a.sigs);
        return a;
    }

    // GTA_London.exe (London 1969, Build vom 12.03.1999). Inkrementell gelinkt: Aufrufe laufen über Sprung-Thunks
    // (jmp Funktion) am Anfang des Codes, dort lassen sich alle Aufrufer einer Funktion auf einmal umbiegen.
    // Spielerdaten liegen gegenüber 1.0.0.1 um 0x1B5960 verschoben, HUD-Daten um 0x1CFDE8.
    static Addresses AddressesLondon69()
    {
        Addresses a;
        a.name = "GTA_London.exe (London 1969)";
        a.London = true;
        a.timestamp = 0x36E95F23;
        a.HudDraw = 0x4AE290; a.HudCallJmp = 0x40262B; // einziger Weg zum HUD: Thunk, angesprungen aus 0x4424E3
        a.GetPlayerPos = 0x4828F0;
        a.PauseAll = 0x441EB0; a.ResumeAll = 0x441EE0;  // 0x441EB0: PauseOn, RunState = 2, Ton anhalten
        a.QuitLevel = 0x441F70;
        a.ArrowResolve = 0x4B0E30;
        a.PhoneState = 0x40271B; a.PhoneQuiet = 0x4025EF; a.PhoneRinging = 0x832A9C;   // MPHONE 0x457610
        a.PedOn = 0x4033D2; a.ScriptLine = 0x6DB3F8;                                   // PED_ON 0x4598A0
        a.CrateTable = 0x80D730; a.CrateAdd = 0x4021AD; a.CrateRemove = 0x401F14;      // POWERUP_ON 0x45C7C0, _OFF 0x45C890
        a.ProcTrigger = 0x736C78;                                                      // Prozess starten 0x451FA3
        a.TargetReached = 0x80CF29;                                                    // SCORE_CHECK -> 0x483620
        a.DeadArrestedHealthCall = 0x461288; a.ObjectHealth = 0x402FC2;                // DEAD_ARRESTED 0x461250
        a.DriveByFlag = 0x57003C; a.VehicleFire = 0x484580; a.VehicleFireCall = 0x484126;
        a.CarUpdate = 0x4022BB; a.CarUpdateCall = 0x412528;                            // wie 1.0.0.1: 0x4983C2
        a.ArrowMainOn = 0x847CF4; a.ArrowMain = 0x848200; a.ArrowRedOn = 0x8481E8; a.ArrowRed = 0x848BC0;
        a.ArrowDraw = 0x40213F; a.ArrowDrawCalls[0] = 0x4AEADF; a.ArrowDrawCalls[1] = 0x4AEB1E; a.ArrowDrawCalls[2] = 0x4AEBBE;
        a.ArrowSprites[0] = 0x848230; a.ArrowSprites[1] = 0x848118; a.ArrowSprites[2] = 0x848180;
        a.WantedPoints = 0x80D072; a.WantedLevel = 0x80D074; a.LevelNumber = 0x75CAB0;
        a.WantedCheck[0] = 0x41D600; a.WantedCheck[1] = 0x41D760; a.WantedCheck[2] = 0x41D8C0;      // Verteiler 0x41E144
        a.Chases = 0x5600C0; a.ChaseUnits = 0x55E9D0; a.KiGet = 0x40196A;                           // 0x4153F0
        a.CarTurret = 0xEB;                                                                         // 0x4114C6
        // Hauptschleife 0x41F390: Eingabe (0x444AC0) und Zeichnen (0x442480) laufen über Thunks
        a.ReadInput = 0x401C12; a.ReadInputCall = 0x41F3A1;
        a.RenderFrame = 0x401B90; a.RenderCall = 0x41F425;
        // Tastenzustände aus dem Druck-Handler 0x444DC0 (gleiche Reihenfolge und Paketbits wie 1.0.0.1)
        a.InSteer = 0x572F50; a.InGas = 0x572DCC; a.InBrake = 0x572EE8; a.InJump = 0x572DD0;
        a.InFire = 0x572DC8; a.InHorn = 0x572EEC; a.InWeaponNext = 0x572F18; a.InWeaponPrev = 0x572F54;
        a.KeyScancodes = 0x572F20;
        // Fußgänger wie in 1.0.0.1 (235 Byte), Position über 0x47E2B0
        a.PedStruct = 0x7E2370; a.PedAngle = 0x7E2409; a.PedRemap = 0x7E23C8; a.PedDrawRemap = 0x7E2403;
        a.PlayerPedId = 0x80CF2A; a.PlayerCharacter = 0x80D0C4;
        // Kameraführung endet wie in 1.0.0.1 mit ViewRect(player); Sichtbereich dort als (h + 0x180) * 160 / zoom
        a.Camera = 0x80CF40; a.ViewRect = 0x450BC0; a.ViewRectCall = 0x450B87;
        a.SteadyCamera[0] = 0x451581;
        // Objekte wie in 1.0.0.1 (130 Byte); Anzünden in 0x465FEF, Sprite der Figuren in 0x467FE0
        a.ObjectCreate = 0x40222F; a.ObjectDelete = 0x401924; a.Objects = 0x75CDC0; a.ActiveObjects = 0x7CBF18;
        a.ObjInfo = 0x7E22B8;         // 0x467910
        a.PedSprite = 0x467FE0;
        a.BurnDamage = 0x47A760;  // Brennschaden: cmp [esi+52h],-1 / je / Lebensenergie - 1 (anders geschrieben)
        a.PedFire = 0x402AEF; a.PedFireCall = 0x47A71D;
        a.MultHalve = 0x48307E;   // eigene Funktion 0x483070 halbiert den Multiplikator (0x80D01C)
        a.NotEnglish = 0x40286F; a.PickPrevCheck = 0x439D19; a.PickNextCheck = 0x439D69;
        // Missionsskript: Daten gegenüber 1.0.0.1 um 8 Byte verschoben, gleiche Befehls- und Objektnummern
        a.ScriptDispatch = 0x45F639; a.ScriptJumps = 0x461490; a.ScriptCmdReg = 7; a.ScriptLineReg = 5; a.ScriptSurvive = 0x456B00;
        a.ScriptProc = 0x736A00; a.ScriptState = 0x6DB658; a.ScriptActive = 0x6FB760;
        a.ScriptObjSlot = 0x6DB760; a.ScriptObjects = 0x6796F0;
        a.ScriptLines = 0x6FBC00; a.ScriptProcBlock = 0x6FB760; a.Triggers = 0x832FB8;   // 0x49B160
        a.PlayerScore = 0x80D018; a.PlayerMultiplier = 0x80D01C; a.PlayerJailCard = 0x80D01E; a.PlayerCrimes = 0x80D01F;
        a.PlayerLives = 0x80D0AC; a.PlayerAmmo = 0x80D078; a.PlayerArmor = 0x80D0B8;   // Rüstung weniger 0x4833F0
        a.LocalPlayer = 0x80D5B0; a.NumPlayers = 0x80D5AC;
        a.PlayerCtrl = 0x80CFF5; a.PlayerObject = 0x80CFF9; a.RunState = 0x572ACC;
        a.DrawBits = 0x570BC4; a.DrawPitch = 0x5605F4; a.DrawBytes = 0x5605F8; a.DrawWidth = 0x5620A0; a.DrawHeight = 0x5620A4; // 0x41F730
        a.BulletHit = 0x4B3271; a.BulletHitSkip = 0x4B3318; a.BulletHitMovEcx = true;
        a.PunchHit[0] = 0x4772ED; a.PunchReg[0] = 7; a.PunchHit[1] = 0x477353; a.PunchReg[1] = 6;
        a.NpcHit = 0x473AD9; a.NpcHitReg = 6;
        a.TargetScore = 0x736A18; a.MissionsTotal = 0x736A08; a.MissionsCounter = 0x6FB928;   // 0x452A70 ff.
        a.SecretsTotal = 0x6FB92C; a.SecretsCounter = 0x7169B8;
        a.CarDamage = 0x5105D7;   // 0x4112A0
        a.Cars = 0x5104E0; a.Straighten = 0x4804C1; a.BlockTypes = 0x5C54E8;   // Fahrphysik 0x480110
        // Fahrzeuge wie in 1.0.0.1 aufgebaut. Erzeugen wie PARKED (0x452D9C), darin Boden und Aufstellen (0x40D970);
        // Umriss aus den Zusammenstößen 0x41A085, Übernahme 0x40B0C0; Raster aus dem Anlegen 0x40C823 und 0x44A7D0
        a.CarCreate = 0x401654; a.GroundZ = 0x4016D1; a.CarPlaced = 0x4033F0;
        a.CarBounds = 0x401C21; a.CarBoundsCommit = 0x40100A; a.GridRemove = 0x401857; a.GridAdd = 0x40224D;
        a.CarScriptLine = 0x12B; a.CarScriptFlag = 0x130;
        { const uint16_t stop[10] = { 0x190, 0x194, 0x198, 0x1B4, 0x1B8, 0x1BC, 0x1C0, 0x1C4, 0x1C8, 0x17C };
          memcpy(a.CarStop, stop, sizeof(stop)); }
        a.MapColumns = 0x6286AC; a.MapBlocks = 0x626634;
        a.Explode = 0x433F50; a.ExplodeThunk = 0x40105F;
        a.TextReady = 0x8378A0; a.TextBuffer = 0x8378CC;   // aus GetText 0x4A6CB0
        a.MglPrimary = 0x503CFC; a.MglPageCount = 0x503CF8;
        a.IatGetProcAddress = 0x858738; a.IatPeekMessageA = 0x8587F8;
        a.LoadGetProcAddress[0] = 0x4BEA13;
        a.LoadPeekMessageA[0] = 0x420780; a.LoadPeekMessageA[1] = 0x4BDD2C; a.LoadPeekMessageA[2] = 0x4B9D5B;
        const Addresses::Sig sigs[] = {
            { 0x4AE290, { 0xA1, 0xA4, 0x02, 0x56, 0x00, 0x85, 0xC0 }, 7 },                   // HudDraw
            { 0x4828F0, { 0x8B, 0x4C, 0x24, 0x04, 0x56, 0x33, 0xF6, 0x8D, 0x04, 0x49 }, 10 }, // GetPlayerPos
            { 0x441EB5, { 0xC7, 0x05, 0xCC, 0x2A, 0x57, 0x00, 0x02, 0x00, 0x00, 0x00 }, 10 }, // PauseAll: RunState = 2
            { 0x441EE5, { 0xC7, 0x05, 0xCC, 0x2A, 0x57, 0x00, 0x01, 0x00, 0x00, 0x00 }, 10 }, // ResumeAll: RunState = 1
            { 0x441F70, { 0xC7, 0x05, 0xB8, 0x2A, 0x57, 0x00, 0x02, 0x00, 0x00, 0x00 }, 10 }, // QuitLevel
            { 0x4B0E30, { 0x8B, 0x44, 0x24, 0x04, 0x56, 0x57, 0x8B, 0x08, 0x83, 0xF9 }, 10 }, // ArrowResolve
            { 0x4B0AE0, { 0xA1, 0xB0, 0xD5, 0x80, 0x00 }, 5 },                               // Debug-Anzeige: LocalPlayer
        };
        std::copy(std::begin(sigs), std::end(sigs), a.sigs);
        return a;
    }

    // GTA_London_1961.exe (London 1961, Build vom 26.06.1999): zu 79 % gleich wie London 1969, Daten meist um
    // 0x1C08 verschoben (MGL um 0x1498); mit tools/port/sigport.py aus den 1969er Adressen übertragen
    static Addresses AddressesLondon61()
    {
        Addresses a;
        a.name = "GTA_London_1961.exe (London 1961)";
        a.London = true;
        a.timestamp = 0x3773D5BB;
        a.HudDraw = 0x4AEE20; a.HudCallJmp = 0x402671;
        a.GetPlayerPos = 0x483190;
        a.PauseAll = 0x442190; a.ResumeAll = 0x4421C0;
        a.QuitLevel = 0x442250;
        a.ArrowResolve = 0x4B1B30;
        a.PhoneState = 0x402761; a.PhoneQuiet = 0x402635; a.PhoneRinging = 0x8346AC;   // MPHONE 0x457AF0
        a.PedOn = 0x403431; a.ScriptLine = 0x6DD000;                                   // PED_ON 0x459D50
        a.CrateTable = 0x80F340; a.CrateAdd = 0x4021F3; a.CrateRemove = 0x401F1E;      // POWERUP_ON 0x45CED0, _OFF 0x45CFA0
        a.ProcTrigger = 0x738880;                                                      // Prozess starten 0x452363
        a.TargetReached = 0x80EB31;                                                    // SCORE_CHECK -> 0x483EF0
        a.DeadArrestedHealthCall = 0x461A79; a.ObjectHealth = 0x403021;                // DEAD_ARRESTED 0x461A41
        a.ArrowMainOn = 0x849904; a.ArrowMain = 0x849E10; a.ArrowRedOn = 0x849DF8; a.ArrowRed = 0x84A7D8;
        a.ArrowDraw = 0x402185; a.ArrowDrawCalls[0] = 0x4AF66F; a.ArrowDrawCalls[1] = 0x4AF6AE; a.ArrowDrawCalls[2] = 0x4AF74E;
        a.ArrowSprites[0] = 0x849E40; a.ArrowSprites[1] = 0x849D28; a.ArrowSprites[2] = 0x849D90;
        a.WantedPoints = 0x80EC7A; a.WantedLevel = 0x80EC7C; a.LevelNumber = 0x75E6B8;
        a.WantedCheck[0] = 0x41D890; a.WantedCheck[1] = 0x41D9F0; a.WantedCheck[2] = 0x41DB50;
        a.Chases = 0x561CC8; a.ChaseUnits = 0x5605D8; a.KiGet = 0x40196A;                           // 0x4156AC
        a.CarTurret = 0xEF;                                                                         // 0x411706
        a.ReadInput = 0x401C17; a.ReadInputCall = 0x41F631;
        a.RenderFrame = 0x401B95; a.RenderCall = 0x41F6B5;
        a.InSteer = 0x574B58; a.InGas = 0x5749D4; a.InBrake = 0x574AF0; a.InJump = 0x5749D8;
        a.InFire = 0x5749D0; a.InHorn = 0x574AF4; a.InWeaponNext = 0x574B20; a.InWeaponPrev = 0x574B5C;
        a.KeyScancodes = 0x574B28;
        a.PedStruct = 0x7E3F78; a.PedAngle = 0x7E4011; a.PedRemap = 0x7E3FD0; a.PedDrawRemap = 0x7E400B;
        a.PlayerPedId = 0x80EB32; a.PlayerCharacter = 0x80ECCC;
        a.Camera = 0x80EB48; a.ViewRect = 0x450F80; a.ViewRectCall = 0x450F47;
        a.SteadyCamera[0] = 0x451941;
        a.ObjectCreate = 0x402275; a.ObjectDelete = 0x401924; a.Objects = 0x75E9C8; a.ActiveObjects = 0x7CDB20;
        a.ObjInfo = 0x7E3EC0;
        a.PedSprite = 0x4687F0;
        a.BurnDamage = 0x47AFF0;
        a.PedFire = 0x402B3F; a.PedFireCall = 0x47AFAD;
        a.MultHalve = 0x48391E;
        a.NotEnglish = 0x4028BA; a.PickPrevCheck = 0x439FE9; a.PickNextCheck = 0x43A039;
        // Missionsskript: 156 Befehle (Drive-by-Befehle angehängt), Nummern bis dahin wie in 1.0.0.1
        a.ScriptDispatch = 0x45FDF9; a.ScriptJumps = 0x461C80; a.ScriptCmdReg = 7; a.ScriptLineReg = 5; a.ScriptSurvive = 0x456FE0;
        a.ScriptProc = 0x738608; a.ScriptState = 0x6DD260; a.ScriptActive = 0x6FD368;
        a.ScriptObjSlot = 0x6DD368; a.ScriptObjects = 0x67B2F8;
        a.ScriptLines = 0x6FD808; a.ScriptProcBlock = 0x6FD368; a.Triggers = 0x834BC8;   // 0x49BA90
        a.PlayerScore = 0x80EC20; a.PlayerMultiplier = 0x80EC24; a.PlayerJailCard = 0x80EC26; a.PlayerCrimes = 0x80EC27;
        a.PlayerLives = 0x80ECB4; a.PlayerAmmo = 0x80EC80; a.PlayerArmor = 0x80ECC0;   // Rüstung weniger 0x483C90
        a.LocalPlayer = 0x80F1B8; a.NumPlayers = 0x80F1B4;
        a.PlayerCtrl = 0x80EBFD; a.PlayerObject = 0x80EC01; a.RunState = 0x5746D4;
        a.DrawBits = 0x5727CC; a.DrawPitch = 0x5621FC; a.DrawBytes = 0x562200; a.DrawWidth = 0x563CA8; a.DrawHeight = 0x563CAC; // 0x41F9C0
        a.BulletHit = 0x4B3F73; a.BulletHitSkip = 0x4B401A; a.BulletHitMovEcx = true;
        a.PunchHit[0] = 0x477B7D; a.PunchReg[0] = 7; a.PunchHit[1] = 0x477BE3; a.PunchReg[1] = 6;
        a.NpcHit = 0x47432D; a.NpcHitReg = 6;
        a.TargetScore = 0x738620; a.MissionsTotal = 0x738610; a.MissionsCounter = 0x6FD530;   // 0x452E30 ff.
        a.SecretsTotal = 0x6FD534; a.SecretsCounter = 0x7185C0;
        a.CarDamage = 0x511A63; a.CarStride = 668;   // 0x4114E0: die Fahrzeuge sind hier 4 Byte größer
        a.Cars = 0x511968; a.CarWheel = 0x184; a.CarPos = 0x240;   // Fahrphysik 0x4809B0
        // Die 4 Byte stehen ganz vorn: alle Felder 4 weiter als in London 1969 (Nummer 0x40AE60, Belegt/Modell 0x40DA10).
        // Erzeugen wie PARKED (0x45316C), Umriss 0x40B2F0, Übernahme 0x40B130, Raster 0x44AB10 / 0x44A7C0
        a.CarId = 4; a.CarUsed = 0x0C; a.CarModel = 0x26;
        a.CarPhysX = 0x188; a.CarAngle = 0x256; a.CarHeading = 0x190; a.CarDrawAngle = 0x94;
        a.DriveByFlag = 0x571ADC; a.DriveByCar = 0; a.VehicleFire = 0x484E50; a.VehicleFireCall = 0x4849F6; a.CarSize = 0x28;
        a.CarUpdate = 0x402301; a.CarUpdateCall = 0x41276A;
        a.CarCreate = 0x401654; a.GroundZ = 0x4016D1; a.CarPlaced = 0x40344F;
        a.CarBounds = 0x401C26; a.CarBoundsCommit = 0x40100A; a.GridRemove = 0x401857; a.GridAdd = 0x402293;
        a.CarScriptLine = 0x12F; a.CarScriptFlag = 0x134;
        { const uint16_t stop[10] = { 0x194, 0x198, 0x19C, 0x1B8, 0x1BC, 0x1C0, 0x1C4, 0x1C8, 0x1CC, 0x180 };
          memcpy(a.CarStop, stop, sizeof(stop)); }
        a.Straighten = 0x480D61; a.BlockTypes = 0x5C70F0;
        a.MapColumns = 0x62A2B4; a.MapBlocks = 0x62823C;
        a.Explode = 0x434230; a.ExplodeThunk = 0x40105F;
        a.TextReady = 0x8394B0; a.TextBuffer = 0x8394DC;
        a.MglPrimary = 0x505194; a.MglPageCount = 0x505190;
        a.IatGetProcAddress = 0x859738; a.IatPeekMessageA = 0x8597F8;
        a.LoadGetProcAddress[0] = 0x4BF733;
        a.LoadPeekMessageA[0] = 0x420A10; a.LoadPeekMessageA[1] = 0x4BEA4C; a.LoadPeekMessageA[2] = 0x4BAA7B;
        const Addresses::Sig sigs[] = {
            { 0x4AEE20, { 0xA1, 0xAC, 0x1E, 0x56, 0x00, 0x85, 0xC0 }, 7 },                   // HudDraw
            { 0x483190, { 0x8B, 0x4C, 0x24, 0x04, 0x56, 0x33, 0xF6, 0x8D, 0x04, 0x49 }, 10 }, // GetPlayerPos
            { 0x442195, { 0xC7, 0x05, 0xD4, 0x46, 0x57, 0x00, 0x02, 0x00, 0x00, 0x00 }, 10 }, // PauseAll: RunState = 2
            { 0x4421C5, { 0xC7, 0x05, 0xD4, 0x46, 0x57, 0x00, 0x01, 0x00, 0x00, 0x00 }, 10 }, // ResumeAll: RunState = 1
            { 0x442250, { 0xC7, 0x05, 0xC0, 0x46, 0x57, 0x00, 0x02, 0x00, 0x00, 0x00 }, 10 }, // QuitLevel
            { 0x4B1B30, { 0x8B, 0x44, 0x24, 0x04, 0x56, 0x57, 0x8B, 0x08, 0x83, 0xF9 }, 10 }, // ArrowResolve
            { 0x4B17E0, { 0xA1, 0xB8, 0xF1, 0x80, 0x00 }, 5 },                               // Debug-Anzeige: LocalPlayer
        };
        std::copy(std::begin(sigs), std::end(sigs), a.sigs);
        return a;
    }

    // Grand Theft Auto.exe der Rockstar-Classics-Ausgabe (Build vom 11.11.2002, Ordner WINO). Eigener Compilerlauf
    // mit ausgerichteten Strukturen: Figuren 256 statt 235 Byte, Spieler 444 statt 417, Skriptzeilen 24 statt 22,
    // Skriptobjekte und Auslöser 32 statt 29, Fahrzeuge 688 statt 664. Der Sichtbereich wird am Ende der
    // Kameraführung an Ort und Stelle berechnet, SURVIVE steht im Interpreter selbst. Die Bibliothek MGL ist dagegen
    // fast unverändert. Zuordnung über Zeichenketten, Konstanten und die Aufrufstruktur.
    static Addresses AddressesClassics()
    {
        Addresses a;
        a.name = "Grand Theft Auto.exe (Rockstar Classics 2002)";
        a.timestamp = 0x3DCFD617;
        Layout& l = a.lay;
        l.PedStride = 256; l.PedAnim = 0x18; l.PedCanFire = 0x46; l.PedHealth = 0x49; l.PedArmor = 0x4A; l.PedFlames = 0x58;
        l.PedWeapon = 0x60; l.PedFireWait = 0x64; l.PedPose = 0x70; l.PedPos = 0x90; l.PedAngleOfs = 0xA8;
        l.PedTarget = 0x86;
        l.ObjectSize = 136; l.ObjNext = 0x24; l.ObjPos = 0x2C;
        l.PlayerStride = 444; l.ScriptObjSize = 32; l.LineSize = 24; l.LineFields = 4; l.TriggerSize = 32;
        l.TriggerRadius = 0x14;   // Auslöser anlegen 0x4744A0: ausgerichtet
        l.DoorCount = -0x538; l.DoorsOn = -0x10; l.DoorTable = 0x1BF8;   // Tor-Logik 0x479E00, DOOR_ON 0x474840
        l.DoorSize = 40; l.DoorState = 4; l.DoorOff = 8;
        l.ArrowSize = 24;   // Pfeil 0x481907 ff.
        a.HudDraw = 0x483390; a.HudCallJmp = 0x430D94; a.HudCallCall = 0x430D71;
        a.GetPlayerPos = 0x462D50;
        // F6-Handler 0x430FC4: PauseOn, RunState = 2, Ton anhalten
        a.PauseOn = 0x481510; a.PauseOff = 0x481530; a.SoundPause = 0x404DB0; a.SoundResume = 0x404DE0;
        a.QuitLevel = 0x430A00;
        a.ArrowResolve = 0x486180;
        a.PhoneState = 0x478900; a.PhoneQuiet = 0x478D80; a.PhoneRinging = 0x7710F4;   // MPHONE 0x43FB20
        a.PedOn = 0x441600; a.ScriptLine = 0x655E58;
        a.CrateAdd = 0x46A0D0; a.CrateRemove = 0x46A4A0;                               // POWERUP_ON 0x4481CB, _OFF 0x44824A
        a.ProcTrigger = 0x6B3DE8;                                                      // Prozess starten 0x43CCDD
        a.ShowMessage = 0x481A40;                                                      // Kiste aufheben 0x46A664
        a.TurretDelete = 0x43010E; a.ObjectDeleteFn = 0x44EB90;
        a.TargetReached = 0x74F149;                                                    // SCORE_CHECK -> 0x463830
        a.DriveByInline = 0x46400F;                                                    // Eingabe 0x463EC5
        a.DeadArrestedHealthCall = 0x44A74E; a.ObjectHealth = 0x43E870;                // DEAD_ARRESTED 0x44A710
        a.ArrowMainOn = 0x784234; a.ArrowMain = 0x784744; a.ArrowRedOn = 0x78472C; a.ArrowRed = 0x785108;
        a.ArrowDraw = 0x47BC00; a.ArrowDrawCalls[0] = 0x48363B; a.ArrowDrawCalls[1] = 0x483658; a.ArrowDrawCalls[2] = 0x483676;
        a.ArrowSprites[0] = 0x784770; a.ArrowSprites[1] = 0x784658; a.ArrowSprites[2] = 0x7846C0;
        a.WantedPoints = 0x74F298; a.WantedLevel = 0x74F29C; a.LevelNumber = 0x6B3E28;
        a.WantedCheck[0] = 0x4133C0; a.WantedCheck[1] = 0x4134D0; a.WantedCheck[2] = 0x4135E0;      // Verteiler 0x413F3B
        a.Chases = 0x502DD8; a.ChaseUnits = 0x501AC0; a.KiGet = 0x41AD60; a.KiCar = 0x40;           // 0x40D800
        a.CarTurret = 0xF0;                                                                         // 0x40A418
        a.RenderFrame = 0x430D40; a.RenderCall = 0x41499E;   // Hauptschleife 0x4148xx
        a.PedFire = 0x4532F0; a.PedFireCall = 0x45D040;
        // Figuren: 620 Stück zu 256 Byte (Position über 0x45FB00)
        a.PedStruct = 0x7284E0; a.PedAngle = 0x728588; a.PedRemap = 0x72853E; a.PedDrawRemap = 0x728580;
        a.PedSprite = 0x44F100;
        // Objekte zu 136 Byte; Flammen wie in 1.0.0.1 (Liste der aktiven Objekte in 0x44EA30)
        a.ObjectCreate = 0x44D3D0; a.ObjectDelete = 0x44EB90; a.Objects = 0x6B40D0; a.ActiveObjects = 0x728430;
        a.ObjInfo = 0x728444;         // 0x44ED60
        a.BurnDamage = 0x45D088;
        // Kameraführung 0x43B910, Kamera wie in 1.0.0.1 aufgebaut (Sichtbereich wieder 0x14 davor)
        a.Camera = 0x74F160; a.CameraGet = 0x4644E0; a.CameraGetCall = 0x43BB33;
        a.SteadyCamera[0] = 0x43B9EC; a.SteadyCamera[1] = 0x43C87F;
        a.ReadInput = 0x432E00; a.ReadInputCall = 0x414923;
        // Tastenzustände aus dem Druck-Handler 0x4331F0 (gleiche Reihenfolge und Paketbits wie 1.0.0.1)
        a.InSteer = 0x513650; a.InGas = 0x5134D9; a.InBrake = 0x5135F0; a.InJump = 0x5134DA;
        a.InFire = 0x5134D8; a.InHorn = 0x5135F1; a.InWeaponNext = 0x51361C; a.InWeaponPrev = 0x513651;
        a.KeyScancodes = 0x513620;
        a.PlayerCharacter = 0x74F2FC; a.CharacterColors = 0x4B21E0; a.ColorToRemap = 0x4B20B0;
        a.LocalPlayer = 0x74F83C; a.NumPlayers = 0x74F838; a.PlayerPedId = 0x74F14A;
        a.PlayerCtrl = 0x74F218; a.PlayerObject = 0x74F21C; a.RunState = 0x513240;
        a.MultHalve = 0x464BEE;   // eigene Funktion 0x464BE0: shr word ptr [Spieler*4+Multiplikator],1
        a.NotEnglish = 0x47DA90; a.PickPrevCheck = 0x429A4A; a.PickNextCheck = 0x429A9A;
        // Missionsskript: Interpreter 0x4471A0, Zeilen zu 24 Byte, Objekte und Auslöser zu 32 Byte; die Tabellen je
        // Prozess liegen wie in 1.0.0.1 direkt vor den Zeilen. SURVIVE (Befehl 4) steht im Interpreter selbst.
        a.ScriptDispatch = 0x44722A; a.ScriptJumps = 0x44A8D8; a.ScriptCmdReg = 6; a.ScriptLineReg = 5;
        a.ScriptSurvive = 0x4472FB;
        a.ScriptProc = 0x6B3B70; a.ScriptState = 0x6560B8; a.ScriptActive = 0x6761C0;
        a.ScriptObjSlot = 0x6561C0; a.ScriptObjects = 0x5F30E8;
        a.ScriptLines = 0x676660; a.ScriptProcBlock = 0x6761C0; a.Triggers = 0x771628;   // 0x474D30 / 0x474D70
        a.PlayerScore = 0x74F23C; a.PlayerMultiplier = 0x74F240; a.PlayerJailCard = 0x74F242; a.PlayerCrimes = 0x74F244;
        a.PlayerLives = 0x74F2DF; a.PlayerAmmo = 0x74F2A0; a.PlayerArmor = 0x74F2F0;   // Rüstung weniger 0x4636A0
        a.TargetScore = 0x6B3B84; a.MissionsTotal = 0x6B3B78; a.MissionsCounter = 0x676388;   // 0x43D1C0 ff.
        a.SecretsTotal = 0x67638C; a.SecretsCounter = 0x693B28;
        a.CarDamage = 0x4BE344; a.CarStride = 688;   // 0x40A1E0
        a.Cars = 0x4BE248; a.CarWheel = 0x18C; a.CarPos = 0x250;   // Fahrphysik 0x460BE0
        a.Straighten = 0x461110; a.BlockTypes = 0x55FAB0;
        a.MapColumns = 0x5C2C70; a.MapBlocks = 0x5C0BFC;
        a.MapAllocAdd = 0x438271; a.MapReadAdd = 0x4382D7; a.MapBase = 0x5C1C1C;   // Lader 0x43826E / 0x4382D5
        a.TramSkipInit = 0x46B2F7; a.TramSkipUpdate = 0x46BDA2;   // Züge anlegen, jedes Bild (Datensätze 0x7514A8)
        a.BlockQuery = 0x438900; a.BlockQueryCall = 0x44B387;      // in der Abfrage 0x44B310
        a.TramObstacleNext = 0x46DE47;                             // mov byte [Bahn+9],0Ch
        a.TramBrake = 0x46DE3A; a.TramBrakeLen = 17; a.TramBrakeReg = 6; a.TramStride = 1480;   // esi
        a.TramRecords = 0x7514A8; a.TramContact = 0x46D3E4; a.TramContactReg = 6;               // esi
        a.CrateCreate = 0x46A0D0; a.CrateCreateLen = 7;            // push ecx, ebx, ebp, esi, edi / xor esi,esi
        a.CratePickup = 0x46A633; a.CratePickupLen = 9; a.CratePickupDone = 0x46A8CD;   // in 0x46A560,
                                                                   // lea / add esp,4 / cmp
        a.CratePickupType = 7; a.CratePickupAmount = 5; a.CratePickupPlayer = 3;   // edi, ebp, ebx
        a.PlayerWeapon = 0x74F2A8;                                 // Waffenwechsel 0x4619F0
        a.CrateOpenSlot = 0x46A470; a.CrateOpenCreate = 0x44CEF0; a.CrateOpenDone = 0x46A404;   // Tabelle 0x46A460
        a.CrateTable = 0x74F858;
        // Hubschrauber: Fahrzeug erzeugen wie PARKED (0x445AC5), Boden 0x4544E0, Fahrzeug je Bild 0x40A640 (Physik 0x460BE0),
        // aufstellen 0x405CA0, Umriss 0x405BE0 / 0x405A80. Die Bewegungsfelder liegen 0x0C weiter als in 1.0.0.1, der
        // Winkel bei +0x268, car_info bei +0x2AC. Ein Raster wie in 1.0.0.1 hat diese Fassung nicht
        a.CarCreate = 0x475840; a.GroundZ = 0x4544E0;
        a.CarScriptLine = 0x134; a.CarScriptFlag = 0x139;          // PARKED 0x445B3A
        a.CarUpdate = 0x40A640; a.CarUpdateCall = 0x40B2F6;
        { const uint16_t stop[10] = { 0x19C, 0x1A0, 0x1A4, 0x1C0, 0x1C4, 0x1C8, 0x1CC, 0x1D0, 0x1D4, 0x188 };
          memcpy(a.CarStop, stop, sizeof(stop)); }
        a.CarPhysX = 0x190; a.CarAngle = 0x268; a.CarHeading = 0x198; a.CarInfo = 0x2AC;
        a.CarPlaced = 0x405CA0; a.CarBounds = 0x405BE0; a.CarBoundsCommit = 0x405A80;
        // Figur trifft Objekt 0x459130 (Tabelle 0x459378), Fahrzeug trifft Objekt 0x410880 (0x410D50), berühren
        // sich zwei Dinge? Tabellen 0x410188 (Art - 1) und 0x410214
        a.CanPickup[0] = 0x4593C4; a.CanPickup[1] = 0x410DA2; a.CanPickup[2] = 0x4101D9; a.CanPickup[3] = 0x410266;
        a.HudWeaponCall = 0x4841B7; a.HudWeaponGet = 0x461AC0; a.HudSwitch = 0x4841E4; a.HudSwitchLen = 12;  // HUD 0x484190
        a.HudJoin = 0x48428A; a.HudScale = 0x785160; a.HudAmmoCall = 0x484292; a.HudAmmoGet = 0x461AE0;
        a.HudIndexStack = 0x10;
        // Treffer: Kugel in der Geschossführung 0x4879C0 (wie London mit "mov ecx,89h"), Faustschlag und Gegenschlag in
        // 0x45A3B0 (esi = Angreifer, edi = Opfer), Angriff eines Passanten in 0x456FB0
        a.BulletHit = 0x488181; a.BulletHitSkip = 0x488228; a.BulletHitMovEcx = true;
        a.PunchHit[0] = 0x45A6D8; a.PunchReg[0] = 7; a.PunchHit[1] = 0x45A757; a.PunchReg[1] = 6;
        a.NpcHit = 0x457DB2; a.NpcHitReg = 6; a.NpcHitLen = 9;
        a.Explode = 0x425170; a.ExplodeLen = 7;      // push ecx / xor ecx,ecx / mov [esp],ecx
        const uint8_t prolog[] = { 0x51, 0x33, 0xC9, 0x89, 0x4C, 0x24, 0x00 };
        memcpy(a.ExplodeProlog, prolog, sizeof(prolog));
        a.TextReady = 0x775550; a.TextBuffer = 0x775578;   // aus GetText 0x47D9A0
        a.GetText = 0x47D9A0; a.GetTextLen = 6;            // push ecx / mov eax,[TextReady]
        a.MglPrimary = 0x4B5004; a.MglPageCount = 0x4B5000;
        a.DrawBits = 0x511904; a.DrawPitch = 0x503218; a.DrawBytes = 0x50321C; a.DrawWidth = 0x504CC0; a.DrawHeight = 0x504CC4; // 0x414B62
        a.DrawSetRows = 0x497BFA; a.DrawSetTarget = 0x486830;
        a.ViewWidth = 0x5C0C00; a.ViewHeight = 0x5BFAB0; a.ViewCenterX = 0x5BFBE4; a.ViewCenterY = 0x5BFBE8; a.ViewZoom = 0x5C1C10; // 0x43B780
        a.IatGetProcAddress = 0x4A70DC; a.IatPeekMessageA = 0x4A71CC;
        a.LoadGetProcAddress[0] = 0x48D2D3;
        a.DDCreateCall = 0x48D397; a.DDCreateCell = 0x787320;
        a.LoadPeekMessageA[0] = 0x4159FF; a.LoadPeekMessageA[1] = 0x489ECB; a.LoadPeekMessageA[2] = 0x48C5EC;
        const Addresses::Sig sigs[] = {
            { 0x483390, { 0xA1, 0x70, 0x2F, 0x50, 0x00, 0x55, 0x33, 0xED, 0x3B, 0xC5 }, 10 }, // HudDraw
            { 0x462D50, { 0x8B, 0x44, 0x24, 0x04, 0x56, 0x33, 0xF6, 0x8D, 0x0C, 0xC0 }, 10 }, // GetPlayerPos
            { 0x481510, { 0xC6, 0x05, 0xB8, 0x46, 0x78, 0x00, 0x01 }, 7 },                   // PauseOn
            { 0x481530, { 0xC6, 0x05, 0xB8, 0x46, 0x78, 0x00, 0x00, 0xC3 }, 8 },             // PauseOff
            { 0x404DB0, { 0xA0, 0xF0, 0xDD, 0x4B, 0x00, 0x84, 0xC0 }, 7 },                   // SoundPause
            { 0x404DE0, { 0xA0, 0xF0, 0xDD, 0x4B, 0x00, 0x84, 0xC0 }, 7 },                   // SoundResume
            { 0x430FC4, { 0x39, 0x1D, 0x38, 0xF8, 0x74, 0x00, 0x0F, 0x85 }, 8 },             // F6-Handler: NumPlayers
            { 0x430FD0, { 0x39, 0x1D, 0x40, 0x32, 0x51, 0x00, 0x75, 0x1A }, 8 },             // F6-Handler: RunState
            { 0x430A00, { 0xC7, 0x05, 0x2C, 0x32, 0x51, 0x00, 0x02, 0x00, 0x00, 0x00 }, 10 }, // QuitLevel
            { 0x486180, { 0x8B, 0x44, 0x24, 0x04, 0x56, 0x57, 0x8B, 0x08, 0x83, 0xF9 }, 10 }, // ArrowResolve
            { 0x4331F0, { 0x8B, 0x44, 0x24, 0x04, 0x53, 0x83, 0xF8, 0x09, 0x0F, 0x87 }, 10 }, // Druck-Handler der Steuerung
        };
        std::copy(std::begin(sigs), std::end(sigs), a.sigs);
        return a;
    }

    static Addresses A;               // erkannte Version
    static const Layout& L = A.lay;

#pragma pack(push, 1)
    struct GtaPos
    {
        int32_t x, y, z;        // Festkomma, 22 Nachkommabits = 1 Block
        int16_t w, h;
        int16_t speed;
        int16_t angle;
    };

    // Kamera eines Spielers. Welt -> Bildschirm (0x42B630):
    //   Bild = center + (Welt - Kamera) * focal / (height + z), alles in Pixeln (64 je Block)
    struct CameraData
    {
        int32_t centerX, centerY;   // Bildmitte in der Spielauflösung
        int32_t baseW, baseH;       // Bezugsgröße für den Zoom (800x600)
        int32_t baseW16, baseH16;
        int32_t height;             // Kamerahöhe über der Welt-Oberkante
        int32_t x, y;               // Bildmittelpunkt in der Welt
        int32_t focal;
        int32_t zoom;
        uint8_t squash;             // 1 = senkrecht auf 5/6 gestaucht (Bezugsgröße nicht 4:3)
    };
#pragma pack(pop)

    // Eine Zeile aus mission.ini im Speicher des Spiels, "<nr> BEFEHL <obj> <succ> <fail> <data> <score>": die
    // Befehlsnummer (uint16, Index in der Befehlstabelle 0x4C26B8) und ab LineFields fünf int32
    enum LineField { FObj, FSucc, FFail, FData, FScore };
    static uint16_t LineCommand(const uint8_t* line) { uint16_t c; memcpy(&c, line, 2); return c; }
    static int32_t& Field(uint8_t* line, LineField f) { return *reinterpret_cast<int32_t*>(line + L.LineFields + f * 4); }
    static int32_t Field(const uint8_t* line, LineField f) { int32_t v; memcpy(&v, line + L.LineFields + f * 4, 4); return v; }
    static uint8_t* LineAt(int index) { return reinterpret_cast<uint8_t*>(A.ScriptLines + index * L.LineSize); }

    static bool s_supported = false;
    static volatile DWORD s_lastHud = 0;
    static volatile unsigned s_hudCount = 0;
    static void (*s_hudCallback)() = nullptr;

    static CRITICAL_SECTION s_mapLock;
    static std::string s_mapPath;
    static std::wstring s_styleWanted, s_styleUsed;   // was das Spiel öffnen wollte und was es bekommen hat
    static bool s_styleFresh = true;                  // seit der letzten Karte noch keine Style-Datei geöffnet
    static std::wstring (*s_chooseStyle)(const std::wstring&) = nullptr;
    static std::string s_missionPath;   // Missionsskript des Levels (mission.ini, London: uk/missuk.ini)
    static volatile unsigned s_mapGen = 0;
    static volatile unsigned s_levelLoads = 0;

    static HANDLE (WINAPI* s_origCreateFileA)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) = nullptr;

    static uint32_t (*s_inputFilter)(uint32_t) = nullptr;
    static void (*s_preRender)() = nullptr;
    static int s_fireAngle = -1;
    static void (*s_cameraFilter)(const CameraView*, float&, float&) = nullptr;
    static void (*s_beforeHud)() = nullptr;
    static void (*s_hudDrawer)(void (*drawHud)()) = nullptr;
    static void (*s_cameraOverride)() = nullptr;
    static bool s_inViewRect = false;
    static float s_viewRectScale = 1.0f;   // Sichtbereich der Spiellogik (Verkehr entsteht knapp außerhalb)
    static int s_vehicleHeight = 0, s_vehicleZoom = 0; // feste Fahrzeugkamera, 0 = wie im Spiel
    static int s_footHeight = 0, s_footZoom = 0;       // dasselbe zu Fuß
    static float s_heightBlend = 0;                    // Anteil der festen Kamera am Bild
    static float s_fixedHeight = 0, s_fixedZoom = 0;   // feste Kamera, läuft ihrem Ziel nach
    static float s_cameraFlight = 0;                   // Hubschrauber: 0..1 zur Kamera schneller Fahrt
    // Hubschrauber: das Fahrzeug, das der Mod selbst bewegt und zeichnet. Für das Zeichnen des Spiels liegt es
    // zwischen Kameraführung und Bild weit weg (x in s_hiddenX gemerkt), sonst überall da, wo es ist.
    static int s_modCar = -1;
    static bool s_modCarHidden = true;   // false: das Spiel zeichnet es selbst (unter einer Brücke)
    static bool s_carHidden = false;
    static int32_t s_hiddenX = 0;
    static void HideModCar();
    static void ShowModCar();
    static DWORD s_heightTick = 0;
    static void RestoreRenderCamera();

    static int PlayerPed();
    static const GtaPos* ControlledPos(int player, int& type);

    static CameraData& CameraOf(int player)
    {
        return *reinterpret_cast<CameraData*>(A.Camera + player * L.PlayerStride);
    }

    static bool HaveViewRect() { return A.ViewRect || A.CameraGetCall; }

    // Sichtbereich aus der Kamera berechnen: mit der Funktion des Spiels oder, wo es sie nicht gibt (Classics),
    // mit derselben Rechnung: halbe Breite (Höhe + 384) * 160 / zoom, halbe Höhe drei Viertel davon
    static void CallViewRect(int player)
    {
        if (A.ViewRect)
        {
            reinterpret_cast<void(__cdecl*)(int)>(A.ViewRect)(player);
            return;
        }
        const CameraData& cam = CameraOf(player);
        if (cam.zoom <= 0)
            return;
        int32_t* rect = reinterpret_cast<int32_t*>(A.Camera + player * L.PlayerStride - 0x14);
        const int halfW = (cam.height + 0x180) * 160 / cam.zoom, halfH = halfW * 3 / 4;
        rect[0] = std::max(0, cam.x - halfW);
        rect[1] = std::max(0, cam.x + halfW);
        rect[2] = std::max(0, cam.y - halfH);
        rect[3] = std::max(0, cam.y + halfH);
        rect[4] = halfW;
    }

    // Sichtbereich nach dem Zeichnen für die Spiellogik vergrößern: Verkehr entsteht knapp außerhalb davon und Autos
    // außerhalb werden entfernt. Das Zeichnen bekommt ihn nie so groß, denn einen größeren Bereich als bei schneller
    // Fahrt zeichnet das Spiel nicht vollständig. Er liegt direkt vor der Kamera: links, rechts, oben, unten,
    // halbe Breite (Weltpixel); die nächste Kameraführung berechnet ihn neu.
    static void EnlargeViewRectForLogic()
    {
        if (s_viewRectScale <= 1.0f || !HaveViewRect())
            return;
        const int player = *reinterpret_cast<int*>(A.LocalPlayer);
        if (player < 0 || player > 3)
            return;
        int32_t* rect = reinterpret_cast<int32_t*>(A.Camera + player * L.PlayerStride - 0x14);
        const int cx = (rect[0] + rect[1]) / 2, cy = (rect[2] + rect[3]) / 2;
        const int halfW = (int)(rect[4] * s_viewRectScale), halfH = halfW * 3 / 4;
        rect[0] = std::max(0, cx - halfW);
        rect[1] = std::max(0, cx + halfW);
        rect[2] = std::max(0, cy - halfH);
        rect[3] = std::max(0, cy + halfH);
        rect[4] = halfW;
    }

    // Feste Kamera im Fahrzeug und zu Fuß, weich überblendet beim Ein- und Aussteigen und beim Umstellen. Das Spiel
    // zoomt über Höhe und zoom: zu Fuß fest 78/284, im Fahrzeug mit dem Tempo von 80/284 (stehend) bis 268/90.
    // Es schreibt beide jeden Tick neu, deshalb wirkt das nicht auf seine eigene Glättung zurück. focal folgt aus
    // zoom wie in der Kameraführung (Bezugsbreite * zoom / 320). Die Bildbreite geht mit 1/zoom, zoom wird deshalb
    // im Verhältnis überblendet - sonst liefe das Herauszoomen zu Fuß (284 -> 90) am Ende davon.
    static void ApplyFixedHeight(int player, CameraData& cam)
    {
        const DWORD now = GetTickCount();
        const float dt = s_heightTick ? std::min((now - s_heightTick) / 1000.0f, 0.1f) : 0.0f;
        s_heightTick = now;
        const int type = *reinterpret_cast<int*>(A.PlayerCtrl + player * L.PlayerStride);
        const int height = type == 0 ? s_vehicleHeight : type == 2 ? s_footHeight : 0;
        const int zoom = type == 0 ? s_vehicleZoom : type == 2 ? s_footZoom : 0;
        const bool want = height > 0 && zoom > 0;
        if (want)
        {
            if (s_heightBlend <= 0)
            {
                s_fixedHeight = (float)height;
                s_fixedZoom = (float)zoom;
            }
            else
            {
                // Anderes Ziel als bisher (ein- oder ausgestiegen, Einstellung geändert): zügig hinüber
                const float k = std::min(1.0f, dt / 0.25f);
                s_fixedHeight += (height - s_fixedHeight) * k;
                s_fixedZoom *= std::pow(zoom / s_fixedZoom, k);
            }
        }
        s_heightBlend = std::clamp(s_heightBlend + (want ? dt : -dt) / 0.8f, 0.0f, 1.0f);
        if (s_heightBlend <= 0 || s_fixedZoom <= 0 || cam.zoom <= 0)
            return;
        const float t = s_heightBlend * s_heightBlend * (3 - 2 * s_heightBlend);
        // Die Werte gelten für eine Figur auf Straßenhöhe (Boden von Ebene 4, z = 255 Pixel). Die Kamerahöhe zählt
        // aber von der Oberkante der Karte, der Abstand zur Figur ist Höhe + z: wie das Spiel (0x42B992 zieht die Höhe
        // des Ziels ab) um den Höhenunterschied verschieben, sonst rückte die Kamera auf hohen Bauten heran und entfernte
        // sich in Senken.
        float fixed = s_fixedHeight;
        int ctrl = -1;
        if (const GtaPos* pos = ControlledPos(player, ctrl))
        {
            constexpr float kStreetZ = 255.0f;
            fixed -= (pos->z / 65536.0f) - kStreetZ;
            fixed = std::clamp(fixed, 16.0f, 716.0f);   // Grenzen wie in der Kameraführung des Spiels (0x42B9BB)
        }
        // Nach oben begrenzt: halbe Breite des Sichtbereichs (Höhe + 0x180) * 160 / zoom höchstens 1160 wie bei schneller
        // Fahrt (268/90), es sei denn, das Spiel selbst geht gerade weiter. Darüber zeichnet es nicht mehr alles, und
        // die Spielfigur verliert den Boden unter den Füßen: Max auf dem Startplateau von San Andreas (Höhe 457, halbe
        // Breite 1490) ließ sie einsinken und sterben, 205/132 (Höhe 398, halbe Breite 950) nicht. Bei Max bleibt auf
        // Anhöhen deshalb kein Spielraum für den Ausgleich.
        constexpr int kMaxHalfWidth = 1160;
        const int gameHalfWidth = (cam.height + 0x180) * 160 / cam.zoom;
        cam.height = (int)std::lround(cam.height + (fixed - cam.height) * t);
        cam.zoom = std::max(1, (int)std::lround(cam.zoom * std::pow(s_fixedZoom / cam.zoom, t)));
        cam.focal = cam.baseW * cam.zoom / 320;
        const int limit = std::max(kMaxHalfWidth, gameHalfWidth) * cam.zoom / 160 - 0x180;
        cam.height = std::max(16, std::min(cam.height, limit));
    }

    // Kamera des Spielers als CameraView; false, solange sie nicht der Spielfigur bzw. ihrem Fahrzeug folgt
    static bool MakeView(int player, CameraView& v)
    {
        int type = -1;
        const GtaPos* p = ControlledPos(player, type);
        const CameraData& cam = CameraOf(player);
        if (!p || type > 2 || cam.focal <= 0 || cam.height + (p->z >> 16) <= 0)
            return false;
        v = { (float)cam.x, (float)cam.y, p->x / 65536.0f, p->y / 65536.0f, p->z / 65536.0f,
              type == 2 ? 10.0f : 24.0f, (float)cam.height, (float)cam.focal,
              cam.squash ? 5.0f / 6.0f : 1.0f, (float)cam.centerX, (float)cam.centerY, type, p->angle, (float)cam.zoom };
        return true;
    }

    // Zwischen Kameraführung und Sichtbereich: feste Kamerahöhe einstellen und Versatz der Kamerasteuerung
    // aufschlagen. Die Glättung des Spiels rechnet mit dem Mittelpunkt ohne unseren Versatz weiter, der
    // Sichtbereich passt zum Bild.
    static void BeforeViewRect(int player)
    {
        RestoreRenderCamera(); // falls seit dem letzten Mal kein Bild gezeichnet wurde
        ShowModCar();
        if (player == *reinterpret_cast<int*>(A.LocalPlayer))
        {
            ApplyFixedHeight(player, CameraOf(player));
            // Fliegen wie schnelle Fahrt (Höhe 268, zoom 90): weiter weg geht nicht, mehr zeichnet das Spiel nicht
            CameraData& cam = CameraOf(player);
            if (s_cameraFlight > 0 && cam.zoom > 0)
            {
                const float t = s_cameraFlight;
                cam.height = (int)std::lround(cam.height + (std::max(cam.height, 268) - cam.height) * t);
                cam.zoom = std::max(1, (int)std::lround(cam.zoom * std::pow(std::min(cam.zoom, 90) / (float)cam.zoom, t)));
                cam.focal = cam.baseW * cam.zoom / 320;
            }
        }
        if (s_cameraFilter && player == *reinterpret_cast<int*>(A.LocalPlayer))
        {
            CameraData& cam = CameraOf(player);
            float dx = 0, dy = 0;
            CameraView v;
            if (MakeView(player, v))
            {
                s_cameraFilter(&v, dx, dy);
                cam.x = std::clamp(cam.x + (int)std::lround(dx), 0, 0x3FFF);
                cam.y = std::clamp(cam.y + (int)std::lround(dy), 0, 0x3FFF);
            }
            else
                s_cameraFilter(nullptr, dx, dy);
        }
        // Kippkamera: Kamera bis nach dem Zeichnen ändern. Das Spiel rechnet Boden und Figuren schon zwischen
        // Kameraführung und RenderFrame auf den Bildschirm um, deshalb geht das nur hier.
        if (s_cameraOverride && player == *reinterpret_cast<int*>(A.LocalPlayer))
        {
            s_inViewRect = true;
            s_cameraOverride();
            s_inViewRect = false;
        }
        if (player == *reinterpret_cast<int*>(A.LocalPlayer))
            HideModCar();
    }

    static void __cdecl ViewRectHook(int player)
    {
        BeforeViewRect(player);
        CallViewRect(player);
    }

    // Classics: ersetzt "Kamera holen" direkt vor der Rechnung des Sichtbereichs
    static CameraData* __cdecl CameraGetHook(int player)
    {
        BeforeViewRect(player);
        return &CameraOf(player);
    }

    // Kamera nur für ein Bild (Kippkamera): vor dem Zeichnen verändert, danach wiederhergestellt
    struct SavedCamera
    {
        bool active = false;
        int player = 0;
        int32_t x = 0, y = 0, focal = 0, zoom = 0;
    };
    static SavedCamera s_savedCam;

    void RestoreRenderCamera()
    {
        if (!s_savedCam.active)
            return;
        s_savedCam.active = false;
        CameraData& cam = CameraOf(s_savedCam.player);
        cam.x = s_savedCam.x;
        cam.y = s_savedCam.y;
        cam.focal = s_savedCam.focal;
        cam.zoom = s_savedCam.zoom;
        // Der größere Sichtbereich des gezeichneten Bildes bleibt bis zur nächsten Kameraführung stehen: so entsteht
        // der Verkehr auch außerhalb der gekippten Ansicht
    }

    static bool s_noTreeCollision = false;   // gewünscht
    static bool s_treesChanged = false;      // in diesem Level umgesetzt
    static unsigned s_treeLevel = ~0u;
    static void RemoveTreeCollision();
    static void RestoreTreeCollision();
    static void ForgetTreeChanges();
    static void PlaceTramSigns();
    static void HolesIn();
    static void HolesOut();

    // Lenkhilfe (wie in GTA2). Das Spiel führt je Fahrzeug die Richtung der Vorderräder: Lenken dreht sie je Bild um
    // einige Grad (Wert des Fahrzeugtyps, oft 12), die Karosserie läuft ihr weich nach. Das Spiel richtet den Wagen
    // der Spielfigur zwar selbst gerade, aber nur bis 11 Grad Abweichung von der Himmelsrichtung - weniger, als ein
    // kurzer Tipper auf die Lenkung den Wagen dreht - und in festen Schritten von 1,6 Grad je Bild, die um das Ziel
    // pendeln. Solange die Lenkhilfe läuft, ersetzt sie diesen Teil: Ruht die Lenkung, ziehen wir die Räder sacht
    // auf die nächste Himmelsrichtung (alle Straßen verlaufen rechtwinklig), den Wagen richtet das Spiel danach aus.
    static int s_steerAssist = 0;        // 0 aus (Verhalten des Spiels), 1 leicht, 2 mittel, 3 stark
    static bool s_ownStraighten = true;  // der Teil des Spiels läuft noch

    // "jle Ende" (0F 8E rel32) <-> "jmp Ende; nop"
    static bool SetOwnStraightening(bool on)
    {
        if (on == s_ownStraighten)
            return true;
        uint8_t* site = reinterpret_cast<uint8_t*>(A.Straighten);
        static const uint8_t jle[2] = { 0x0F, 0x8E };
        uint8_t code[6];
        int32_t rel;
        if (on)
        {
            if (site[0] != 0xE9 || site[5] != 0x90)
                return false;
            memcpy(&rel, site + 1, 4);
            --rel;
            memcpy(code, jle, 2);
            memcpy(code + 2, &rel, 4);
        }
        else
        {
            // davor: cmp word ptr [reg+Tempo],6
            if (!hooks::BytesMatch(A.Straighten, jle, 2) || site[-5] != 0x66 || site[-4] != 0x83 || site[-1] != 0x06)
                return false;
            memcpy(&rel, site + 2, 4);
            ++rel;
            code[0] = 0xE9;
            memcpy(code + 1, &rel, 4);
            code[5] = 0x90;
        }
        if (!hooks::WriteMemory(site, code, sizeof(code)))
            return false;
        s_ownStraighten = on;
        return true;
    }

    static void AssistSteering()
    {
        struct Level
        {
            float window;    // Grad: größte Abweichung, die noch korrigiert wird
            float pull;      // Anteil der Abweichung je Bild
            float maxStep;   // Grad je Bild höchstens
        };
        // Ein Bild Lenken dreht die Räder bei fast allen Fahrzeugen um 12 Grad; nach zwei Bildern (dem üblichen Tipper)
        // stehen sie 16 Grad neben der alten Richtung, nach dreien etwa 25
        static const Level kLevels[] = { {}, { 13.0f, 0.12f, 0.8f }, { 18.0f, 0.15f, 1.0f }, { 28.0f, 0.20f, 1.4f } };
        constexpr int kRestFrames = 5;       // so viele Bilder muss die Lenkung ruhen
        constexpr float kMinSpeed = 2.0f;    // im Stand, beim Rangieren und rückwärts nicht eingreifen (Spiel: Tempo > 6)
        constexpr double kQuarter = 1.5707963267948966, kDegree = kQuarter / 90.0;
        static int s_car = -1, s_rest = 0;
        static float s_seen = 0;

        Player p;
        if (s_steerAssist <= 0 || s_ownStraighten || !GetPlayer(p) || p.ctrlType != 0)
        {
            s_car = -1;
            return;
        }
        const int car = *reinterpret_cast<int*>(A.PlayerObject + *reinterpret_cast<int*>(A.LocalPlayer) * L.PlayerStride) & 0xFFFF;
        if (car >= 400)
        {
            s_car = -1;
            return;
        }
        uint8_t* rec = reinterpret_cast<uint8_t*>(A.Cars + car * A.CarStride);
        float* wheel = reinterpret_cast<float*>(rec + A.CarWheel);
        // Andere Radrichtung als im letzten Bild: es wird gelenkt, oder die Räder stellen sich nach dem Lenken zurück
        if (car != s_car || *wheel != s_seen)
        {
            s_car = car;
            s_seen = *wheel;
            s_rest = 0;
            return;
        }
        if (++s_rest < kRestFrames)
            return;
        // Vorwärts in Richtung der Räder, schnell genug
        if (wheel[4] * std::cos(*wheel) + wheel[5] * std::sin(*wheel) < kMinSpeed)
            return;
        // Wie im Spiel nur auf Fahrbahn, dazu auf dem Gehweg; über Wiesen und Plätze fährt man, wie man will
        const int32_t* pos = reinterpret_cast<const int32_t*>(rec + A.CarPos);
        const unsigned block = (static_cast<unsigned>(pos[2] >> 22) << 16) | (static_cast<unsigned>(pos[1] >> 22) << 8) |
                               static_cast<unsigned>(pos[0] >> 22);
        if (block >= 6u * 65536u)
            return;
        const int ground = (*reinterpret_cast<const uint8_t*>(A.BlockTypes + block) >> 4) & 7;
        if (ground != 2 && ground != 3)
            return;

        const Level& level = kLevels[std::min(s_steerAssist, 3)];
        const double target = std::round(*wheel / kQuarter) * kQuarter;
        const double off = *wheel - target;
        if (std::fabs(off) > level.window * kDegree || static_cast<float>(target) == *wheel)
            return;
        const double step = std::clamp(off * level.pull, -level.maxStep * kDegree, level.maxStep * kDegree);
        *wheel = static_cast<float>(std::fabs(off) < 0.05 * kDegree ? target : *wheel - step);
        s_seen = *wheel;
    }

    namespace
    {
        void RestoreTimerPatch();
    }

    static uint8_t* PlayerPedStruct();

    // Rüstung: Kugeln hält sie nur ab, solange auch der Merker an der Spielfigur gesetzt ist. Das Spiel setzt ihn beim
    // Einsammeln und löscht ihn, wenn die letzte Rüstung verbraucht ist. Ohne den Merker ist die Rüstung angezeigt, aber
    // wirkungslos: der Cheat SUCKMYROCKET gibt beim Start des Levels drei Rüstungen ohne ihn (0x464891), und nach einer
    // Verhaftung im Fahrzeug mit Gefängniskarte behält der Spieler die Rüstung, die Figur aber nicht den Merker (vom
    // Benutzer nachgestellt; zu Fuß bleibt er). Wie beim Einsammeln nachziehen.
    static void SyncArmorFlag()
    {
        uint8_t* ped = PlayerPedStruct();
        if (!ped || !A.PlayerArmor || ped[L.PedArmor] || static_cast<int8_t>(ped[L.PedHealth]) <= 0)
            return;
        const int32_t pose = *reinterpret_cast<const int32_t*>(ped + L.PedPose);
        const int p = *reinterpret_cast<int*>(A.LocalPlayer);
        const int16_t armor = *reinterpret_cast<const int16_t*>(A.PlayerArmor + p * L.PlayerStride);
        if (pose == 5 || pose == 0x15 || pose == 0x17 || armor <= 0)
            return;
        ped[L.PedArmor] = 1;
        // Für Fehlerberichte: zeigt, ob noch andere Wege den Merker verlieren
        static int s_logged = 0;
        if (s_logged < 20)
        {
            ++s_logged;
            LOG("Rüstung %d ohne Merker an der Spielfigur - nachgezogen", armor);
        }
    }

    static void __cdecl RenderHook()
    {
        RestoreTimerPatch();
        AssistSteering();
        SyncArmorFlag();
        // Neues Level: die Objekte der Karte sind frisch angelegt, unsere Änderungen damit fort
        if (s_treeLevel != s_levelLoads)
        {
            s_treeLevel = s_levelLoads;
            ForgetTreeChanges();
        }
        PlaceTramSigns();
        if (s_noTreeCollision != s_treesChanged)
        {
            if (s_noTreeCollision)
                RemoveTreeCollision();
            else
                RestoreTreeCollision();
        }
        logx::HeapCheck("Zeichnen: Anfang");
        if (s_preRender)
            s_preRender();
        HolesIn();
        logx::HeapCheck("Zeichnen: vor dem Spiel");
        reinterpret_cast<void(__cdecl*)()>(A.RenderFrame)();
        logx::HeapCheck("Zeichnen: nach dem Spiel");
        HolesOut();
        ShowModCar();
        RestoreRenderCamera();
        EnlargeViewRectForLogic();
    }

    // Schüsse der Spielfigur für die Controller-Vibration: das Spiel feuert, wenn die Figur eine Waffe trägt,
    // schießen darf und die Wartezeit der Waffe abgelaufen ist (auch im Amoklauf, wo die Munition nicht abnimmt)
    static unsigned s_shots = 0;
    static int s_shotWeapon = 0;

    static void NoteShot(const uint8_t* ped)
    {
        const int32_t weapon = *reinterpret_cast<const int32_t*>(ped + L.PedWeapon);
        if (weapon >= 1 && weapon <= 4 && ped[L.PedCanFire] &&
            *reinterpret_cast<const int16_t*>(ped + L.PedFireWait) <= 0)
        {
            ++s_shots;
            s_shotWeapon = weapon;
        }
    }

    // Beim Seitwärtslaufen zeigt der Spieler während der Simulation in Laufrichtung;
    // nur für den Schuss wird er kurz zum Fadenkreuz gedreht
    static void __cdecl PedFireHook(uint8_t* ped)
    {
        const auto fire = reinterpret_cast<void(__cdecl*)(uint8_t*)>(A.PedFire);
        const int player = PlayerPed();
        if (player < 0 || ped != reinterpret_cast<uint8_t*>(A.PedStruct + player * L.PedStride))
        {
            fire(ped);
            return;
        }
        NoteShot(ped);
        if (s_fireAngle < 0)
        {
            fire(ped);
            return;
        }
        int16_t* angle = reinterpret_cast<int16_t*>(A.PedAngle + player * L.PedStride);
        const int16_t walk = *angle;
        *angle = (int16_t)(s_fireAngle & 1023);
        fire(ped);
        *angle = walk;
    }

    static void DrawGameHud() { reinterpret_cast<void(__cdecl*)()>(A.HudDraw)(); }

    static void __cdecl HudHook()
    {
        s_lastHud = GetTickCount();
        ++s_hudCount;
        logx::HeapCheck("HUD des Spiels: Anfang");
        if (s_beforeHud)
            s_beforeHud(); // Weltbild ist fertig, das HUD kommt erst noch
        if (s_hudDrawer)
            s_hudDrawer(&DrawGameHud);
        else
            DrawGameHud();
        logx::HeapCheck("HUD des Spiels: gezeichnet");
        if (s_hudCallback)
            s_hudCallback();
        logx::HeapCheck("HUD des Spiels: Ende");
    }

    static uint32_t __cdecl InputHook()
    {
        logx::HeapCheck("Eingabe: Anfang");
        const uint32_t packet = reinterpret_cast<uint32_t(__cdecl*)()>(A.ReadInput)();
        logx::HeapCheck("Eingabe: vom Spiel gelesen");
        const uint32_t out = s_inputFilter ? s_inputFilter(packet) : packet;
        logx::HeapCheck("Eingabe: Ende");
        return out;
    }

    // Das Spiel öffnet "styleNNN.g24" (London 1961: "styNNN.g24"): welche Datei bekommt es? Nach einer Änderung des
    // Bildformats liest es die Farbtabellen noch einmal, dann muss es wieder dieselbe sein wie beim Levelstart.
    static std::wstring ChooseStyle(const char* name)
    {
        char full[MAX_PATH];
        if (!GetFullPathNameA(name, MAX_PATH, full, nullptr))
            strcpy_s(full, name);
        wchar_t wide[MAX_PATH] = L"";
        MultiByteToWideChar(CP_ACP, 0, full, -1, wide, MAX_PATH);
        if (s_styleFresh || s_styleWanted != wide)
        {
            const std::wstring use = s_chooseStyle ? s_chooseStyle(wide) : std::wstring(wide);
            EnterCriticalSection(&s_mapLock);
            s_styleFresh = false;
            s_styleWanted = wide;
            if (s_styleUsed != use)
            {
                s_styleUsed = use;
                ++s_mapGen;   // die Karten der Mod zeigen dieselbe Grafik
            }
            LeaveCriticalSection(&s_mapLock);
        }
        return s_styleUsed;
    }

    // Merkt sich, welche Stadtkarte das Spiel lädt
    static HANDLE WINAPI Hook_CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE templ)
    {
        if (name)
        {
            const size_t len = strlen(name);
            if (len > 4 && _stricmp(name + len - 4, ".g24") == 0)
            {
                const std::wstring use = ChooseStyle(name);
                if (use != s_styleWanted)
                {
                    const HANDLE h = CreateFileW(use.c_str(), access, share, sa, disposition, flags, templ);
                    if (h != INVALID_HANDLE_VALUE)
                        return h;
                }
            }
        }
        HANDLE h = s_origCreateFileA(name, access, share, sa, disposition, flags, templ);
        if (h != INVALID_HANDLE_VALUE && name)
        {
            const size_t len = strlen(name);
            // Missionsskript: wird beim Levelstart vor der Karte gelesen
            const char* file = std::max(strrchr(name, '\\'), strrchr(name, '/'));
            file = file ? file + 1 : name;
            if (len > 4 && _stricmp(name + len - 4, ".ini") == 0 && _strnicmp(file, "miss", 4) == 0)
            {
                char full[MAX_PATH];
                if (!GetFullPathNameA(name, MAX_PATH, full, nullptr))
                    strcpy_s(full, name);
                EnterCriticalSection(&s_mapLock);
                s_missionPath = full;
                LeaveCriticalSection(&s_mapLock);
            }
            if (len > 4 && _stricmp(name + len - 4, ".cmp") == 0)
            {
                char full[MAX_PATH];
                if (!GetFullPathNameA(name, MAX_PATH, full, nullptr))
                    strcpy_s(full, name);
                EnterCriticalSection(&s_mapLock);
                ++s_levelLoads; // auch dieselbe Karte wird bei jedem Levelstart neu gelesen
                s_styleFresh = true;
                if (_stricmp(s_mapPath.c_str(), full) != 0)
                {
                    s_mapPath = full;
                    ++s_mapGen;
                    LOG("Spiel lädt Karte %s", full);
                }
                LeaveCriticalSection(&s_mapLock);
            }
        }
        return h;
    }

    // Version am Zeitstempel im PE-Kopf erkennen und mit Stichproben im Code absichern
    static bool DetectVersion(HMODULE exe)
    {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
        const uint32_t stamp = nt->FileHeader.TimeDateStamp;
        if (reinterpret_cast<uintptr_t>(exe) != 0x400000)
            return false;
        for (Addresses (*make)() : { &AddressesR2P, &AddressesLondon69, &AddressesLondon61, &AddressesClassics })
        {
            const Addresses a = make();
            if (a.timestamp != stamp)
                continue;
            for (const Addresses::Sig& s : a.sigs)
            {
                if (s.len && !hooks::BytesMatch(s.at, s.bytes, s.len))
                {
                    LOG("%s: Signatur bei 0x%06X passt nicht", a.name, (unsigned)s.at);
                    return false;
                }
            }
            A = a;
            return true;
        }
        LOG("Spielversion mit Zeitstempel 0x%08X unbekannt", stamp);
        return false;
    }

    // "call/jmp rel32" auf target umbiegen, sofern die Stelle in dieser Version bekannt ist
    static bool Redirect(uintptr_t site, uint8_t op, uintptr_t target, void* hook)
    {
        return site && target && hooks::RedirectRel32(site, op, target, hook);
    }

    bool Init(HMODULE exe)
    {
        InitializeCriticalSection(&s_mapLock);

        s_origCreateFileA = reinterpret_cast<decltype(s_origCreateFileA)>(
            hooks::PatchImport(exe, "KERNEL32.dll", "CreateFileA", reinterpret_cast<void*>(&Hook_CreateFileA)));
        if (!s_origCreateFileA)
            LOG("CreateFileA-Import nicht gefunden - Karte wird nicht erkannt");

        if (!DetectVersion(exe))
        {
            LOG("Unbekannte GTA.exe - Spielerposition und Pause deaktiviert");
            return false;
        }

        // Alle bekannten Wege zum HUD umbiegen (1.0.0.1: jmp und call, London: ein Thunk)
        const bool a = !A.HudCallJmp || Redirect(A.HudCallJmp, 0xE9, A.HudDraw, reinterpret_cast<void*>(&HudHook));
        const bool b = !A.HudCallCall || Redirect(A.HudCallCall, 0xE8, A.HudDraw, reinterpret_cast<void*>(&HudHook));
        if (!a || !b || (!A.HudCallJmp && !A.HudCallCall))
        {
            LOG("HUD-Hook fehlgeschlagen (jmp %d, call %d)", a, b);
            return false;
        }
        if (!Redirect(A.ReadInputCall, 0xE8, A.ReadInput, reinterpret_cast<void*>(&InputHook)))
            LOG("Eingabe-Hook %s - keine Twin-Stick-/Controller-Steuerung im Level", A.ReadInputCall ? "fehlgeschlagen" : "für diese Version noch nicht verfügbar");
        if (!Redirect(A.RenderCall, 0xE8, A.RenderFrame, reinterpret_cast<void*>(&RenderHook)))
            LOG("Zeichen-Hook %s - kein Seitwärtslaufen und keine Portraitfarben", A.RenderCall ? "fehlgeschlagen" : "für diese Version noch nicht verfügbar");
        if (A.PedFireCall && !Redirect(A.PedFireCall, 0xE8, A.PedFire, reinterpret_cast<void*>(&PedFireHook)))
            LOG("Schuss-Hook fehlgeschlagen - beim Seitwärtslaufen wird in Laufrichtung geschossen");

        s_supported = true;
        LOG("%s erkannt, Spiel-Hooks aktiv", A.name);
        return true;
    }

    ImportLoads GetProcAddressLoads()
    {
        return { A.IatGetProcAddress, A.LoadGetProcAddress, sizeof(A.LoadGetProcAddress) / sizeof(uintptr_t) };
    }

    ImportLoads PeekMessageLoads()
    {
        return { A.IatPeekMessageA, A.LoadPeekMessageA, sizeof(A.LoadPeekMessageA) / sizeof(uintptr_t) };
    }

    CallCell DirectDrawCreateCall() { return { A.DDCreateCall, A.DDCreateCell }; }

    bool Supported() { return s_supported; }
    void SetHudCallback(void (*cb)()) { s_hudCallback = cb; }
    unsigned HudCount() { return s_hudCount; }
    void* PrimarySurface() { return s_supported ? *reinterpret_cast<void**>(A.MglPrimary) : nullptr; }
    int PageCount() { return s_supported ? *reinterpret_cast<int*>(A.MglPageCount) : 0; }

    // MGL hält seine DirectDraw-Objekte in allen Versionen gleich angeordnet: IDirectDraw*, Seitenzahl, Primary,
    // danach ab +0x0C die Surfaces der Seiten (Seite 0 = Primary) und ab +0x2C deren Bildzeiger
    void* DirectDrawObject() { return s_supported ? *reinterpret_cast<void**>(A.MglPrimary - 8) : nullptr; }

    bool IsPageSurface(void* surface)
    {
        if (!s_supported || !surface)
            return false;
        if (*reinterpret_cast<void**>(A.MglPrimary) == surface)
            return true;
        // Beim Anlegen trägt MGL jede weitere Seite ein und zählt hoch, bevor es sie zum ersten Mal sperrt
        const int count = std::min(*reinterpret_cast<int*>(A.MglPageCount), 8);
        void* const* pages = reinterpret_cast<void* const*>(A.MglPrimary + 0x0C);
        for (int i = 1; i < count; ++i)
            if (pages[i] == surface)
                return true;
        return false;
    }
    bool InGame() { return s_supported && s_hudCount && GetTickCount() - s_lastHud < 500; }

    // Position dessen, was der Spieler steuert (Auto, Zug, Fußgänger ...) bzw. nullptr
    static const GtaPos* ControlledPos(int player, int& type)
    {
        type = -1;
        if (player < 0 || player > 3)
            return nullptr;

        // Plausibilitätsprüfung, damit die Spielfunktion nie außerhalb ihrer Tabellen liest
        const int t = *reinterpret_cast<int*>(A.PlayerCtrl + player * L.PlayerStride);
        const int object = *reinterpret_cast<int*>(A.PlayerObject + player * L.PlayerStride);
        if (t < 0 || t > 5)
            return nullptr;
        if (t == 0 && (object & 0xFFFF) >= 400)
            return nullptr;
        if (t == 2 && (object < 0 || object >= 4000))
            return nullptr;

        const GtaPos* p = reinterpret_cast<GtaPos*(__cdecl*)(int)>(A.GetPlayerPos)(player);
        if (p && s_carHidden && t == 0 && (object & 0xFFFF) == s_modCar)
        {
            static GtaPos s_real;   // der Hubschrauber liegt fürs Zeichnen woanders
            s_real = *p;
            s_real.x = s_hiddenX;
            p = &s_real;
        }
        if (p)
            type = t;
        return p;
    }

    bool GetPlayer(Player& out)
    {
        if (!InGame())
            return false;
        int type = -1;
        const GtaPos* p = ControlledPos(*reinterpret_cast<int*>(A.LocalPlayer), type);
        if (!p)
            return false;

        out.x = p->x / 4194304.0f;
        out.y = p->y / 4194304.0f;
        out.z = p->z / 4194304.0f;
        out.angle = p->angle;
        out.speed = p->speed;
        out.ctrlType = type;
        return out.x >= 0 && out.x < 256 && out.y >= 0 && out.y < 256;
    }

    bool IsSinglePlayer() { return s_supported && *reinterpret_cast<int*>(A.NumPlayers) == 1; }
    int RunState() { return s_supported ? *reinterpret_cast<int*>(A.RunState) : 0; }

    // Entspricht dem F6-Handler des Spiels (1.0.0.1: 0x42F318; London hat dafür eigene Funktionen)
    void Pause()
    {
        if (A.PauseAll)
        {
            reinterpret_cast<void(__cdecl*)()>(A.PauseAll)();
            return;
        }
        reinterpret_cast<void(__cdecl*)()>(A.PauseOn)();
        *reinterpret_cast<int*>(A.RunState) = 2;
        reinterpret_cast<void(__cdecl*)()>(A.SoundPause)();
    }

    void Resume()
    {
        if (A.ResumeAll)
        {
            reinterpret_cast<void(__cdecl*)()>(A.ResumeAll)();
            return;
        }
        reinterpret_cast<void(__cdecl*)()>(A.PauseOff)();
        *reinterpret_cast<int*>(A.RunState) = 1;
        reinterpret_cast<void(__cdecl*)()>(A.SoundResume)();
    }

    void QuitLevel()
    {
        if (s_supported)
            reinterpret_cast<void(__cdecl*)()>(A.QuitLevel)();
    }

    // Wie die Debug-Taste "reload" des Spiels (1.0.0.1: 0x42F4F3, London 0x442D68 / 0x443048, Classics 0x43117C):
    // Level mit Ergebnis 3 beenden, die äußere Schleife (0x4273E6) startet ihn dann ohne Hauptmenü neu. Es ist dieselbe
    // Variable, die QuitLevel mit seinem ersten Befehl auf 2 setzt ("mov dword ptr [Ende],2"); der Grund steht dahinter.
    bool ReloadLevel()
    {
        if (!s_supported || !A.QuitLevel || !InGame())
            return false;
        const uint8_t* q = reinterpret_cast<const uint8_t*>(A.QuitLevel);
        if (q[0] != 0xC7 || q[1] != 0x05 || q[6] != 2)
            return false;
        uint32_t end;
        memcpy(&end, q + 2, 4);
        *reinterpret_cast<int32_t*>(end + 4) = 0;
        *reinterpret_cast<int32_t*>(end) = 3;
        LOG("Level wird neu gestartet (wie \"reload\" des Spiels)");
        return true;
    }

    bool GetArrowTarget(int which, float& x, float& y)
    {
        if (!InGame())
            return false;
        const uintptr_t on = which ? A.ArrowRedOn : A.ArrowMainOn;
        const uintptr_t target = which ? A.ArrowRed : A.ArrowMain;
        if (!*reinterpret_cast<int*>(on))
            return false;

        // Nur Typen zulassen, für die 0x470A90 keinen Fatal Error auslöst, und Indizes grob prüfen
        const int type = *reinterpret_cast<int*>(target);
        const int16_t index = *reinterpret_cast<int16_t*>(target + 4);
        if ((type == 0 && (uint16_t)index >= 400) || (type == 3 && (index < 0 || index >= 4000)) ||
            (type == 4 && (index < 0 || index > 3)) || (type != 0 && type != 1 && type != 3 && type != 4))
            return false;

        const GtaPos* p = reinterpret_cast<GtaPos*(__cdecl*)(uintptr_t)>(A.ArrowResolve)(target);
        if (!p)
            return false;
        x = p->x / 4194304.0f;
        y = p->y / 4194304.0f;
        return x >= 0 && x < 256 && y >= 0 && y < 256;
    }

    // ---- Pfeile des Spiels ausblenden ----
    static bool s_arrowShown[3] = { true, true, true };

    static void __cdecl ArrowDrawHook(uintptr_t sprite)
    {
        for (int i = 0; i < 3; ++i)
            if (sprite == A.ArrowSprites[i] && !s_arrowShown[i])
                return;
        reinterpret_cast<void(__cdecl*)(uintptr_t)>(A.ArrowDraw)(sprite);
    }

    bool SetArrowsShown(bool mission, bool red, bool cover)
    {
        static bool s_hooked = false, s_failed = false;
        if (!s_supported || !A.ArrowDraw || s_failed)
            return false;
        if (!s_hooked && !(mission && red && cover))
        {
            for (const uintptr_t call : A.ArrowDrawCalls)
                if (!Redirect(call, 0xE8, A.ArrowDraw, reinterpret_cast<void*>(&ArrowDrawHook)))
                    s_failed = true;
            if (s_failed)
            {
                LOG("Pfeile ausblenden: Spielcode passt nicht");
                return false;
            }
            s_hooked = true;
        }
        s_arrowShown[0] = mission;
        s_arrowShown[1] = red;
        s_arrowShown[2] = cover;
        return true;
    }

    KeyboardInput GetKeyboardInput()
    {
        KeyboardInput k = {};
        if (!s_supported || !A.InSteer)
            return k;
        k.steer = *reinterpret_cast<int8_t*>(A.InSteer);
        k.gas = *reinterpret_cast<uint8_t*>(A.InGas);
        k.brake = *reinterpret_cast<uint8_t*>(A.InBrake);
        k.jump = *reinterpret_cast<uint8_t*>(A.InJump) != 0;
        k.fire = *reinterpret_cast<uint8_t*>(A.InFire) != 0;
        k.horn = *reinterpret_cast<uint8_t*>(A.InHorn) != 0;
        k.weaponNext = *reinterpret_cast<uint8_t*>(A.InWeaponNext) != 0;
        k.weaponPrev = *reinterpret_cast<uint8_t*>(A.InWeaponPrev) != 0;
        return k;
    }

    void SetInputFilter(uint32_t (*filter)(uint32_t)) { s_inputFilter = filter; }

    // Index des gesteuerten Fußgängers oder -1
    static int PlayerPed()
    {
        if (!A.PedStruct)
            return -1;
        const int idx = *reinterpret_cast<int*>(A.LocalPlayer);
        if (idx < 0 || idx > 3 || *reinterpret_cast<int*>(A.PlayerCtrl + idx * L.PlayerStride) != 2)
            return -1;
        const int ped = *reinterpret_cast<int*>(A.PlayerObject + idx * L.PlayerStride);
        return ped >= 0 && ped < 4000 ? ped : -1;
    }

    bool IsPlayerOnFoot() { return InGame() && PlayerPed() >= 0; }

    // Spielfigur des lokalen Spielers, auch während sie im Fahrzeug sitzt, bzw. nullptr
    static uint8_t* PlayerPedStruct()
    {
        if (!InGame() || !A.PedStruct || !A.PlayerPedId)
            return nullptr;
        const int idx = *reinterpret_cast<int*>(A.LocalPlayer);
        if (idx < 0 || idx > 3)
            return nullptr;
        const int16_t id = *reinterpret_cast<int16_t*>(A.PlayerPedId + idx * L.PlayerStride);
        if (id < 0 || id >= 4000)
            return nullptr;
        return reinterpret_cast<uint8_t*>(A.PedStruct + id * L.PedStride);
    }

    int PlayerHealth()
    {
        const uint8_t* ped = PlayerPedStruct();
        if (!ped)
            return -1;
        // Ein tödlicher Schuss lässt die Lebensenergie stehen und setzt nur den Zustand
        if (*reinterpret_cast<const int32_t*>(ped + L.PedPose) == 5)
            return 0;
        return std::clamp<int>(static_cast<int8_t>(ped[L.PedHealth]), 0, 100);
    }

    static int16_t& PedFlames(uint8_t* ped) { return *reinterpret_cast<int16_t*>(ped + L.PedFlames); }

    bool IsPlayerBurning()
    {
        uint8_t* ped = PlayerPedStruct();
        return ped && PedFlames(ped) > 0 && static_cast<int8_t>(ped[L.PedHealth]) > 0;
    }

    // Steht das Objekt in der Liste, die 0x41D200 beim Entfernen durchsucht? (sonst bricht das Spiel ab)
    static bool InActiveObjectList(int16_t handle)
    {
        const uint8_t* o = *reinterpret_cast<uint8_t* const*>(A.ActiveObjects);
        for (int guard = 0; o && guard < addr::ObjectCount; ++guard)
        {
            if (*reinterpret_cast<const int16_t*>(o) == handle)
                return true;
            o = *reinterpret_cast<uint8_t* const*>(o + L.ObjNext);
        }
        return false;
    }

    // Bäume und Laternen halten Fahrzeuge nicht mehr auf (wie in GTA2). Das Spiel prüft Fahrzeug gegen Objekt mit
    // den Positionen beider samt Höhe: liegt das Objekt gut einen halben Block über dem Fahrzeug (gemessen: ab 0,49
    // Block frei, bei 0,44 noch nicht), fährt es darunter durch. Sichtbare Bäume und Laternen werden deshalb beim
    // Levelstart angehoben - die Krone wirkt dadurch etwas größer und verschiebt sich wie ein Dach mit der Kamera.
    // Der Status der Objektart ("ohne Belang") und ihre Maße ändern für Fahrzeuge nichts.
    // Stämme und Masten, die aus Kacheln gebaut sind (Palmen, Laternen, Ampeln; in Liberty City steht zusätzlich
    // unter jedem Baum einer), sichert das Spiel mit einem unsichtbaren Pfosten. Diese Objekte werden entfernt.
    // Die Objekte entstehen bei jedem Levelstart neu aus der Karte, es bleibt also nichts zurück. Beim Ausschalten
    // im laufenden Level wird alles zurückgestellt.
    //
    // Die Masten von Schildern und Ampeln selbst sind keine Objekte, sondern durchsichtige ("flache") Seitenkacheln
    // der Kartenblöcke. Bei flachen Blöcken hält nur die linke bzw. obere Seite Fahrzeuge auf, und zwar an der
    // West- bzw. Nordkante, von beiden Seiten her (Fußgänger nie). Gezeichnet wird an derselben Kante: von Westen
    // bzw. Norden gesehen die linke/obere oder ersatzweise die rechte/untere Kachel, von Osten bzw. Süden gesehen
    // nur die rechte/untere. Steht die Mastkachel also nur noch rechts bzw. unten, sieht der Block aus wie zuvor,
    // und Fahrzeuge fahren hindurch. Geändert werden die Blockarten der geladenen Karte (Typ, Zusatz, links, rechts,
    // oben, unten, Deckel), also jede Stelle der Stadt mit dieser Blockart auf einmal.
    constexpr int kInvisiblePole = 68;   // 8 x 8 Pixel, 64 hoch, unsichtbar (Status 3)
    constexpr int kRaisePixels = 48;     // drei Viertel Block: Luft auch für höhere Fahrzeuge

    struct PolePos
    {
        int32_t x, y, z;
    };
    static std::vector<PolePos> s_removedPoles;     // in diesem Level entfernt
    static std::vector<int16_t> s_raisedObjects;    // in diesem Level angehoben

    struct PoleBlock
    {
        uint8_t* block;
        uint8_t before[4], after[4];   // Kacheln links, rechts, oben, unten
    };
    static std::vector<PoleBlock> s_poleBlocks;     // geänderte Blockarten der Karte
    static const uint8_t* s_poleTable = nullptr;    // Tabelle, in der sie liegen

    // Kacheln, die nur einen Mast zeigen (Nummern der Seitenkacheln in den Style-Dateien der Städte)
    static bool IsPoleTile(int style, int tile)
    {
        if (A.London)
            return tile == 132 || tile == 142;      // Pfosten mit Schild, Bushaltestelle
        switch (style)
        {
        case 1: return tile == 97;                  // Liberty City: Mast der Schilder und Ampeln
        case 2: return tile == 21 || tile == 180;   // San Andreas: Mast, Holzmast
        case 3: return tile == 140 || tile == 171;  // Vice City: Mast, Parkuhr
        default: return false;
        }
    }

    // Unsere Änderungen stehen noch in der Karte (das Spiel hat sie seither nicht neu geladen)
    static bool PoleFacesApplied(const uint8_t* blocks)
    {
        if (s_poleBlocks.empty() || blocks != s_poleTable)
            return false;
        for (const PoleBlock& p : s_poleBlocks)
            if (memcmp(p.block + 3, p.after, 4))
                return false;
        return true;
    }

    // Kopf der Kartendatei, die das Spiel geladen hat: Größe der Tabellen
    struct MapHeader
    {
        uint32_t version;
        uint8_t style, sample;
        uint16_t reserved;
        uint32_t routeSize, objectSize, columnSize, blockSize, navSize;
    };

    // Karte im Speicher: Spalten, gleich dahinter die Blockarten (8 Byte je Art)
    static bool LoadedMap(MapHeader& hdr, uint8_t*& columns, uint8_t*& blocks)
    {
        if (!A.MapColumns || !A.MapBlocks)
            return false;
        hdr = {};
        const std::string path = MapFile();
        FILE* f = nullptr;
        if (path.empty() || fopen_s(&f, path.c_str(), "rb") || !f)
            return false;
        const bool read = fread(&hdr, sizeof(hdr), 1, f) == 1;
        fclose(f);
        columns = *reinterpret_cast<uint8_t**>(A.MapColumns);
        blocks = *reinterpret_cast<uint8_t**>(A.MapBlocks);
        return read && columns && blocks == columns + hdr.columnSize && hdr.blockSize % 8 == 0 &&
               hdr.blockSize <= 8 * 65536;
    }

    // ---- Löcher unter Brücken ----
    // Unter Brückendecks und flachen Auflagen hat die Karte oft gar keinen Block, bis hinunter zum Boden der Nachbarn: von
    // oben sah man das nie. Mit der höheren, schrägeren Kamera blickt man am Rand unter das Deck, und dort zeichnet das
    // Spiel nichts - es bleibt stehen, was das Bild davor an dieser Stelle hatte (verschmiertes Wasser in Liberty City
    // unter der Hochstraße beim Start). Solche Felder bekommen für das Zeichnen eine Kopie ihrer Spalte mit dem Boden der
    // Nachbarn (Wasser, Wiese, Straße ...), bei breiten Brücken von außen nach innen weitergereicht. Nur für das Zeichnen:
    // Physik und Skripte fragen dieselben Spalten nach Wänden und Deckeln ab (1.0.0.1: 0x4287xx) und sehen weiter das
    // Original, auch Änderungen der Skripte (CHANGE_BLOCK schreibt neue Spalten) bleiben unberührt.
    namespace
    {
        struct HoleCell
        {
            uint32_t index, original, filled;
            bool swapped;
        };
        std::vector<HoleCell> s_holes;
        std::vector<uint8_t> s_holeColumns;  // unsere Spalten; die Offsets dorthin rechnen mit 32-Bit-Überlauf
        uint32_t* s_holeOffsets = nullptr;
        unsigned s_holeLevel = ~0u;
        DWORD s_holeTry = 0;
    }

    static bool FindHoles()
    {
        s_holes.clear();
        s_holeOffsets = nullptr;
        MapHeader hdr;
        uint8_t *columns, *blocks;
        if (!LoadedMap(hdr, columns, blocks))
            return false;
        // Die Offsets der Spalten (256 x 256, relativ zu den Spalten) liegen direkt davor
        uint32_t* offsets = reinterpret_cast<uint32_t*>(columns) - 65536;
        if (A.MapBase && *reinterpret_cast<uint32_t* const*>(A.MapBase) != offsets)
            return false;
        const uint32_t numBlocks = hdr.blockSize / 8;
        // Spalten und Blockarten, die Skripte (CHANGE_BLOCK) oder der Mod später anlegen, liegen im Puffer hinter den
        // Blockarten (0x4000 Byte des Spiels, 0x1000 von uns)
        const uint32_t spare = 0x5000;
        const uint32_t columnLimit = hdr.columnSize + hdr.blockSize + spare, blockLimit = (hdr.blockSize + spare) / 8;

        struct Cell
        {
            int8_t height = 6, top = -1, floor = -1;
            bool below = false, sides = false;   // unter dem obersten Deckel Wand oder Deckel / irgendwo eine Wand
            uint16_t list[6] = {};
        };
        std::vector<Cell> cells(65536);
        for (int i = 0; i < 65536; ++i)
        {
            Cell& c = cells[i];
            const uint32_t off = offsets[i];
            if (off + 2 > columnLimit)
                return false;
            uint16_t h;
            memcpy(&h, columns + off, 2);
            if (h > 6 || off + 2 + (6 - h) * 2 > columnLimit)
                return false;
            c.height = static_cast<int8_t>(h);
            memcpy(c.list, columns + off + 2, (6 - h) * 2);
            for (int level = h; level < 6; ++level)
            {
                const uint16_t b = c.list[level - h];
                if (b >= blockLimit)
                    return false;
                const uint8_t* bi = blocks + b * 8;
                const bool lid = bi[7] != 0, side = (bi[3] | bi[4] | bi[5] | bi[6]) != 0;
                c.sides |= side;
                if (c.top >= 0 && (lid || side))
                    c.below = true;
                if (lid)
                {
                    if (c.top < 0)
                        c.top = static_cast<int8_t>(level);
                    c.floor = static_cast<int8_t>(level);
                }
            }
        }

        // Leere Blockart (für Ebenen über einer Spalte, die erst tiefer beginnt) und zu jedem Boden eine Art ohne Wände
        int empty = -1;
        std::unordered_map<uint32_t, uint16_t> plain;   // Art (typeMap, typeMapExt, Deckel) -> Blockart ohne Wände
        for (uint32_t b = 0; b < numBlocks; ++b)
        {
            const uint8_t* bi = blocks + b * 8;
            if (!(bi[3] | bi[4] | bi[5] | bi[6]))
            {
                if (empty < 0 && !(bi[0] | bi[1] | bi[2] | bi[7]))
                    empty = static_cast<int>(b);
                const uint32_t key = bi[0] | bi[1] << 8 | bi[2] << 16 | static_cast<uint32_t>(bi[7]) << 24;
                plain.emplace(key, static_cast<uint16_t>(b));
            }
        }
        const auto plainOf = [&](uint16_t b) -> int {
            const uint8_t* bi = blocks + b * 8;
            if (!(bi[3] | bi[4] | bi[5] | bi[6]))
                return b;
            const auto it = plain.find(bi[0] | bi[1] << 8 | bi[2] << 16 | static_cast<uint32_t>(bi[7]) << 24);
            return it == plain.end() ? -1 : it->second;
        };

        // Loch: unter dem obersten Deckel weder Wand noch Deckel, oder gar nichts in der Spalte
        std::vector<int8_t> fillLevel(65536, -1);
        std::vector<uint16_t> fillBlock(65536, 0);
        std::vector<uint8_t> hole(65536, 0);
        for (int i = 0; i < 65536; ++i)
            hole[i] = cells[i].top >= 0 ? !cells[i].below : !cells[i].sides;
        for (int pass = 0; pass < 32; ++pass)
        {
            bool changed = false;
            std::vector<int8_t> nextLevel = fillLevel;
            std::vector<uint16_t> nextBlock = fillBlock;
            for (int i = 0; i < 65536; ++i)
            {
                if (!hole[i] || fillLevel[i] >= 0)
                    continue;
                const int x = i & 255, y = i >> 8;
                struct Cand { int level, block, count; } cand[4];
                int n = 0;
                const int nx[4] = { x + 1, x - 1, x, x }, ny[4] = { y, y, y + 1, y - 1 };
                for (int k = 0; k < 4; ++k)
                {
                    if (nx[k] < 0 || nx[k] > 255 || ny[k] < 0 || ny[k] > 255)
                        continue;
                    const int j = ny[k] * 256 + nx[k];
                    int level, block;
                    if (!hole[j] && cells[j].floor >= 0)
                    {
                        level = cells[j].floor;
                        block = cells[j].list[level - cells[j].height];
                    }
                    else if (hole[j] && fillLevel[j] >= 0)
                    {
                        level = fillLevel[j];
                        block = fillBlock[j];
                    }
                    else
                        continue;
                    if (level <= cells[i].top)
                        continue;   // der Boden muss unter dem Deck liegen
                    block = plainOf(static_cast<uint16_t>(block));
                    if (block < 0)
                        continue;
                    int m = 0;
                    while (m < n && (cand[m].level != level || cand[m].block != block))
                        ++m;
                    if (m == n)
                        cand[n++] = { level, block, 0 };
                    ++cand[m].count;
                }
                if (!n)
                    continue;
                // am häufigsten, bei Gleichstand der tiefere Boden
                const Cand* best = &cand[0];
                for (int m = 1; m < n; ++m)
                    if (cand[m].count > best->count || (cand[m].count == best->count && cand[m].level > best->level))
                        best = &cand[m];
                if (best->level < cells[i].height && empty < 0)
                    continue;
                nextLevel[i] = static_cast<int8_t>(best->level);
                nextBlock[i] = static_cast<uint16_t>(best->block);
                changed = true;
            }
            fillLevel.swap(nextLevel);
            fillBlock.swap(nextBlock);
            if (!changed)
                break;
        }

        // Neue Spalten: Höhe, dann die Blockarten der Ebenen ab dort; gleiche Spalten nur einmal
        s_holeColumns.clear();
        std::map<std::vector<uint16_t>, uint32_t> made;
        std::vector<std::pair<int, uint32_t>> pending;   // Feld, Lage in s_holeColumns
        for (int i = 0; i < 65536; ++i)
        {
            if (fillLevel[i] < 0)
                continue;
            const Cell& c = cells[i];
            const int f = fillLevel[i], h = std::min<int>(c.height, f);
            std::vector<uint16_t> col;
            col.push_back(static_cast<uint16_t>(h));
            for (int level = h; level < 6; ++level)
                col.push_back(level == f ? fillBlock[i] : level >= c.height ? c.list[level - c.height] : static_cast<uint16_t>(empty));
            auto it = made.find(col);
            if (it == made.end())
            {
                it = made.emplace(col, static_cast<uint32_t>(s_holeColumns.size())).first;
                const uint8_t* bytes = reinterpret_cast<const uint8_t*>(col.data());
                s_holeColumns.insert(s_holeColumns.end(), bytes, bytes + col.size() * 2);
            }
            pending.push_back({ i, it->second });
        }
        // Erst jetzt, da s_holeColumns nicht mehr wächst, die Offsets dorthin ausrechnen
        for (const auto& [i, pos] : pending)
            s_holes.push_back({ static_cast<uint32_t>(i), offsets[i],
                                static_cast<uint32_t>(reinterpret_cast<uintptr_t>(s_holeColumns.data() + pos) -
                                                      reinterpret_cast<uintptr_t>(columns)), false });
        s_holeOffsets = offsets;
        LOG("Karte: %u Felder ohne Boden unter einem Deck bekommen fürs Zeichnen den Boden der Nachbarn (%u neue Spalten)",
            (unsigned)s_holes.size(), (unsigned)made.size());
        return true;
    }

    static void HolesIn()
    {
        if (s_holeLevel != s_levelLoads && InGame() && GetTickCount() - s_holeTry > 1000)
        {
            s_holeTry = GetTickCount();
            if (FindHoles())
                s_holeLevel = s_levelLoads;
        }
        if (s_holeLevel != s_levelLoads || !s_holeOffsets || !A.MapColumns ||
            reinterpret_cast<uint32_t*>(*reinterpret_cast<uint8_t* const*>(A.MapColumns)) - 65536 != s_holeOffsets)
            return;
        for (HoleCell& c : s_holes)
        {
            // Hat ein Skript die Spalte inzwischen ersetzt (CHANGE_BLOCK), bleibt sie, wie das Skript sie will
            c.swapped = s_holeOffsets[c.index] == c.original;
            if (c.swapped)
                s_holeOffsets[c.index] = c.filled;
        }
    }

    static void HolesOut()
    {
        if (!s_holeOffsets)
            return;
        for (HoleCell& c : s_holes)
            if (c.swapped)
            {
                if (s_holeOffsets[c.index] == c.filled)
                    s_holeOffsets[c.index] = c.original;
                c.swapped = false;
            }
    }

    static int RemovePoleFaces()
    {
        MapHeader hdr;
        uint8_t *columns, *blocks;
        if (!LoadedMap(hdr, columns, blocks))
            return 0;
        if (PoleFacesApplied(blocks))
            return (int)s_poleBlocks.size();
        s_poleBlocks.clear();
        s_poleTable = blocks;
        for (uint32_t i = 0; i < hdr.blockSize / 8; ++i)
        {
            uint8_t* b = blocks + i * 8;
            if (!(b[0] & 0x80))   // nicht flach
                continue;
            PoleBlock p = { b };
            memcpy(p.before, b + 3, 4);
            for (int pair = 0; pair < 4; pair += 2)
            {
                uint8_t& blocking = b[3 + pair];   // links bzw. oben
                uint8_t& shown = b[4 + pair];      // rechts bzw. unten
                if (!IsPoleTile(hdr.style, blocking) || (shown && shown != blocking))
                    continue;
                shown = blocking;
                blocking = 0;
            }
            memcpy(p.after, b + 3, 4);
            if (memcmp(p.before, p.after, 4))
                s_poleBlocks.push_back(p);
        }
        return (int)s_poleBlocks.size();
    }

    static int RestorePoleFaces()
    {
        int restored = 0;
        if (A.MapBlocks && PoleFacesApplied(*reinterpret_cast<uint8_t**>(A.MapBlocks)))
            for (const PoleBlock& p : s_poleBlocks)
            {
                memcpy(p.block + 3, p.before, 4);
                ++restored;
            }
        s_poleBlocks.clear();
        s_poleTable = nullptr;
        return restored;
    }

    static bool IsRaisedObject(int type)
    {
        switch (type)
        {
        case 7: case 9:   // Laternen
        case 16:          // Holzpfosten
        case 26:          // Baum
            return true;
        case 5: case 69:  // London: Kugellampe und Leuchte am Zebrastreifen (sonst Büsche, die bleiben stehen)
            return A.London;
        default:
            return false;
        }
    }

    static void RemoveTreeCollision()
    {
        if (!A.ObjInfo || !A.Objects || !A.ObjectDelete)
            return;
        const uint8_t* const* infos = *reinterpret_cast<const uint8_t* const* const*>(A.ObjInfo);
        const int count = *reinterpret_cast<const int*>(A.ObjInfo - 0x0C);
        if (!infos || count <= 69 || count > 256)
            return;
        // Nur entfernen, wenn die Art wirklich der unsichtbare Pfosten ist (andere Style-Datei, Umbauten)
        const uint8_t* pole = infos[kInvisiblePole];
        int32_t dims[2] = {};
        if (pole)
            memcpy(dims, pole, sizeof(dims));
        const bool removePoles = pole && pole[0x12] == 3 && dims[0] == (8 << 16) && dims[1] == (8 << 16);

        std::vector<int16_t> poles;
        for (int i = 0; i < addr::ObjectCount; ++i)
        {
            uint8_t* o = reinterpret_cast<uint8_t*>(A.Objects + i * L.ObjectSize);
            if (*reinterpret_cast<const int16_t*>(o) != i || *reinterpret_cast<const int16_t*>(o + L.ObjUsed) == 0)
                continue;
            const int type = *reinterpret_cast<const int16_t*>(o + L.ObjType);
            int32_t* pos = reinterpret_cast<int32_t*>(o + L.ObjPos);   // x, y, z; 1 Pixel = 65536, z kleiner = höher
            if (type == kInvisiblePole && removePoles)
            {
                poles.push_back((int16_t)i);
                s_removedPoles.push_back({ pos[0], pos[1], pos[2] });
            }
            else if (IsRaisedObject(type) && pos[2] > (kRaisePixels << 16))
            {
                pos[2] -= kRaisePixels << 16;
                s_raisedObjects.push_back((int16_t)i);
            }
        }
        // Feste Objekte der Karte stehen in keiner der Listen, nur im Raster der Blöcke; das Entfernen des Spiels
        // nimmt sie dort heraus und gibt den Platz frei (Listen fasst es nur für Status 5, 6, 7 und 9 an)
        for (const int16_t handle : poles)
            reinterpret_cast<void(__cdecl*)(int)>(A.ObjectDelete)(handle);
        s_treesChanged = true;
        LOG("Bäume, Laternen und Schilder ohne Zusammenstoß: %d angehoben, %d unsichtbare Pfosten entfernt, %d Blockarten "
            "mit Mast geändert", (int)s_raisedObjects.size(), (int)poles.size(), RemovePoleFaces());
    }

    // Ausgeschaltet während des Levels: Bäume und Laternen wieder absenken, die Pfosten neu anlegen
    static void RestoreTreeCollision()
    {
        int lowered = 0, created = 0;
        for (const int16_t i : s_raisedObjects)
        {
            uint8_t* o = reinterpret_cast<uint8_t*>(A.Objects + i * L.ObjectSize);
            if (*reinterpret_cast<const int16_t*>(o) != i || *reinterpret_cast<const int16_t*>(o + L.ObjUsed) == 0 ||
                !IsRaisedObject(*reinterpret_cast<const int16_t*>(o + L.ObjType)))
                continue;   // inzwischen zerstört oder der Platz neu vergeben
            *reinterpret_cast<int32_t*>(o + L.ObjPos + 8) += kRaisePixels << 16;
            ++lowered;
        }
        if (A.ObjectCreate)
        {
            using Create = int(__cdecl*)(int32_t, int32_t, int32_t, int, int, int);
            for (const PolePos& p : s_removedPoles)
                if (static_cast<int16_t>(reinterpret_cast<Create>(A.ObjectCreate)(p.x, p.y, p.z, kInvisiblePole, -1, 0)) > 0)
                    ++created;
        }
        LOG("Bäume, Laternen und Schilder wieder fest: %d abgesenkt, %d von %d Pfosten neu angelegt, %d Blockarten "
            "zurückgestellt", lowered, created, (int)s_removedPoles.size(), RestorePoleFaces());
        ForgetTreeChanges();
    }

    // Neues Level. Die Karte bleibt stehen, wenn das Spiel sie nicht neu lädt; das prüft RemovePoleFaces selbst
    static void ForgetTreeChanges()
    {
        s_treesChanged = false;
        s_raisedObjects.clear();
        s_removedPoles.clear();
    }

    bool SetTreeCollision(bool remove)
    {
        const bool can = s_supported && A.ObjInfo && A.Objects && A.ObjectDelete && A.RenderCall;
        s_noTreeCollision = remove && can;
        return can;
    }

    bool SetSteerAssist(int level)
    {
        if (!s_supported || !A.Cars || !A.Straighten || !A.BlockTypes || !A.RenderCall)
            return false;
        // Unsere Regelung und die des Spiels schließen sich aus
        if (!SetOwnStraightening(level <= 0))
            return false;
        s_steerAssist = level;
        return true;
    }

    // ---- Straßenbahn in San Andreas ----
    // Die Karte sanb.cmp hat zwei Schleifen mit Gleisen auf der Fahrbahn und darauf Stationen (Wert 6) und Stationen
    // mit eigenem Zug (Wert 7). Ein Zug fährt erst los, wenn die nächste Station frei ist, und der Abschnitt bis dahin
    // gehört ihm allein: die linke Schleife mit vier Stationen und vier Bahnen stünde für immer, mit drei Bahnen warten
    // sie minutenlang. Die beiden dicht hintereinander liegenden Stationen (97,60) und (99,60) bekommen deshalb keinen
    // eigenen Zug (links fahren zwei Bahnen, rechts zwei). Dazu bekommt jede Kreuzung mit Haltemarken (Wert 1, je eine
    // vor und hinter der Querstraße) eine Station auf der Gleiszelle vor der ersten Marke in Fahrtrichtung: kürzere
    // Abschnitte, Halte wie bei einer Straßenbahn. Die Marken selbst bleiben: sie sind zugleich die Ampeln der
    // Kreuzung, und ohne sie bricht die Ampel-Logik des Spiels ab ("too many traffic lights"); die liest nur die Werte
    // 1 und 2, eine Station (6) statt 0 ändert für sie nichts.
    // Vor einem Fahrzeug auf dem Gleis bremst die Bahn wie vor einer Station: danach steigen Fahrgäste aus, und sie
    // reserviert die nächste Station, obwohl sie die aktuelle gar nicht erreicht hat. Nach ein paar solchen Halten
    // wartet sie auf eine Station, die eine andere Bahn hält, und beide stehen für immer. Der Mod lässt sie nach dem
    // Bremsen stattdessen wieder fahren (Zustand 3): sie steht, solange das Hindernis zwei Blöcke voraus ist.
    // Die Gleise liegen auf der Randspur, wo das Spiel auch Autos abstellt; davor stünde die Bahn für immer. Steht ihr
    // dasselbe Fahrzeug länger als kTramPatience im Weg, fährt sie hindurch und zerstört es (wie in Kurven, wo sie
    // Fahrzeuge gar nicht sieht). An einer roten Ampel sind die Autos bis dahin weitergefahren.
    // Ein Fahrzeug näher als zwei Blöcke (Stau, Einscherer) sieht die Prüfung nicht; berührt die Bahn es, halbiert das
    // Spiel in jedem Bild ihr Tempo, und sie kommt nie wieder in Fahrt. Nach derselben Geduld halbiert der Mod nicht
    // mehr: die Bahn beschleunigt und schiebt das Fahrzeug weg oder zerstört es.
    static bool SetTramBrake(bool on);
    static bool SetTramContact(bool on);
    namespace
    {
        bool s_trams = false;
        unsigned s_tramMapGen = ~0u;
        bool s_tramMap = false;          // geladene Karte ist sanb.cmp

        struct RailOverride { int x, y; uint8_t code; };
        constexpr RailOverride kSanAndreasRail[] = {
            { 97, 60, 6 }, { 99, 60, 6 },                                   // links: ohne eigenen Zug
            { 64, 29, 6 }, { 64, 55, 6 },                                   // links: Kreuzungen (Bahn nach Süden)
            { 141, 34, 6 },                                                 // rechts oben (nach Osten)
            { 175, 55, 6 }, { 175, 81, 6 }, { 175, 95, 6 }, { 175, 118, 6 }, { 175, 129, 6 },   // rechts (nach Süden)
            { 109, 136, 6 }, { 109, 105, 6 }, { 109, 88, 6 }, { 109, 62, 6 },                   // links (nach Norden)
        };

        bool IsTramMap()
        {
            if (s_tramMapGen != s_mapGen)
            {
                s_tramMapGen = s_mapGen;
                std::string map = MapFile();
                for (char& c : map)
                    c = (char)tolower((unsigned char)c);
                s_tramMap = map.size() >= 8 && map.compare(map.size() - 8, 8, "sanb.cmp") == 0;
            }
            return s_tramMap;
        }

        uint32_t __cdecl BlockQueryHook(int x, int y, int z)
        {
            uint32_t v = reinterpret_cast<uint32_t(__cdecl*)(int, int, int)>(A.BlockQuery)(x, y, z);
            if (!s_trams || !(v & 0x800000))   // kein Gleis
                return v;
            if (IsTramMap())
                for (const RailOverride& o : kSanAndreasRail)
                    if (o.x == x && o.y == y)
                        return (v & ~0x70000u) | (uint32_t(o.code) << 16);
            return v;
        }

        // Haltestellenschilder: die Style-Datei von San Andreas hat eins (Seitenkachel 185, Mast mit Tafel und
        // Fahrplankasten), die Karte benutzt es nirgends. Es kommt als flache Seite in den Gehweg neben der Station:
        // rechts (Westkante der Zelle) bzw. unten (Nordkante), so ist es von beiden Seiten zu sehen und hält keine
        // Fahrzeuge auf (siehe RemovePoleFaces). Blockarten und Spalten teilen sich viele Zellen, deshalb bekommt
        // jede Schild-Zelle eine eigene Kopie beider. Platz dafür hängt der Lader hinter seine Puffer an.
        constexpr uint32_t kMapReserve = 0x4000;   // Puffer des Spiels hinter den Blockarten
        constexpr uint32_t kMapExtra = 0x1000;     // unserer
        constexpr uint8_t kTramSignTile = 185;
        constexpr uint8_t kRight = 4, kBottom = 6; // Byte in der Blockart

        // before: Kachel, die das Schild ersetzt. Vom Gleis aus richtig herum steht die Tafel an der Nordkante und an
        // der Westkante mit dem Gleis im Westen; mit dem Gleis im Osten spiegelt sie Bit 6 im Zusatzbyte (wie beim Zaun)
        struct TramSign { int x, y; uint8_t face, before, flip; };
        constexpr uint8_t kFlipSides = 0x40;
        constexpr TramSign kSanAndreasSigns[] = {
            { 97, 61, kBottom, 0, 0 }, { 99, 61, kBottom, 0, 0 },
            { 63, 29, kRight, 112, kFlipSides },                           // vor dem Zaun, nach Westen bleibt er
            { 63, 57, kRight, 0, kFlipSides }, { 141, 35, kBottom, 0, 0 },
            { 173, 56, kRight, 0, kFlipSides }, { 173, 82, kRight, 0, kFlipSides },   // Ecke, am Gleis eine Rampe
            { 174, 95, kRight, 0, kFlipSides }, { 174, 118, kRight, 0, kFlipSides }, { 174, 129, kRight, 0, kFlipSides },
            { 110, 137, kRight, 0, 0 }, { 110, 106, kRight, 0, 0 }, { 110, 89, kRight, 0, 0 }, { 110, 61, kRight, 0, 0 },
        };

        bool s_mapExtra = false;           // Lader legt kMapExtra Byte mehr an
        unsigned s_mapExtraLevel = 0;      // ab dem Level danach
        unsigned s_signLevel = ~0u;

        bool EnlargeMapMemory()
        {
            if (s_mapExtra)
                return true;
            if (!A.MapAllocAdd || !A.MapReadAdd || !A.MapBase)
                return false;
            const int32_t alloc = *reinterpret_cast<const int32_t*>(A.MapAllocAdd);
            const int32_t back = *reinterpret_cast<const int32_t*>(A.MapReadAdd);
            const int32_t reserve = static_cast<int32_t>(kMapReserve), extra = static_cast<int32_t>(kMapExtra);
            if (alloc != 0x40000 + reserve || (back != reserve && back != -reserve))
                return false;
            const int32_t newBack = back > 0 ? back + extra : back - extra, newAlloc = alloc + extra;
            if (!hooks::WriteMemory(reinterpret_cast<void*>(A.MapReadAdd), &newBack, 4) ||
                !hooks::WriteMemory(reinterpret_cast<void*>(A.MapAllocAdd), &newAlloc, 4))
                return false;
            s_mapExtra = true;
            s_mapExtraLevel = s_levelLoads;
            return true;
        }

        int AddTramSigns()
        {
            MapHeader hdr;
            uint8_t *columns, *blocks;
            if (!LoadedMap(hdr, columns, blocks))
                return -1;
            uint32_t* offsets = *reinterpret_cast<uint32_t**>(A.MapBase);
            if (reinterpret_cast<uint8_t*>(offsets + 65536) != columns)
                return -1;
            uint8_t* p = blocks + hdr.blockSize + kMapReserve;
            uint8_t* const end = p + kMapExtra;
            int added = 0;
            for (const TramSign& s : kSanAndreasSigns)
            {
                uint32_t& offset = offsets[s.y * 256 + s.x];
                const uint8_t* column = columns + offset;
                const uint16_t height = *reinterpret_cast<const uint16_t*>(column);
                if (height >= 6)
                    continue;
                const int count = 6 - height;
                uint16_t list[6];
                memcpy(list, column + 2, count * 2);
                // Laufebene: oberste Blockart mit Fahrbahn, Gehweg oder Feld (der Boden ist der Deckel darunter)
                const auto walkable = [&](int i) { const int type = (blocks[list[i] * 8] >> 4) & 7; return type >= 2 && type <= 4; };
                int k = 0;
                while (k < count && !walkable(k))
                    ++k;
                if (k == count)
                    continue;
                const uint8_t* old = blocks + list[k] * 8;
                if (((old[0] >> 4) & 7) != 3 || old[1] || old[s.face] != s.before)   // Gehweg ohne Schräge
                    continue;
                const size_t need = 8 + 2 + count * 2 + 6;
                if (p + need > end)
                    break;
                memcpy(p, old, 8);
                p[0] |= 0x80;                       // flach
                p[2] ^= s.flip;
                p[s.face] = kTramSignTile;
                list[k] = static_cast<uint16_t>((p - blocks) / 8);
                p += 8;
                memcpy(p, &height, 2);
                memcpy(p + 2, list, count * 2);
                offset = static_cast<uint32_t>(p - columns);
                p += 2 + count * 2;
                p = blocks + ((p - blocks + 7) & ~7);   // nächste Blockart auf 8 Byte
                // BlockTypes bleibt: dort steht die Art ohne "flach" (Bit 7 heißt dort Schräge)
                ++added;
            }
            return added;
        }
    }

    static void PlaceTramSigns()
    {
        if (s_signLevel == s_levelLoads)
            return;
        s_signLevel = s_levelLoads;
        if (s_trams && s_mapExtra && s_levelLoads != s_mapExtraLevel && IsTramMap())
            LOG("Straßenbahn: %d von %d Haltestellenschildern aufgestellt", AddTramSigns(), (int)std::size(kSanAndreasSigns));
    }

    namespace
    {

        bool SetJumpSkipped(uintptr_t site, bool skipped, uint8_t (&original)[6])
        {
            uint8_t* p = reinterpret_cast<uint8_t*>(site);
            if (!original[0])
            {
                if (p[0] != 0x0F || p[1] != 0x84)   // je rel32
                    return false;
                memcpy(original, p, 6);
            }
            static const uint8_t nops[6] = { 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 };
            return hooks::WriteMemory(p, skipped ? nops : original, 6);
        }
    }

    bool TramsAvailable()
    {
        return s_supported && A.TramSkipInit && A.TramSkipUpdate && A.BlockQuery && A.BlockQueryCall && A.TramObstacleNext &&
               A.TramBrake && A.TramStride && A.TramRecords && A.TramContact;
    }

    bool SetTrams(bool on)
    {
        static uint8_t s_init[6], s_update[6];
        static bool s_hooked = false, s_applied = false;
        if (s_applied && on == s_trams)
            return true;
        if (!TramsAvailable())
            return false;
        if (on && !s_hooked)
        {
            if (!Redirect(A.BlockQueryCall, 0xE8, A.BlockQuery, reinterpret_cast<void*>(&BlockQueryHook)))
                return false;
            s_hooked = true;
            if (!EnlargeMapMemory())
                LOG("Straßenbahn: Kartenlader passt nicht - keine Haltestellenschilder");
        }
        if (!SetJumpSkipped(A.TramSkipInit, on, s_init) || !SetJumpSkipped(A.TramSkipUpdate, on, s_update) ||
            !SetTramBrake(on) || !SetTramContact(on))
            return false;
        s_trams = on;
        s_applied = true;
        return true;
    }

    bool ExtinguishPlayer()
    {
        uint8_t* ped = PlayerPedStruct();
        if (!ped || !A.ObjectDelete || !A.Objects || !A.ActiveObjects)
            return false;
        const int16_t flames = PedFlames(ped);
        if (flames <= 0 || flames >= addr::ObjectCount)
            return false;

        // Nur die Flammen genau dieser Figur entfernen, wie beim Ablauf des Objekts im Spiel (0x41CE51)
        const uint8_t* obj = reinterpret_cast<const uint8_t*>(A.Objects + flames * L.ObjectSize);
        const auto word = [obj](int offset) { return *reinterpret_cast<const int16_t*>(obj + offset); };
        if (word(0x00) == flames && word(L.ObjType) == addr::ObjFlames && word(L.ObjUsed) != 0 &&
            word(L.ObjOwner) == *reinterpret_cast<int16_t*>(ped + L.PedId) && word(L.ObjOwnerKind) == 2 && InActiveObjectList(flames))
            reinterpret_cast<void(__cdecl*)(int)>(A.ObjectDelete)(flames);
        PedFlames(ped) = -1;
        return true;
    }

    // Brennschaden: statt "cmp word ptr [esi+Flammen],-1" ruft das Spiel ein Sprungstück auf. Für die Figur in
    // s_noBurnPed meldet der Vergleich "brennt nicht" (ZF = 1), das folgende je überspringt den Abzug.
    static const uint8_t* volatile s_noBurnPed = nullptr;

    // ---- Schaden statt sofortigem Tod ----

    namespace
    {
        int s_pistolDamage = 100, s_machineGunDamage = 100, s_punchDamage = 0;
        uint8_t s_bulletSkip = 0;   // vom Kugel-Hook gesetzt: Treffer hat nur Lebensenergie gekostet

        void HurtPed(uint8_t* ped, int percent)
        {
            const int health = static_cast<int8_t>(ped[L.PedHealth]);
            if (health > 0 && percent > 0)
                ped[L.PedHealth] = static_cast<uint8_t>(std::max(0, health - percent)); // 0 behandelt das Spiel als Tod
        }

        void __cdecl OnPunchHit(uint8_t* victim)
        {
            HurtPed(victim, s_punchDamage);
        }

        void __cdecl OnNpcHit(const uint8_t* attacker)
        {
            const int target = *reinterpret_cast<const int16_t*>(attacker + L.PedTarget);
            if (target >= 0 && target < addr::PedCount)
                HurtPed(reinterpret_cast<uint8_t*>(A.PedStruct + target * L.PedStride), s_punchDamage);
        }

        // Nur die Spielfigur hält mehrere Kugeln aus; andere Figuren sterben wie im Original am ersten Treffer,
        // sonst würden Missionen und Amokläufe deutlich schwerer
        void __cdecl OnBulletHit(uint8_t* victim, const uint8_t* bullet)
        {
            s_bulletSkip = 0;
            if (victim != PlayerPedStruct())
                return;
            const int owner = *reinterpret_cast<const int16_t*>(bullet + L.BulletOwner);
            int weapon = 1;
            if (owner >= 0 && owner < addr::PedCount)
                weapon = *reinterpret_cast<const int32_t*>(A.PedStruct + owner * L.PedStride + L.PedWeapon);
            const int damage = weapon == 2 ? s_machineGunDamage : s_pistolDamage;
            const int health = static_cast<int8_t>(victim[L.PedHealth]);
            if (damage >= 100 || health - damage <= 0)
                return; // dieser Treffer tötet: das Spiel macht weiter wie immer
            victim[L.PedHealth] = static_cast<uint8_t>(health - damage);
            s_bulletSkip = 1;
        }

        // Kleine Sprungstücke zur Laufzeit, damit dieselben Hooks zu den verschieden übersetzten Spielversionen passen
        struct Emitter
        {
            uint8_t* p;
            void Byte(uint8_t b) { *p++ = b; }
            void Bytes(const void* src, size_t n) { memcpy(p, src, n); p += n; }
            void Dword(uint32_t v) { Bytes(&v, 4); }
            void Rel32(uintptr_t target) { Dword(static_cast<uint32_t>(target - (reinterpret_cast<uintptr_t>(p) + 4))); }
        };

        uint8_t* AllocStub(size_t size)
        {
            static uint8_t* s_page = nullptr;
            static size_t s_used = 0;
            if (!s_page)
                s_page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
            if (!s_page || s_used + size > 4096)
                return nullptr;
            uint8_t* p = s_page + s_used;
            s_used += size;
            return p;
        }

        bool PatchJump(uintptr_t site, uint8_t opcode, const uint8_t* stub, size_t len)
        {
            uint8_t patch[16];
            memset(patch, 0x90, sizeof(patch));
            patch[0] = opcode;
            const int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(stub) - (site + 5));
            memcpy(patch + 1, &rel, 4);
            return hooks::WriteMemory(reinterpret_cast<void*>(site), patch, len);
        }

        // Befehl an site (len Byte, ohne relative Operanden) durch "call Stück" ersetzen: dort läuft erst der Befehl,
        // dann handler(Register reg); alle Register und Flags bleiben erhalten
        bool HookAfterInstruction(uintptr_t site, size_t len, uint8_t reg, void* handler)
        {
            uint8_t* stub = AllocStub(len + 16);
            if (!stub || len < 5 || len > 16)
                return false;
            Emitter e{ stub };
            e.Bytes(reinterpret_cast<const void*>(site), len);
            e.Byte(0x9C);                       // pushfd
            e.Byte(0x60);                       // pushad
            e.Byte(0x50 + reg);                 // push reg
            e.Byte(0xE8); e.Rel32(reinterpret_cast<uintptr_t>(handler));
            e.Byte(0x83); e.Byte(0xC4); e.Byte(0x04);
            e.Byte(0x61);                       // popad
            e.Byte(0x9D);                       // popfd
            e.Byte(0xC3);                       // ret
            return PatchJump(site, 0xE8, stub, len);
        }

        bool HookBulletHit()
        {
            const uint8_t anim = static_cast<uint8_t>(L.PedAnim);
            const uint8_t kCmp[] = { 0x66, 0x81, 0x7F, anim, 0x89, 0x00, 0x0F, 0x8D };        // cmp word [edi+Anim],89h / jge
            const uint8_t kMov[] = { 0xB9, 0x89, 0x00, 0x00, 0x00, 0x66, 0x39, 0x4F, anim };  // mov ecx,89h / cmp [edi+Anim],cx
            const uint8_t* site = reinterpret_cast<const uint8_t*>(A.BulletHit);
            const size_t len = A.BulletHitMovEcx ? 5 : 6;
            if (memcmp(site, A.BulletHitMovEcx ? kMov : kCmp, A.BulletHitMovEcx ? sizeof(kMov) : sizeof(kCmp)) != 0)
                return false;
            uint8_t* stub = AllocStub(48);
            if (!stub)
                return false;
            Emitter e{ stub };
            e.Byte(0x9C); e.Byte(0x60);
            e.Byte(0x56); e.Byte(0x57);         // push esi (Geschoss), push edi (Figur)
            e.Byte(0xE8); e.Rel32(reinterpret_cast<uintptr_t>(&OnBulletHit));
            e.Byte(0x83); e.Byte(0xC4); e.Byte(0x08);
            e.Byte(0x61); e.Byte(0x9D);
            if (A.BulletHitMovEcx)
                e.Bytes(site, 5);               // mov ecx,89h gilt für beide Wege
            e.Byte(0x80); e.Byte(0x3D); e.Dword(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&s_bulletSkip))); e.Byte(0x00);
            e.Byte(0x0F); e.Byte(0x85); e.Rel32(A.BulletHitSkip);   // jne: Treffer überstanden
            if (!A.BulletHitMovEcx)
                e.Bytes(site, 6);               // cmp word [edi+17h],89h setzt die Flags für das jge danach
            e.Byte(0xE9); e.Rel32(A.BulletHit + len);
            return PatchJump(A.BulletHit, 0xE9, stub, len);
        }
    }

    bool EnableDamage()
    {
        static bool s_done = false, s_ok = false;
        if (s_done)
            return s_ok;
        s_done = true;
        if (!s_supported || !A.BulletHit || !A.BulletHitSkip || !A.PunchHit[0] || !A.PunchHit[1] || !A.NpcHit || !A.PlayerPedId)
            return false;
        // Erst alles prüfen, dann einhängen: entweder alle Stellen oder keine
        for (int i = 0; i < 2; ++i)
        {
            const uint8_t expect[] = { 0x66, 0xC7, static_cast<uint8_t>(0x40 + A.PunchReg[i]), static_cast<uint8_t>(L.PedAnim), 0xAF, 0x00 }; // mov word [reg+Anim],0AFh
            if (memcmp(reinterpret_cast<const void*>(A.PunchHit[i]), expect, sizeof(expect)) != 0)
                return false;
        }
        // mov word [..+Ped+Anim],2Bh: mit Indexregister 10 Byte (66 C7 84 ..), ohne 9 (66 C7 8x ..)
        const uint8_t* npc = reinterpret_cast<const uint8_t*>(A.NpcHit);
        const int n = A.NpcHitLen;
        const bool form = n == 10 ? npc[2] == 0x84 : n == 9 && (npc[2] & 0xF8) == 0x80 && npc[2] != 0x84;
        if (npc[0] != 0x66 || npc[1] != 0xC7 || !form || npc[n - 2] != 0x2B || npc[n - 1] != 0x00)
            return false;
        s_ok = HookBulletHit() &&
               HookAfterInstruction(A.PunchHit[0], 6, A.PunchReg[0], reinterpret_cast<void*>(&OnPunchHit)) &&
               HookAfterInstruction(A.PunchHit[1], 6, A.PunchReg[1], reinterpret_cast<void*>(&OnPunchHit)) &&
               HookAfterInstruction(A.NpcHit, n, A.NpcHitReg, reinterpret_cast<void*>(&OnNpcHit));
        return s_ok;
    }

    // ---- Straßenbahn: Geduld vor Hindernissen ----

    namespace
    {
        constexpr DWORD kTramPatience = 10000;   // so lange wartet eine Bahn vor einem Fahrzeug
        struct TramWait
        {
            DWORD since = 0, last = 0;
            bool logged = false;
            // true, solange der Fall seit kTramPatience ohne Unterbrechung (Lücke über 1 s) anhält
            bool Expired()
            {
                const DWORD now = GetTickCount();
                if (now - last > 1000)
                {
                    since = now;
                    logged = false;
                }
                last = now;
                return now - since >= kTramPatience;
            }
        };
        TramWait s_tramWait[8], s_tramContact[8];

        // Aus der Bewegung eines Wagens, wenn er ein Fahrzeug berührt: Tempo halbieren wie das Spiel, außer die Bahn
        // steckt schon zu lange fest
        void __cdecl TramCarContact(int recordOffset)
        {
            uint8_t& speed = *reinterpret_cast<uint8_t*>(A.TramRecords + recordOffset + 4);
            const int i = recordOffset / A.TramStride;
            if (i < 0 || i >= 8 || !s_tramContact[i].Expired())
            {
                speed >>= 1;
                return;
            }
            if (!s_tramContact[i].logged)
            {
                s_tramContact[i].logged = true;
                LOG("Straßenbahn %d: steckt seit %u s an einem Fahrzeug fest - schiebt", i, kTramPatience / 1000);
            }
        }

        // Aus dem Bremsblock, in jedem Bild für jedes Objekt zwei Blöcke voraus (Art 1 oder 6 im Kollisionsraster):
        // true = bremsen wie das Spiel
        bool __cdecl TramMayBrake(int recordOffset, const int8_t* entry)
        {
            const int i = A.TramStride ? recordOffset / A.TramStride : -1;
            if (i < 0 || i >= 8)
                return true;
            TramWait& w = s_tramWait[i];
            if (!w.Expired())
                return true;
            if (!w.logged)
            {
                w.logged = true;
                LOG("Straßenbahn %d: Hindernis (Art %d) seit %u s im Weg - fährt durch", i, entry[0], kTramPatience / 1000);
            }
            return false;
        }
    }

    // Bremsblock durch "call Sprungstück" ersetzen; das Stück fragt TramMayBrake und führt den Block dann aus, mit
    // "fahren" (3) als Folgezustand. Steht der Folgezustand außerhalb des Blocks (1.0.0.1: mov ecx,0Ch davor), wird
    // er im Spielcode umgestellt.
    static bool SetTramBrake(bool on)
    {
        static uint8_t s_orig[24];
        static uint8_t* s_stub = nullptr;
        uint8_t* site = reinterpret_cast<uint8_t*>(A.TramBrake);
        uint8_t* next = reinterpret_cast<uint8_t*>(A.TramObstacleNext);
        const int len = A.TramBrakeLen;
        const bool nextInside = next >= site && next < site + len;
        if (!s_stub)
        {
            if (len < 5 || len > (int)sizeof(s_orig) || site[0] != 0xC6 || site[len - 3] != 0x89 || *next != 0x0C)
                return false;
            memcpy(s_orig, site, len);
            s_stub = AllocStub(len + 24);
            if (!s_stub)
                return false;
            Emitter e{ s_stub };
            e.Byte(0x60);                           // pushad
            e.Byte(0x50);                           // push eax (Eintrag der Objektliste)
            e.Byte(0x50 + A.TramBrakeReg);          // push Abstand des Datensatzes
            e.Byte(0xE8); e.Rel32(reinterpret_cast<uintptr_t>(&TramMayBrake));
            e.Byte(0x83); e.Byte(0xC4); e.Byte(0x08);
            e.Byte(0x84); e.Byte(0xC0);             // test al,al
            e.Byte(0x61);                           // popad (lässt die Flags)
            e.Byte(0x74); e.Byte(static_cast<uint8_t>(len));   // jz: nicht bremsen
            uint8_t* copy = e.p;
            e.Bytes(s_orig, len);
            if (nextInside)
                copy[next - site] = 3;
            e.Byte(0xC3);
        }
        if (!nextInside)
        {
            const uint8_t state = on ? 3 : 0x0C;
            if (!hooks::WriteMemory(next, &state, 1))
                return false;
        }
        if (!on)
            return hooks::WriteMemory(site, s_orig, len);
        uint8_t patch[24];
        memset(patch, 0x90, sizeof(patch));
        patch[0] = 0xE8;
        const int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(s_stub) - (A.TramBrake + 5));
        memcpy(patch + 1, &rel, 4);
        return hooks::WriteMemory(site, patch, len);
    }

    // "shr al,1 / mov [Datensatz+4],al" durch "call Sprungstück" ersetzen; das Stück ruft TramCarContact
    static bool SetTramContact(bool on)
    {
        static uint8_t s_orig[8];
        static uint8_t* s_stub = nullptr;
        uint8_t* site = reinterpret_cast<uint8_t*>(A.TramContact);
        if (!s_stub)
        {
            if (site[0] != 0xD0 || site[1] != 0xE8 || site[2] != 0x88)   // shr al,1 / mov [..],al
                return false;
            memcpy(s_orig, site, sizeof(s_orig));
            s_stub = AllocStub(16);
            if (!s_stub)
                return false;
            Emitter e{ s_stub };
            e.Byte(0x60);                           // pushad
            e.Byte(0x50 + A.TramContactReg);        // push Abstand des Datensatzes
            e.Byte(0xE8); e.Rel32(reinterpret_cast<uintptr_t>(&TramCarContact));
            e.Byte(0x83); e.Byte(0xC4); e.Byte(0x04);
            e.Byte(0x61);                           // popad
            e.Byte(0xC3);
        }
        if (!on)
            return hooks::WriteMemory(site, s_orig, sizeof(s_orig));
        uint8_t patch[8] = { 0xE8, 0, 0, 0, 0, 0x90, 0x90, 0x90 };
        const int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(s_stub) - (A.TramContact + 5));
        memcpy(patch + 1, &rel, 4);
        return hooks::WriteMemory(site, patch, sizeof(patch));
    }

    void SetDamage(int pistol, int machineGun, int punch)
    {
        s_pistolDamage = std::clamp(pistol, 1, 100);
        s_machineGunDamage = std::clamp(machineGun, 1, 100);
        s_punchDamage = std::clamp(punch, 0, 100);
    }

    // ---- Controller-Vibration: Explosionen und Zustand der Spielfigur ----

    namespace
    {
        using Explode_t = int32_t(__cdecl*)(int32_t, int32_t, int32_t, int32_t);
        Explode_t s_explode = nullptr;
        void (*s_explosionCb)(float, float) = nullptr;

        int32_t __cdecl ExplodeHook(int32_t x, int32_t y, int32_t z, int32_t owner)
        {
            if (s_explosionCb)
                s_explosionCb(x / 4194304.0f, y / 4194304.0f);
            return s_explode(x, y, z, owner);
        }
    }

    // ---- Brandbombe ----

    namespace
    {
        using CrateCreate_t = int32_t(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t);
        CrateCreate_t s_crateCreate = nullptr;
        void (*s_crateConvert)(int&, int&, int, int) = nullptr;
        void (*s_cratePicked)(int, int) = nullptr;

        int32_t __cdecl CrateCreateHook(int32_t type, int32_t amount, int32_t x, int32_t y, int32_t z)
        {
            if (s_crateConvert)
                s_crateConvert(type, amount, x, y);
            return s_crateCreate(type, amount, x, y, z);
        }

        void __cdecl CratePicked(int player, int amount)
        {
            if (s_cratePicked)
                s_cratePicked(player, amount);
        }
    }

    bool FirebombAvailable()
    {
        return s_supported && A.CrateCreate && A.CratePickup && A.PlayerWeapon && A.PlayerAmmo && A.Explode && A.Camera &&
               A.BlockTypes;
    }

    bool HookCrates(void (*convert)(int& type, int& amount, int x, int y), void (*picked)(int player, int amount))
    {
        s_crateConvert = convert;
        s_cratePicked = picked;
        static bool s_tried = false, s_ok = false;
        if (s_tried)
            return s_ok;
        s_tried = true;
        if (!FirebombAvailable())
            return false;
        // Aufstellen: Anfang der Funktion in ein Sprungstück, die Funktion selbst springt in den Hook
        const int len = A.CrateCreateLen;
        uint8_t* site = reinterpret_cast<uint8_t*>(A.CrateCreate);
        const bool prologOk = len == 6 ? site[0] == 0x53 && site[1] == 0xBA : len == 7 && site[0] == 0x51 && site[5] == 0x33;
        // Aufheben: "lea reg,[Typ-1]" ... "cmp reg,0Eh", danach "ja rel32"
        uint8_t* pick = reinterpret_cast<uint8_t*>(A.CratePickup);
        const int plen = A.CratePickupLen;
        const bool pickOk = plen >= 6 && plen <= 12 && pick[0] == 0x8D && pick[2] == 0xFF && pick[plen - 3] == 0x83 &&
                            pick[plen - 1] == 0x0E && pick[plen] == 0x0F && pick[plen + 1] == 0x87;
        uint8_t* createStub = prologOk && pickOk ? AllocStub(16) : nullptr;
        uint8_t* pickStub = createStub ? AllocStub(64) : nullptr;
        if (!pickStub)
            return false;
        Emitter c{ createStub };
        c.Bytes(site, len);
        c.Byte(0xE9); c.Rel32(A.CrateCreate + len);
        s_crateCreate = reinterpret_cast<CrateCreate_t>(createStub);

        // Typ 5: Rückruf, dann die Originalbefehle (Classics gleicht dazwischen den Stapel aus) und ans Ende ohne Wirkung
        Emitter e{ pickStub };
        e.Byte(0x83); e.Byte(0xF8 + A.CratePickupType); e.Byte(0x05);   // cmp Typ,5
        e.Byte(0x75); e.Byte(static_cast<uint8_t>(17 + plen));          // jne: wie das Spiel
        e.Byte(0x60);                                                   // pushad
        e.Byte(0x50 + A.CratePickupAmount);                             // push Menge
        e.Byte(0x50 + A.CratePickupPlayer);                             // push Spieler
        e.Byte(0xE8); e.Rel32(reinterpret_cast<uintptr_t>(&CratePicked));
        e.Byte(0x83); e.Byte(0xC4); e.Byte(0x08);
        e.Byte(0x61);                                                   // popad
        e.Bytes(pick, plen);
        e.Byte(0xE9); e.Rel32(A.CratePickupDone);
        e.Bytes(pick, plen);                                            // wie im Spiel
        e.Byte(0xE9); e.Rel32(A.CratePickup + plen);                    // weiter mit dem ja
        // Öffnen: statt "kein Inhalt" den Kanister (Objekt 0x52) hinlegen, wie die Waffen ihr Symbol
        uint8_t* openStub = A.CrateOpenSlot ? AllocStub(48) : nullptr;
        if (!openStub)
            return false;
        Emitter o{ openStub };
        if (A.CrateOpenJoin)
        {
            o.Byte(0x6A); o.Byte(0x00);                     // push 0
            o.Byte(0x6A); o.Byte(0x52);                     // push 52h
            o.Byte(0xE9); o.Rel32(A.CrateOpenJoin);
        }
        else
        {
            const auto field = [&](uint8_t reg, uint32_t offset) {   // mov reg,[esi+CrateTable+offset]
                o.Byte(0x8B); o.Byte(static_cast<uint8_t>(0x86 + reg * 8)); o.Dword(static_cast<uint32_t>(A.CrateTable + offset));
            };
            field(1, 8);                                    // ecx = z
            field(2, 4);                                    // edx = y
            field(0, 0);                                    // eax = x
            o.Byte(0x53);                                   // push ebx (0)
            o.Byte(0x6A); o.Byte(0x52);                     // push 52h
            o.Byte(0x51); o.Byte(0x52); o.Byte(0x50);       // push z, y, x
            o.Byte(0xE8); o.Rel32(A.CrateOpenCreate);
            o.Byte(0x0F); o.Byte(0xBF); o.Byte(0xC8);       // movsx ecx,ax
            o.Byte(0x83); o.Byte(0xC4); o.Byte(0x14);       // add esp,14h
            o.Byte(0x89); o.Byte(0x8E); o.Dword(static_cast<uint32_t>(A.CrateTable + 0x0C));   // mov [esi+Griff],ecx
            o.Byte(0xE9); o.Rel32(A.CrateOpenDone);
        }
        const uint32_t openTarget = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(openStub));
        // Aufheben zu Fuß und im Fahrzeug: der Kanister bekommt in jeder Tabelle den Wert der Waffen (die vier Bytes davor)
        uint8_t weaponCase[4];
        for (int i = 0; i < 4; ++i)
        {
            const uint8_t* b = reinterpret_cast<const uint8_t*>(A.CanPickup[i]);
            if (!b)
                return false;
            weaponCase[i] = b[-4];
            if (b[-3] != b[-4] || b[-2] != b[-4] || b[-1] != b[-4] || b[0] == b[-4])
                return false;
        }
        s_ok = PatchJump(A.CrateCreate, 0xE9, reinterpret_cast<const uint8_t*>(&CrateCreateHook), len) &&
               PatchJump(A.CratePickup, 0xE9, pickStub, plen) &&
               hooks::WriteMemory(reinterpret_cast<void*>(A.CrateOpenSlot), &openTarget, sizeof(openTarget));
        for (int i = 0; i < 4 && s_ok; ++i)
            s_ok = hooks::WriteMemory(reinterpret_cast<void*>(A.CanPickup[i]), &weaponCase[i], 1);
        return s_ok;
    }

    namespace
    {
        bool (*s_hudFirebomb)(int&) = nullptr;

        // Für das HUD steht die gewählte Brandbombe als Waffe 5 statt der Faust, die das Spiel weiter benutzt
        int32_t __cdecl HudWeaponHook(int32_t player)
        {
            const int32_t weapon = reinterpret_cast<int32_t(__cdecl*)(int32_t)>(A.HudWeaponGet)(player);
            int ammo;
            return weapon == 0 && player == LocalPlayerIndex() && s_hudFirebomb && s_hudFirebomb(ammo) ? 5 : weapon;
        }

        int32_t __cdecl HudAmmoHook(int32_t player, int32_t weapon)
        {
            int ammo = 0;
            if (weapon == 5)
                return s_hudFirebomb && s_hudFirebomb(ammo) ? ammo : 0;
            return reinterpret_cast<int32_t(__cdecl*)(int32_t, int32_t)>(A.HudAmmoGet)(player, weapon);
        }
    }

    bool HookFirebombHud(bool (*selected)(int& ammo))
    {
        s_hudFirebomb = selected;
        static bool s_tried = false, s_ok = false;
        if (s_tried)
            return s_ok;
        s_tried = true;
        if (!s_supported || !A.HudWeaponCall || !A.HudSwitch || !A.HudJoin || !A.HudScale || !A.HudAmmoCall)
            return false;
        // "lea eax,[ebp-1] / cmp eax,3", dann ja kurz (1.0.0.1) oder lang (Classics) und jmp [eax*4+Tabelle]
        const uint8_t* sw = reinterpret_cast<const uint8_t*>(A.HudSwitch);
        const int len = A.HudSwitchLen;
        uintptr_t invalid = 0;
        if (memcmp(sw, "\x8D\x45\xFF\x83\xF8\x03", 6) != 0)
            return false;
        if (len == 8 && sw[6] == 0x77)
            invalid = A.HudSwitch + 8 + static_cast<int8_t>(sw[7]);
        else if (len == 12 && sw[6] == 0x0F && sw[7] == 0x87)
            invalid = A.HudSwitch + 12 + *reinterpret_cast<const int32_t*>(sw + 8);
        if (!invalid || sw[len] != 0xFF || sw[len + 1] != 0x24)
            return false;
        uint8_t* stub = AllocStub(64);
        if (!stub)
            return false;
        // Waffe 5: Symbol 4 (der Kanister folgt in der Style-Datei auf die vier Waffen), Ziffern an der rechten Kante
        Emitter e{ stub };
        const uint8_t canLen = A.HudIndexStack >= 0 ? 26 : 23;
        e.Byte(0x83); e.Byte(0xFD); e.Byte(0x05);                         // cmp ebp,5
        e.Byte(0x75); e.Byte(canLen);                                     // jne: wie das Spiel
        if (A.HudIndexStack >= 0)
        {
            e.Byte(0xC7); e.Byte(0x44); e.Byte(0x24); e.Byte(static_cast<uint8_t>(A.HudIndexStack));
            e.Dword(4);                                                   // mov dword ptr [esp+n],4
        }
        else
        {
            e.Byte(0xBB); e.Dword(4);                                     // mov ebx,4
        }
        e.Byte(0x0F); e.Byte(0xB6); e.Byte(0x05); e.Dword(static_cast<uint32_t>(A.HudScale));   // movzx eax,byte ptr [Maßstab]
        e.Byte(0x8D); e.Byte(0x34); e.Byte(0xC0);                         // lea esi,[eax+eax*8]
        e.Byte(0x8D); e.Byte(0x3C); e.Byte(0x00);                         // lea edi,[eax+eax]
        e.Byte(0xE9); e.Rel32(A.HudJoin);
        e.Bytes(sw, 6);                                                   // lea / cmp
        e.Byte(0x0F); e.Byte(0x87); e.Rel32(invalid);                     // ja
        e.Byte(0xE9); e.Rel32(A.HudSwitch + len);                         // jmp [eax*4+Tabelle]
        // Erst die Verteilung, dann die Munition, zuletzt die Waffe: vorher sieht das HUD nie eine 5
        s_ok = PatchJump(A.HudSwitch, 0xE9, stub, len) &&
               Redirect(A.HudAmmoCall, 0xE8, A.HudAmmoGet, reinterpret_cast<void*>(&HudAmmoHook)) &&
               Redirect(A.HudWeaponCall, 0xE8, A.HudWeaponGet, reinterpret_cast<void*>(&HudWeaponHook));
        return s_ok;
    }

    namespace
    {
        const char* (*s_extraText)(const char*) = nullptr;
        const char* (__cdecl* s_getText)(const char*) = nullptr;   // Sprungstück mit dem Anfang von GetText

        const char* __cdecl GetTextHook(const char* key)
        {
            if (s_extraText && key)
                if (const char* text = s_extraText(key))
                    return text;
            return s_getText(key);
        }
    }

    bool SetExtraTexts(const char* (*lookup)(const char* key))
    {
        s_extraText = lookup;
        static bool s_tried = false, s_ok = false;
        if (s_tried)
            return s_ok;
        s_tried = true;
        const int len = A.GetTextLen;
        const uint8_t* site = reinterpret_cast<const uint8_t*>(A.GetText);
        if (!s_supported || !site || len < 6 || len > 12 || site[len - 5] != 0xA1 ||
            *reinterpret_cast<const uint32_t*>(site + len - 4) != static_cast<uint32_t>(A.TextReady))
            return false;
        uint8_t* stub = AllocStub(len + 5);
        if (!stub)
            return false;
        Emitter e{ stub };
        e.Bytes(site, len);
        e.Byte(0xE9); e.Rel32(A.GetText + len);
        s_getText = reinterpret_cast<const char*(__cdecl*)(const char*)>(stub);
        s_ok = PatchJump(A.GetText, 0xE9, reinterpret_cast<const uint8_t*>(&GetTextHook), len);
        return s_ok;
    }

    int LocalPlayerIndex()
    {
        const int idx = s_supported ? *reinterpret_cast<int*>(A.LocalPlayer) : -1;
        return idx >= 0 && idx <= 3 ? idx : -1;
    }

    int PlayerWeapon()
    {
        const int idx = LocalPlayerIndex();
        if (idx < 0 || !A.PlayerWeapon)
            return -1;
        const int w = *reinterpret_cast<int*>(A.PlayerWeapon + idx * L.PlayerStride);
        return w >= 0 && w <= 4 ? w : -1;
    }

    bool PlayerHasWeapons()
    {
        const int idx = LocalPlayerIndex();
        if (idx < 0 || !A.PlayerAmmo)
            return false;
        const uint8_t* ammo = reinterpret_cast<const uint8_t*>(A.PlayerAmmo + idx * L.PlayerStride);
        return ammo[0] || ammo[1] || ammo[2] || ammo[3];
    }

    bool PlayerFoot(float& x, float& y, float& z, int& angle)
    {
        if (!InGame())
            return false;
        const int ped = PlayerPed();
        if (ped < 0)
            return false;
        const uint8_t* pd = reinterpret_cast<const uint8_t*>(A.PedStruct + ped * L.PedStride);
        int32_t pos[3];
        memcpy(pos, pd + L.PedPos, sizeof(pos));
        x = pos[0] / 65536.0f;
        y = pos[1] / 65536.0f;
        z = pos[2] / 65536.0f;
        angle = *reinterpret_cast<const int16_t*>(A.PedAngle + ped * L.PedStride) & 1023;
        return true;
    }

    bool WorldToScreen(float x, float y, float z, float& sx, float& sy)
    {
        const int idx = LocalPlayerIndex();
        if (idx < 0 || !A.Camera || !InGame())
            return false;
        const CameraData& cam = CameraOf(idx);
        const float depth = cam.height + z;
        if (depth <= 0 || cam.focal <= 0)
            return false;
        const float k = cam.focal / depth;
        sx = cam.centerX + (x - cam.x) * k;
        sy = cam.centerY + (y - cam.y) * k * (cam.squash ? 5.0f / 6.0f : 1.0f);
        return true;
    }

    bool ScreenToWorld(float sx, float sy, float z, float& x, float& y)
    {
        const int idx = LocalPlayerIndex();
        if (idx < 0 || !A.Camera || !InGame())
            return false;
        const CameraData& cam = CameraOf(idx);
        const float depth = cam.height + z;
        if (depth <= 0 || cam.focal <= 0)
            return false;
        const float k = cam.focal / depth;
        x = cam.x + (sx - cam.centerX) / k;
        y = cam.y + (sy - cam.centerY) / (k * (cam.squash ? 5.0f / 6.0f : 1.0f));
        return true;
    }

    bool IsBuilding(float x, float y, float z)
    {
        if (!A.BlockTypes || x < 0 || y < 0 || z < 0 || x >= 256 * 64 || y >= 256 * 64 || z >= 6 * 64)
            return false;
        const unsigned block = (unsigned(z / 64) << 16) | (unsigned(y / 64) << 8) | unsigned(x / 64);
        return ((*reinterpret_cast<const uint8_t*>(A.BlockTypes + block) >> 4) & 7) == 5;
    }

    bool PlayerCar(int& car, int& model)
    {
        const int idx = LocalPlayerIndex();
        if (idx < 0 || !InGame() || !A.Cars || !A.PlayerCtrl)
            return false;
        const int type = *reinterpret_cast<int*>(A.PlayerCtrl + idx * L.PlayerStride);
        const int object = *reinterpret_cast<int*>(A.PlayerObject + idx * L.PlayerStride) & 0xFFFF;
        if (type != 0 || object >= 400)
            return false;
        car = object;
        model = *reinterpret_cast<const int16_t*>(A.Cars + car * A.CarStride + A.CarModel);
        return true;
    }

    static uint8_t* CarBase(int car) { return reinterpret_cast<uint8_t*>(A.Cars + car * A.CarStride); }
    static GtaPos& CarGtaPos(int car) { return *reinterpret_cast<GtaPos*>(CarBase(car) + A.CarPos); }

    // Aus dem Bild: für das Zeichnen ans andere Ende der Karte, danach wieder zurück
    static void HideModCar()
    {
        if (s_modCar < 0 || s_carHidden || !s_modCarHidden || !A.Cars)
            return;
        GtaPos& p = CarGtaPos(s_modCar);
        s_hiddenX = p.x;
        p.x = p.x < (128 << 22) ? (250 << 22) : (5 << 22);
        s_carHidden = true;
    }

    static void ShowModCar()
    {
        if (!s_carHidden)
            return;
        s_carHidden = false;
        if (s_modCar >= 0)
            CarGtaPos(s_modCar).x = s_hiddenX;
    }

    bool CarPlace(int car, float& x, float& y, float& z, int& angle)
    {
        if (!A.Cars || car < 0 || car >= 400)
            return false;
        const GtaPos& p = CarGtaPos(car);
        x = (s_carHidden && car == s_modCar ? s_hiddenX : p.x) / 65536.0f;
        y = p.y / 65536.0f;
        z = p.z / 65536.0f;
        const float heading = *reinterpret_cast<const float*>(CarBase(car) + A.CarHeading);
        angle = (int)std::lround(-heading * 1024 / (2 * 3.14159265f)) & 1023;
        return true;
    }

    void SetCarPlace(int car, float x, float y, float z, int angle)
    {
        if (!A.Cars || car < 0 || car >= 400)
            return;
        GtaPos& p = CarGtaPos(car);
        const int32_t nx = (int32_t)std::lround(x * 65536.0f);
        if (s_carHidden && car == s_modCar)
            s_hiddenX = nx;
        else
            p.x = nx;
        p.y = (int32_t)std::lround(y * 65536.0f);
        p.z = (int32_t)std::lround(z * 65536.0f);
        *reinterpret_cast<int16_t*>(CarBase(car) + A.CarAngle) = static_cast<int16_t>(angle & 1023);
        *reinterpret_cast<int16_t*>(CarBase(car) + A.CarDrawAngle) = static_cast<int16_t>(angle & 1023);
        *reinterpret_cast<float*>(CarBase(car) + A.CarHeading) = -(angle & 1023) * (2 * 3.14159265f / 1024);
    }

    void ScaleCarThrust(int car, float factor)
    {
        if (!A.Cars || car < 0 || car >= 400 || !A.CarInfo)
            return;
        uint8_t* info = *reinterpret_cast<uint8_t**>(CarBase(car) + A.CarInfo);
        if (!info)
            return;
        // Den Wert des Modells einmal merken (neues Level: neue car_info, oder jemand anderes hat ihn geändert)
        static const uint8_t* s_info = nullptr;
        static float s_original = 0, s_written = 0;
        float& thrust = *reinterpret_cast<float*>(info + A.InfoThrust);
        if (info != s_info || thrust != s_written)
        {
            s_info = info;
            s_original = thrust;
        }
        thrust = s_written = s_original * factor;
    }

    int CarNear(float x, float y, float z, float radius, int exclude)
    {
        if (!A.Cars)
            return -1;
        for (int car = 0; car < 400; ++car)
        {
            if (car == exclude || *reinterpret_cast<const int16_t*>(CarBase(car) + A.CarUsed) == -1)
                continue;
            const GtaPos& p = CarGtaPos(car);
            const float dx = p.x / 65536.0f - x, dy = p.y / 65536.0f - y, dz = p.z / 65536.0f - z;
            if (dx * dx + dy * dy < radius * radius && std::fabs(dz) < 48)
                return car;
        }
        return -1;
    }

    void KillPlayer()
    {
        if (uint8_t* ped = PlayerPedStruct())
            ped[L.PedHealth] = 0;   // 0 behandelt das Spiel als Tod
    }

    void SetCarDamage(int car, int damage)
    {
        if (A.CarDamage && car >= 0 && car < 400)
            *reinterpret_cast<uint8_t*>(A.CarDamage + car * A.CarStride) = static_cast<uint8_t>(std::clamp(damage, 0, 100));
    }

    float GroundBelow(float x, float y, float z)
    {
        if (!A.GroundZ || x < 0 || y < 0 || x >= 256 * 64 || y >= 256 * 64)
            return z;
        const int32_t g = reinterpret_cast<int32_t(__cdecl*)(int32_t, int32_t, int32_t)>(A.GroundZ)(
            (int32_t)(x * 65536), (int32_t)(y * 65536), (int32_t)(std::clamp(z, 0.0f, 383.0f) * 65536));
        return g / 65536.0f;
    }

    // Physik und Umriss auf Ort und Winkel des Fahrzeugs bringen, wie es das Spiel nach dem Erzeugen tut. Sonst
    // bleibt der Umriss eines vom Mod bewegten Fahrzeugs dort, wo es abgehoben hat: ein unsichtbares Hindernis, und
    // nach der Landung rechnet die Physik von dort aus weiter.
    static void SyncCar(int car)
    {
        if (!A.CarPlaced || !A.CarBounds || !A.CarBoundsCommit)
            return;
        GtaPos& p = CarGtaPos(car);
        const bool hidden = s_carHidden && car == s_modCar;
        const int32_t drawX = p.x;
        if (hidden)
            p.x = s_hiddenX;
        uint8_t* b = CarBase(car);
        reinterpret_cast<void(__cdecl*)(uint8_t*)>(A.CarPlaced)(b);
        reinterpret_cast<void(__cdecl*)(uint8_t*)>(A.CarBounds)(b);
        reinterpret_cast<void(__cdecl*)(uint8_t*)>(A.CarBoundsCommit)(b);
        // In die Rasterzelle umtragen, in der es jetzt steht; sonst zeichnet das Spiel es nur dort, wo es abgehoben hat
        uint8_t* rec = reinterpret_cast<uint8_t*>(&p);
        const int32_t regX = *reinterpret_cast<int32_t*>(rec + 0x1E), regY = *reinterpret_cast<int32_t*>(rec + 0x22);
        if (A.GridRemove && A.GridAdd && (regX == -1 || (regX >> 23) != (p.x >> 23) || (regY >> 23) != (p.y >> 23)))
        {
            reinterpret_cast<void(__cdecl*)(void*, void*)>(A.GridRemove)(b, rec);
            reinterpret_cast<void(__cdecl*)(int32_t, int32_t, void*, void*, int32_t, int32_t)>(A.GridAdd)(
                6, *reinterpret_cast<int16_t*>(b + A.CarId), b, rec, p.x, p.y);
        }
        if (hidden)
            p.x = drawX;
    }

    // Dasselbe für eine versetzte Figur (Art 1, Positionssatz = PedPos, eigene Nummer vorn; 1.0.0.1: 0x442CE9). Sonst
    // zeichnete das Spiel sie erst wieder, wenn sie sich bewegt - und Fahrer sahen sie nicht und fuhren sie um.
    static void RegridPed(int ped)
    {
        if (!A.GridRemove || !A.GridAdd || !A.PedStruct || ped < 0)
            return;
        uint8_t* b = reinterpret_cast<uint8_t*>(A.PedStruct + ped * L.PedStride);
        uint8_t* rec = b + L.PedPos;
        const GtaPos& p = *reinterpret_cast<const GtaPos*>(rec);
        const int32_t regX = *reinterpret_cast<int32_t*>(rec + 0x1E), regY = *reinterpret_cast<int32_t*>(rec + 0x22);
        if (regX != -1 && (regX >> 23) == (p.x >> 23) && (regY >> 23) == (p.y >> 23))
            return;
        reinterpret_cast<void(__cdecl*)(void*, void*)>(A.GridRemove)(b, rec);
        reinterpret_cast<void(__cdecl*)(int32_t, int32_t, void*, void*, int32_t, int32_t)>(A.GridAdd)(
            1, *reinterpret_cast<int16_t*>(b), b, rec, p.x, p.y);
    }

    void SyncModCar()
    {
        if (s_modCar >= 0)
            SyncCar(s_modCar);
    }

    static void DriveByCarTick(const uint8_t* car);
    static void TurretTick(uint8_t* car);

    namespace
    {
        void __cdecl CarUpdateHook(uint8_t* car)
        {
            if (s_modCar >= 0 && car == CarBase(s_modCar))
                return;   // bewegt der Mod
            TurretTick(car);
            reinterpret_cast<void(__cdecl*)(uint8_t*)>(A.CarUpdate)(car);
            DriveByCarTick(car);
        }
    }

    // Einmal je Fahrzeug und Spieltakt (Hubschrauber, Drive-by und Panzerturm)
    static bool HookCarUpdate()
    {
        static bool s_hooked = false;
        if (!s_hooked && !Redirect(A.CarUpdateCall, 0xE8, A.CarUpdate, reinterpret_cast<void*>(&CarUpdateHook)))
            return false;
        s_hooked = true;
        return true;
    }

    bool ModCarAvailable()
    {
        return s_supported && !A.London && A.Cars && A.CarUpdate && A.CarUpdateCall && A.CarStop[0] && A.GroundZ && A.BlockTypes;
    }

    bool SetModCar(int car)
    {
        if (!ModCarAvailable() || !HookCarUpdate())
            return false;
        if (car == s_modCar)
            return true;
        ShowModCar();
        // Zurück an die Physik: stehend, Ort und Richtung übernimmt sie wie beim Erzeugen aus CarPos und CarAngle
        if (s_modCar >= 0)
        {
            uint8_t* b = CarBase(s_modCar);
            for (uint16_t field : A.CarStop)
                if (field)
                    *reinterpret_cast<float*>(b + field) = 0.0f;
            if (A.CarPlaced)
                SyncCar(s_modCar);
            else
                *reinterpret_cast<float*>(b + A.CarPhysX) = 0.0f;
        }
        s_modCar = car >= 0 && car < 400 ? car : -1;
        return true;
    }

    void SetCameraFlight(float t) { s_cameraFlight = std::clamp(t, 0.0f, 1.0f); }
    void SetModCarDrawn(bool byGame) { s_modCarHidden = !byGame; }

    bool IsSolidBlock(int x, int y, int level)
    {
        if (!A.BlockTypes || x < 0 || y < 0 || x > 255 || y > 255 || level < 0 || level > 5)
            return false;
        if (((*reinterpret_cast<const uint8_t*>(A.BlockTypes + (level << 16) + (y << 8) + x) >> 4) & 7) == 5)
            return true;   // Gebäude
        // Sonst zählt ein Deckel (Brücke, Dach, Boden): Spalte (Höhe h, Blockarten der Ebenen h..5) der Karte
        if (!A.MapBase || !A.MapColumns || !A.MapBlocks)
            return false;
        const uint32_t* offsets = *reinterpret_cast<uint32_t* const*>(A.MapBase);
        const uint8_t* columns = *reinterpret_cast<uint8_t* const*>(A.MapColumns);
        const uint8_t* blocks = *reinterpret_cast<uint8_t* const*>(A.MapBlocks);
        if (!offsets || !columns || !blocks || reinterpret_cast<const uint8_t*>(offsets + 65536) != columns)
            return false;
        const uint16_t* column = reinterpret_cast<const uint16_t*>(columns + offsets[(y << 8) + x]);
        if (level < column[0])
            return false;   // über der Spalte ist Luft
        const uint8_t* block = blocks + column[1 + level - column[0]] * 8;
        return block[7] != 0 && (block[1] & 0x3F) == 0;   // Rampen nicht: ihr Boden liegt im Block
    }

    int CreateCar(int x, int y, int z, int model, int angle)
    {
        if (!A.CarCreate || !InGame())
            return -1;
        return static_cast<int16_t>(reinterpret_cast<int32_t(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t)>(
            A.CarCreate)(x, y, z, model, angle & 1023, 0));
    }

    int SpawnCar(int model, int angle)
    {
        float x, y, z;
        int pedAngle;
        if (!A.CarCreate || !PlayerFoot(x, y, z, pedAngle))
            return -1;
        // Zwei Blöcke neben der Figur, Höhe wie in der Missionsdatei: Block, auf dessen Deckel der Boden liegt
        return CreateCar((int)(x / 64) + 2, (int)(y / 64), (int)(z / 64) + 1, model, angle);
    }

    bool Explode(float x, float y, float z)
    {
        const int idx = LocalPlayerIndex();
        if (idx < 0 || !A.Explode || !InGame())
            return false;
        // Auslöser = Spieler (wie bei seinen Raketen): Punkte und Fahndung gehen an ihn
        reinterpret_cast<Explode_t>(A.Explode)((int32_t)(x * 65536), (int32_t)(y * 65536), (int32_t)(z * 65536), idx);
        return true;
    }

    // Absturz beim Zerstören eines Löschfahrzeugs mit laufendem Wasserwerfer (Spielerbericht, Brandbombe): das Spiel löscht
    // das Turm-Objekt hier ohne die Prüfung auf -1, die es an der anderen Stelle (1.0.0.1: 0x42CCD5) macht. Das Stück
    // macht dasselbe wie das Original, ruft ObjectDelete aber nur mit gültiger Nummer; das push bleibt für den Stapel.
    bool GuardTurretDelete()
    {
        static bool s_done = false;
        if (s_done)
            return true;
        if (!s_supported || !A.TurretDelete || !A.ObjectDeleteFn)
            return false;
        const uint8_t* site = reinterpret_cast<const uint8_t*>(A.TurretDelete);
        int32_t rel;
        memcpy(&rel, site + 6, 4);
        // mov r16,[edi+d8] (66 8B 47/4F d8) / push eax|ecx / call ObjectDelete
        const uint8_t reg = (site[2] >> 3) & 7;
        if (site[0] != 0x66 || site[1] != 0x8B || (site[2] & 0xC7) != 0x47 || reg > 1 || site[4] != 0x50 + reg ||
            site[5] != 0xE8 || A.TurretDelete + 10 + rel != A.ObjectDeleteFn)
            return false;
        uint8_t* stub = AllocStub(32);
        if (!stub)
            return false;
        Emitter e{ stub };
        e.Bytes(site, 5);                                           // mov r16,[edi+Turm] / push r32
        e.Byte(0x66); e.Byte(0x83); e.Byte(0xF8 + reg); e.Byte(0xFF); // cmp r16,-1
        e.Byte(0x74); e.Byte(0x05);                                 // je: nicht löschen
        e.Byte(0xE8); e.Rel32(A.ObjectDeleteFn);
        e.Byte(0xE9); e.Rel32(A.TurretDelete + 10);
        s_done = PatchJump(A.TurretDelete, 0xE9, stub, 10);
        return s_done;
    }

    bool ShowPickupMessage(const wchar_t* text)
    {
        if (!A.ShowMessage || !InGame() || !text || !*text)
            return false;
        // Das Spiel kopiert den Text; die Namen sind ASCII, sonst UTF-8 wie die Texte des R2P-Pakets
        static char buf[128];
        if (!WideCharToMultiByte(CP_UTF8, 0, text, -1, buf, sizeof(buf), nullptr, nullptr))
            return false;
        reinterpret_cast<void(__cdecl*)(const char*, int32_t)>(A.ShowMessage)(buf, 0);
        return true;
    }

    // Wurf einer Brandbombe wie ein Schuss für die Auslöser: GUN_TRIG (Art 0x1A) feuert, wenn die Spielfigur zu Fuß in
    // seinem Umkreis schießt, GUN_SCREEN_TRIG (0x1B), wenn sein Ort dabei im Bild ist (1.0.0.1: 0x490D91 prüft das
    // Schuss-Merkmal der Figur +0x41 und eine Waffe in der Hand). Ein Wurf setzt beides nicht: in Liberty City 1,
    // Mission 4, ging es erst weiter, wenn man auf die Leiche des Bruders schoss. Wie bei einem Schuss wird ein scharfer
    // Auslöser (1) dieser Art auf 0 gesetzt; das Spiel führt ihn dann aus (Umkreis wie dort: x - r .. x + r).
    int TriggerGunTriggers()
    {
        constexpr int32_t kGunTrig = 0x1A, kGunScreenTrig = 0x1B;
        float x, y, z;
        int angle;
        const int p = LocalPlayerIndex();
        if (!A.Triggers || p < 0 || !PlayerFoot(x, y, z, angle))
            return 0;
        const int bx = (int)(x / 64), by = (int)(y / 64);
        // Sichtbereich: Kamera - 0x14 (links, rechts, oben, unten in Weltpixeln)
        const int32_t* view = A.Camera ? reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(&CameraOf(p)) - 0x14) : nullptr;
        int fired = 0;
        for (int t = 0; t < 210; ++t)
        {
            uint8_t* e = reinterpret_cast<uint8_t*>(A.Triggers + t * L.TriggerSize);
            int32_t& state = *reinterpret_cast<int32_t*>(e);
            const int32_t kind = *reinterpret_cast<const int32_t*>(e + 4);
            if (state != 1 || (kind != kGunTrig && kind != kGunScreenTrig))
                continue;
            const int tx = e[0x10], ty = e[0x11];
            bool hit;
            if (kind == kGunTrig)
            {
                int32_t r;
                memcpy(&r, e + L.TriggerRadius, 4);
                hit = std::abs(bx - tx) <= r && std::abs(by - ty) <= r;
            }
            else
            {
                const int32_t px = tx * 64 + 32, py = ty * 64 + 32;
                hit = view && px >= view[0] && px <= view[1] && py >= view[2] && py <= view[3];
            }
            if (hit)
            {
                state = 0;
                ++fired;
                LOG("Brandbombe: %s %d bei (%d, %d) ausgelöst wie durch einen Schuss", kind == kGunTrig ? "GUN_TRIG" : "GUN_SCREEN_TRIG",
                    t, tx, ty);
            }
        }
        return fired;
    }

    bool SetExplosionCallback(void (*cb)(float x, float y))
    {
        s_explosionCb = cb;
        static bool s_tried = false;
        if (s_tried || !s_supported || !A.Explode)
            return s_explode != nullptr;
        s_tried = true;
        if (A.ExplodeThunk)
        {
            // London: alle Aufrufe laufen über einen Sprung-Thunk
            s_explode = reinterpret_cast<Explode_t>(A.Explode);
            if (!Redirect(A.ExplodeThunk, 0xE9, A.Explode, reinterpret_cast<void*>(&ExplodeHook)))
                s_explode = nullptr;
            return s_explode != nullptr;
        }
        // 1.0.0.1 und Classics: über 20 Aufrufer, deshalb den Anfang der Funktion in ein Sprungstück auslagern
        uint8_t* stub = hooks::BytesMatch(A.Explode, A.ExplodeProlog, A.ExplodeLen) ? AllocStub(16) : nullptr;
        if (!stub)
            return false;
        Emitter e{ stub };
        e.Bytes(A.ExplodeProlog, A.ExplodeLen);
        e.Byte(0xE9); e.Rel32(A.Explode + A.ExplodeLen);
        s_explode = reinterpret_cast<Explode_t>(stub);
        if (!PatchJump(A.Explode, 0xE9, reinterpret_cast<const uint8_t*>(&ExplodeHook), A.ExplodeLen))
            s_explode = nullptr;
        return s_explode != nullptr;
    }

    bool GetFeedback(Feedback& out)
    {
        out = Feedback();
        Player p;
        if (!PlayerPedStruct() || !GetPlayer(p))
            return false;
        out.x = p.x;
        out.y = p.y;
        out.onFoot = p.ctrlType == 2;
        out.health = IsPlayerDead() ? 0 : PlayerHealth();
        out.shots = s_shots;
        out.weapon = s_shotWeapon;
        if (p.ctrlType == 0 && A.CarDamage)
        {
            const int idx = *reinterpret_cast<int*>(A.LocalPlayer);
            const int car = *reinterpret_cast<int*>(A.PlayerObject + idx * L.PlayerStride) & 0xFFFF;
            if (car < 400)
            {
                out.car = car;
                out.carDamage = *reinterpret_cast<uint8_t*>(A.CarDamage + car * A.CarStride);
            }
        }
        return true;
    }

    // Fortschritt: dieselben Zahlen, die das Spiel in seiner eigenen Pausenanzeige der Reihe nach einblendet
    bool GetProgress(Progress& out)
    {
        out = Progress();
        if (!InGame() || !A.TargetScore || !A.ScriptObjects || !A.PlayerScore)
            return false;
        const int player = *reinterpret_cast<int*>(A.LocalPlayer);
        if (player < 0 || player > 3)
            return false;
        // -1 = das Level führt diese Zahl nicht
        const auto total = [](uintptr_t at) { return std::max(0, *reinterpret_cast<int32_t*>(at)); };
        // Erreicht = Startwert minus Stand des Zählers
        const auto done = [](uintptr_t at) {
            const int32_t slot = *reinterpret_cast<int32_t*>(at);
            if (slot < 0 || slot >= 2000)
                return 0;
            int32_t value[2];
            memcpy(value, reinterpret_cast<const uint8_t*>(A.ScriptObjects + slot * L.ScriptObjSize + 4), sizeof(value));
            return std::max(0, value[1] - value[0]);
        };
        const uintptr_t po = player * L.PlayerStride;
        out.score = *reinterpret_cast<int32_t*>(A.PlayerScore + po);
        out.target = total(A.TargetScore);
        out.missionsTotal = total(A.MissionsTotal);
        out.missionsDone = done(A.MissionsCounter);
        out.secretsTotal = total(A.SecretsTotal);
        out.secretsFound = done(A.SecretsCounter);
        out.lives = *reinterpret_cast<uint8_t*>(A.PlayerLives + po);
        out.multiplier = *reinterpret_cast<int16_t*>(A.PlayerMultiplier + po);
        return true;
    }

    bool EnableBurnPause()
    {
        // cmp word ptr [esi+Flammen],-1 / je ... (Sprungweite je Version verschieden)
        const uint8_t expect[] = { 0x66, 0x83, 0x7E, static_cast<uint8_t>(L.PedFlames), 0xFF, 0x74 };
        if (!s_supported || !A.BurnDamage || !hooks::BytesMatch(A.BurnDamage, expect, sizeof(expect)))
            return false;
        uint8_t* stub = AllocStub(16);
        if (!stub)
            return false;
        Emitter e{ stub };
        e.Bytes(expect, 5);                             // cmp word ptr [esi+Flammen],0FFFFh
        e.Byte(0x74); e.Byte(0x06);                     // je fertig
        e.Byte(0x3B); e.Byte(0x35);                     // cmp esi,[s_noBurnPed]
        e.Dword(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&s_noBurnPed)));
        e.Byte(0xC3);                                   // fertig: ret
        return PatchJump(A.BurnDamage, 0xE8, stub, 5);
    }

    // DEAD_ARRESTED (scheitern, wenn die Spielfigur tot oder verhaftet ist) fragt die Lebensenergie des Spielerobjekts ab,
    // und die meldet eine brennende Figur als tot (1.0.0.1: 0x474F20 prüft die Flammen der Figur): im Original stirbt sie
    // ja sicher. Mit dem Löschen am Boden überlebt man das Feuer, ein Amoklauf oder eine Mission war dann aber schon beim
    // Anzünden gescheitert. Hier zählt die brennende Spielfigur deshalb als lebend, solange sie Lebensenergie hat und
    // nicht im Sterben liegt; stirbt sie im Feuer, sieht DEAD_ARRESTED das wie gewohnt.
    static int __cdecl DeadArrestedHealthHook(int obj)
    {
        const int health = reinterpret_cast<int(__cdecl*)(int)>(A.ObjectHealth)(obj);
        if (static_cast<int16_t>(health) != 0)
            return health;
        uint8_t* ped = PlayerPedStruct();
        int32_t type, handle;
        if (!ped || PedFlames(ped) < 0 || !ScriptObjectHandle(static_cast<int16_t>(obj), type, handle) || handle < 0 ||
            handle >= addr::PedCount || A.PedStruct + handle * L.PedStride != reinterpret_cast<uintptr_t>(ped))
            return health;
        const int32_t pose = *reinterpret_cast<const int32_t*>(ped + L.PedPose);
        const int left = static_cast<int8_t>(ped[L.PedHealth]);
        if (pose == 5 || pose == 0x17 || pose == 0x18 || left <= 0)
            return health;
        return left;
    }

    bool EnableBurningAlive()
    {
        if (!s_supported || !Redirect(A.DeadArrestedHealthCall, 0xE8, A.ObjectHealth, reinterpret_cast<void*>(&DeadArrestedHealthHook)))
            return false;
        return true;
    }

    // ---- Fahndung ----
    // Verfolgung der eigenen Figur (0..3) bzw. -1, solange die Polizei noch nicht reagiert hat
    static int OwnChase(int player)
    {
        const int16_t ped = *reinterpret_cast<const int16_t*>(A.PlayerPedId + player * L.PlayerStride);
        for (int i = 0; i < 4; ++i)
            if (*reinterpret_cast<const int16_t*>(A.Chases + i * 44 + 8) == ped)
                return i;
        return -1;
    }

    bool WantedAvailable() { return s_supported && A.WantedCheck[0] && A.PlayerPedId && A.Chases && A.ChaseUnits; }

    bool GetWanted(int& level, int& points)
    {
        const int idx = LocalPlayerIndex();
        if (idx < 0 || !WantedAvailable() || !InGame())
            return false;
        level = *reinterpret_cast<const int32_t*>(A.WantedLevel + idx * L.PlayerStride);
        points = *reinterpret_cast<const int16_t*>(A.WantedPoints + idx * L.PlayerStride);
        return true;
    }

    bool ChasedWithin(float blocks)
    {
        const int idx = LocalPlayerIndex();
        int type = -1;
        if (idx < 0 || !WantedAvailable() || !InGame())
            return false;
        const GtaPos* own = ControlledPos(idx, type);
        const int chase = OwnChase(idx);
        if (!own || chase < 0)
            return false;
        for (int u = 0; u < 4; ++u)
        {
            const uint8_t* unit = reinterpret_cast<const uint8_t*>(A.ChaseUnits + u * 58);
            if (*reinterpret_cast<const int16_t*>(unit + 2) <= 0 || *reinterpret_cast<const int16_t*>(unit + 0x0A) != chase)
                continue;
            const int count = std::min<int>(static_cast<int8_t>(unit[0x37]), (0x34 - 0x0C) / 2);
            for (int i = 0; i < count; ++i)
            {
                const int16_t id = *reinterpret_cast<const int16_t*>(unit + 0x0C + i * 2);
                if (id < 0 || id > 0x80)
                    continue;
                const uint8_t* ki = reinterpret_cast<const uint8_t*(__cdecl*)(int)>(A.KiGet)(id);
                const uintptr_t car = ki ? *reinterpret_cast<const uintptr_t*>(ki + A.KiCar) : 0;
                if (car < A.Cars || car >= A.Cars + 400 * A.CarStride || (car - A.Cars) % A.CarStride)
                    continue;
                const GtaPos& p = *reinterpret_cast<const GtaPos*>(car + A.CarPos);
                const float dx = (p.x - own->x) / 4194304.0f, dy = (p.y - own->y) / 4194304.0f;
                if (dx * dx + dy * dy <= blocks * blocks)
                    return true;
            }
        }
        return false;
    }

    bool LowerWanted()
    {
        // Punkte, ab denen die Stufen 1 bis 4 gelten, je WantedCheck
        static const int16_t kFrom[3][4] = { { 151, 251, 351, 501 }, { 101, 201, 251, 376 }, { 101, 176, 251, 351 } };
        int level = 0, points = 0;
        if (!GetWanted(level, points) || level < 1 || level > 4)
            return false;
        const int idx = LocalPlayerIndex(), number = *reinterpret_cast<const int32_t*>(A.LevelNumber);
        const int city = number == 1 || number == 2 ? 0 : number == 102 || number == 103 ? 1 : 2;
        const int target = level - 1, chase = OwnChase(idx);
        *reinterpret_cast<int16_t*>(A.WantedPoints + idx * L.PlayerStride) = target > 0 ? kFrom[city][target - 1] : 0;
        if (chase >= 0)
            reinterpret_cast<void(__cdecl*)(int, int)>(A.WantedCheck[city])(
                *reinterpret_cast<const int16_t*>(A.PlayerPedId + idx * L.PlayerStride), chase);
        else
            *reinterpret_cast<int32_t*>(A.WantedLevel + idx * L.PlayerStride) = target;
        LOG("Fahndung: Stufe %d -> %d (Abschnitt %d, Verfolgung %d, Punkte %d -> %d)", level,
            *reinterpret_cast<const int32_t*>(A.WantedLevel + idx * L.PlayerStride), number, chase, points,
            *reinterpret_cast<const int16_t*>(A.WantedPoints + idx * L.PlayerStride));
        return true;
    }

    // ---- Panzerturm ----
    static constexpr int kTankModel = 37;
    static int s_turretAim = -1;

    bool TurretAvailable() { return s_supported && A.CarTurret && A.Cars && A.CarUpdate && A.CarUpdateCall; }

    bool PlayerInTank()
    {
        int car = -1, model = -1;
        return TurretAvailable() && PlayerCar(car, model) && model == kTankModel;
    }

    void AimTurret(int angle)
    {
        s_turretAim = angle >= 0 && TurretAvailable() && HookCarUpdate() ? angle & 1023 : -1;
    }

    // Vor der Fahrphysik des eigenen Panzers: Turm ein Stück zum Ziel drehen, so schnell wie das Spiel selbst
    static void TurretTick(uint8_t* car)
    {
        if (s_turretAim < 0)
            return;
        int own = -1, model = -1;
        if (!PlayerCar(own, model) || model != kTankModel || car != CarBase(own))
            return;
        int16_t& turret = *reinterpret_cast<int16_t*>(car + A.CarTurret);
        const int want = s_turretAim - *reinterpret_cast<const int16_t*>(car + A.CarAngle);
        const int turn = ((want - turret + 512) & 1023) - 512;
        turret = static_cast<int16_t>((turret + std::clamp(turn, -0x20, 0x20)) & 1023);
    }

    // ---- Drive-by ----
    // Nach GTA London (1969: 0x484580, 1961: 0x484E50): eine Kopie der Spielfigur steht an der Fahrertür, schaut
    // 45 Grad schräg nach vorn und feuert ihre Waffe ab. Munition, Treffer und Punkte laufen dadurch wie bei Schüssen
    // zu Fuß. Wie in London schießt man auch aus Panzer und Löschfahrzeug, nicht aber aus dem Hubschrauber des Mods.
    // Richtungen im Spiel: Winkel w zeigt nach (sin w, cos w) - so fliegen Kugeln (0x4249F1) und fahren Autos; die
    // Seite (cos w, -sin w) ist von der Fahrtrichtung aus links. Die Tür (int16 +0x26 je Modell, längs +0x24) liegt in
    // den US-Städten links (positiv). London schaut mit Winkel - 0x80 nach vorn rechts, das passt nur zur Tür rechts
    // (Rechtslenker) - von links ging jeder Schuss quer durch die eigene Motorhaube. Hier schaut die Kopie deshalb
    // immer von der Tür weg nach außen.
    // Das Spiel meldet die Feuertaste nur beim Drücken und Loslassen (Paketbit 8); solange sie gehalten ist, feuert
    // der Mod im Fahrzeug-Update weiter, sobald die Nachladezeit der Waffe (vom Schuss der Kopie) abgelaufen ist.
    // London nimmt dieselbe Routine statt der eigenen: Die schießt nur einmal je Tastendruck und beginnt 2 Pixel weiter
    // innen als die Tür - beim Motorrad (Tür bei -10) noch in dessen Umriss, jeder Schuss beschädigte es um 5 Prozent.
    static bool s_driveBy = false, s_driveByHeld = false;
    static int s_driveByWait = 0;   // Spieltakte bis zum nächsten Schuss
    static unsigned s_driveByLevel = 0;

    // Fahrzeug, in dem der lokale Spieler sitzt, sonst -1
    static int PlayerCar()
    {
        const int p = LocalPlayerIndex();
        if (p < 0 || *reinterpret_cast<const int*>(A.PlayerCtrl + p * L.PlayerStride) != 0)
            return -1;
        const int car = *reinterpret_cast<const int*>(A.PlayerObject + p * L.PlayerStride) & 0xFFFF;
        return car < 400 ? car : -1;
    }

    static void DriveBy()
    {
        uint8_t* ped = PlayerPedStruct();
        const int car = PlayerCar();
        if (!ped || car < 0 || car == s_modCar || s_driveByWait > 0)
            return;
        const uint8_t* c = CarBase(car);
        const int32_t weapon = *reinterpret_cast<const int32_t*>(ped + L.PedWeapon);
        if (weapon < 1 || weapon > 4)
            return;

        alignas(8) uint8_t copy[512];
        memcpy(copy, ped, L.PedStride);
        // Sinus über 1024 Schritte je Umdrehung, 65536 = 1 (wie die Tabellen des Spiels, 1.0.0.1: 0x50E198)
        const int a = *reinterpret_cast<const int16_t*>(c + A.CarAngle) & 1023;
        const double r = a * (2 * 3.14159265358979 / 1024);
        const int32_t s = (int32_t)std::lround(std::sin(r) * 65536), co = (int32_t)std::lround(std::cos(r) * 65536);
        const int32_t along = *reinterpret_cast<const int16_t*>(c + A.CarSize);
        const int32_t door = *reinterpret_cast<const int16_t*>(c + A.CarSize + 2);
        const int32_t side = door >= 0 ? door + 4 : door - 4;   // etwas vor der Tür, London: 2
        const GtaPos& from = CarGtaPos(car);
        int32_t* pos = reinterpret_cast<int32_t*>(copy + L.PedPos);
        pos[0] = from.x + co * side + s * along;
        pos[1] = from.y - s * side + co * along;
        pos[2] = from.z;
        const int look = side >= 0 ? a + 0x80 : a - 0x80;
        *reinterpret_cast<int16_t*>(copy + L.PedAngleOfs) = static_cast<int16_t>(look & 1023);
        copy[L.PedHealth] = 100;
        copy[L.PedCanFire] = 1;
        *reinterpret_cast<int16_t*>(copy + L.PedFireWait) = 0;
        reinterpret_cast<void(__cdecl*)(uint8_t*)>(A.PedFire)(copy);
        s_driveByWait = std::max<int>(1, *reinterpret_cast<const int16_t*>(copy + L.PedFireWait));
    }

    // Aus dem Fahrzeug-Update, einmal je Spieltakt für das Fahrzeug des Spielers: gehaltene Feuertaste
    static void DriveByCarTick(const uint8_t* car)
    {
        if (!s_driveBy)
            return;
        if (s_driveByLevel != s_levelLoads)
        {
            s_driveByLevel = s_levelLoads;   // neuer Level: keine Taste von vorher mitnehmen
            s_driveByHeld = false;
            s_driveByWait = 0;
        }
        const int own = PlayerCar();
        if (own < 0 || car != CarBase(own))
            return;
        if (s_driveByWait > 0)
            --s_driveByWait;
        if (s_driveByHeld)
            DriveBy();
    }

    static void __cdecl VehicleFireHook(int fire)
    {
        s_driveByHeld = fire != 0;
        if (!s_driveBy)
        {
            reinterpret_cast<void(__cdecl*)(int)>(A.VehicleFire)(fire);
            return;
        }
        if (fire)
            DriveBy();
        // Londons eigenen Drive-by für diesen Aufruf abschalten, sonst schießt man doppelt
        int32_t* own[2] = { A.DriveByFlag ? reinterpret_cast<int32_t*>(A.DriveByFlag) : nullptr, nullptr };
        const int car = PlayerCar();
        if (A.DriveByCar >= 0 && car >= 0)
            own[1] = reinterpret_cast<int32_t*>(CarBase(car) + A.DriveByCar);
        int32_t before[2] = {};
        for (int i = 0; i < 2; ++i)
            if (own[i])
            {
                before[i] = *own[i];
                *own[i] = 0;
            }
        reinterpret_cast<void(__cdecl*)(int)>(A.VehicleFire)(fire);
        for (int i = 0; i < 2; ++i)
            if (own[i])
                *own[i] = before[i];
    }

    // Debug: dieselbe Kopie zu Fuß, an der Figur, 45 Grad schräg zu ihrer Blickrichtung
    bool DebugDriveByShot()
    {
        uint8_t* ped = PlayerPedStruct();
        if (!ped || !A.PedFire || !InGame())
            return false;
        alignas(8) uint8_t copy[512];
        memcpy(copy, ped, L.PedStride);
        const int a = *reinterpret_cast<const int16_t*>(ped + L.PedAngleOfs) & 1023;
        *reinterpret_cast<int16_t*>(copy + L.PedAngleOfs) = static_cast<int16_t>((a - 0x80) & 1023);
        copy[L.PedHealth] = 100;
        copy[L.PedCanFire] = 1;
        *reinterpret_cast<int16_t*>(copy + L.PedFireWait) = 0;
        reinterpret_cast<void(__cdecl*)(uint8_t*)>(A.PedFire)(copy);
        LOG("Debug: Schuss aus Kopie (Waffe %d, Nachladen %d)", *reinterpret_cast<const int32_t*>(ped + L.PedWeapon),
            *reinterpret_cast<const int16_t*>(copy + L.PedFireWait));
        return true;
    }

    // Classics: Feuer-Zweig der Eingabe, ebx = Eingabepaket (Bit 0x200000: Feuer gedrückt)
    static void __cdecl InlineFireHook(uint32_t packet)
    {
        s_driveByHeld = (packet & 0x200000) != 0;
        if (s_driveByHeld && s_driveBy)
            DriveBy();
    }

    static bool HookInlineFire()
    {
        // mov edi,ebx / mov byte ptr [esp+10h],0 - im Stück liegt die Rücksprungadresse darüber, also [esp+14h]
        static const uint8_t kSite[] = { 0x8B, 0xFB, 0xC6, 0x44, 0x24, 0x10, 0x00 };
        if (!hooks::BytesMatch(A.DriveByInline, kSite, sizeof(kSite)))
            return false;
        uint8_t* stub = AllocStub(32);
        if (!stub)
            return false;
        Emitter e{ stub };
        e.Byte(0x9C);                                               // pushfd
        e.Byte(0x60);                                               // pushad
        e.Byte(0x53);                                               // push ebx
        e.Byte(0xE8); e.Rel32(reinterpret_cast<uintptr_t>(&InlineFireHook));
        e.Byte(0x83); e.Byte(0xC4); e.Byte(0x04);                   // add esp,4
        e.Byte(0x61);                                               // popad
        e.Byte(0x9D);                                               // popfd
        e.Byte(0x8B); e.Byte(0xFB);                                 // mov edi,ebx
        e.Byte(0xC6); e.Byte(0x44); e.Byte(0x24); e.Byte(0x14); e.Byte(0x00);   // mov byte ptr [esp+14h],0
        e.Byte(0xC3);                                               // ret
        return PatchJump(A.DriveByInline, 0xE8, stub, sizeof(kSite));
    }

    bool DriveByAvailable()
    {
        return s_supported && (A.DriveByInline || (A.VehicleFire && A.VehicleFireCall)) && A.PedFire && A.Cars && A.PlayerCtrl &&
               A.PlayerObject;
    }

    bool SetDriveBy(bool on)
    {
        static bool s_hooked = false;
        if (!DriveByAvailable())
            return false;
        if (on && !s_hooked)
        {
            if (A.DriveByInline ? !HookInlineFire()
                                : !Redirect(A.VehicleFireCall, 0xE8, A.VehicleFire, reinterpret_cast<void*>(&VehicleFireHook)))
                return false;
            s_hooked = true;
            // Dauerfeuer bei gehaltener Taste; ohne Fahrzeug-Update bleibt es bei einem Schuss je Druck
            if (!A.CarUpdate || !HookCarUpdate())
                LOG("Drive-by: Fahrzeug-Update nicht eingehängt - nur ein Schuss je Tastendruck");
        }
        s_driveBy = on;
        if (!on)
            s_driveByHeld = false;
        return true;
    }

    void SetPlayerBurnPaused(bool paused)
    {
        const int idx = paused ? PlayerPed() : -1;
        s_noBurnPed = idx >= 0 ? reinterpret_cast<const uint8_t*>(A.PedStruct + idx * L.PedStride) : nullptr;
    }

    bool IsPlayerDead()
    {
        const uint8_t* ped = PlayerPedStruct();
        const int32_t pose = ped ? *reinterpret_cast<const int32_t*>(ped + L.PedPose) : 0;
        return !ped || static_cast<int8_t>(ped[L.PedHealth]) <= 0 || pose == 5 || pose == 0x15 || pose == 0x17;
    }

    bool GetPlayerPedAngle(int& angle)
    {
        const int ped = s_supported ? PlayerPed() : -1;
        if (ped < 0)
            return false;
        angle = *reinterpret_cast<int16_t*>(A.PedAngle + ped * L.PedStride) & 1023;
        return true;
    }

    void ShowPlayerPose(int anim, int angle)
    {
        const int idx = s_supported && A.PedSprite ? PlayerPed() : -1;
        if (idx < 0)
            return;
        uint8_t* ped = reinterpret_cast<uint8_t*>(A.PedStruct + idx * L.PedStride);
        int16_t& current = *reinterpret_cast<int16_t*>(ped + L.PedAnim);
        const int16_t keep = current;
        if (anim >= 0)
            current = static_cast<int16_t>(anim);
        if (angle >= 0)
            *reinterpret_cast<int16_t*>(ped + L.PedAngleOfs) = static_cast<int16_t>(angle & 1023);
        reinterpret_cast<void(__cdecl*)(uint8_t*)>(A.PedSprite)(ped);
        current = keep;
    }

    int JumpKeyScancode()
    {
        return s_supported && A.KeyScancodes ? *reinterpret_cast<int*>(A.KeyScancodes + 4 * 4) : 0;
    }

    bool IgnitePlayer()
    {
        const int idx = PlayerPed();
        if (!InGame() || idx < 0 || !A.ObjectCreate)
            return false;
        uint8_t* ped = reinterpret_cast<uint8_t*>(A.PedStruct + idx * L.PedStride);
        if (PedFlames(ped) > 0)
            return false;
        // wie 0x41CB30: Flammen etwas unterhalb der Figur erzeugen und an ihr festmachen
        const int32_t x = *reinterpret_cast<int32_t*>(ped + L.PedPos);
        const int32_t y = *reinterpret_cast<int32_t*>(ped + L.PedPos + 4);
        const int32_t z = *reinterpret_cast<int32_t*>(ped + L.PedPos + 8);
        using Create = int(__cdecl*)(int32_t, int32_t, int32_t, int, int, int);
        const int16_t h = static_cast<int16_t>(reinterpret_cast<Create>(A.ObjectCreate)(
            x, y, z - 0x10000, addr::ObjFlames, *reinterpret_cast<int16_t*>(ped + L.PedId), 2));
        if (h <= 0)
            return false;
        PedFlames(ped) = h;
        return true;
    }

    void SetPlayerPedAngle(int angle)
    {
        const int ped = s_supported ? PlayerPed() : -1;
        if (ped >= 0)
            *reinterpret_cast<int16_t*>(A.PedAngle + ped * L.PedStride) = (int16_t)(angle & 1023);
    }

    void SetPreRenderCallback(void (*cb)()) { s_preRender = cb; }
    void SetPlayerFireAngle(int angle) { s_fireAngle = angle; }

    // Ende der Kameraführung (call ViewRect) einmal umbiegen; Kamerasteuerung, Kippkamera und Sichtoptionen teilen es
    static bool HookViewRect()
    {
        static bool s_hooked = false;
        if (!s_hooked)
            s_hooked = A.ViewRectCall ? Redirect(A.ViewRectCall, 0xE8, A.ViewRect, reinterpret_cast<void*>(&ViewRectHook))
                                      : Redirect(A.CameraGetCall, 0xE8, A.CameraGet, reinterpret_cast<void*>(&CameraGetHook));
        return s_hooked;
    }

    bool SetCameraFilter(void (*filter)(const CameraView* view, float& dx, float& dy))
    {
        if (!s_supported || !A.Camera)
            return false;
        if (!HookViewRect())
            return false;
        s_cameraFilter = filter;
        return true;
    }

    bool GetCameraView(CameraView& out)
    {
        if (!InGame() || !A.Camera)
            return false;
        const int idx = *reinterpret_cast<int*>(A.LocalPlayer);
        return idx >= 0 && idx <= 3 && MakeView(idx, out);
    }

    bool OverrideRenderCamera(float centerX, float centerY, float shrink, float& used)
    {
        RestoreRenderCamera();
        used = 1;
        if (!s_supported || !A.Camera || !HaveViewRect())
            return false;
        const int idx = *reinterpret_cast<int*>(A.LocalPlayer);
        if (idx < 0 || idx > 3)
            return false;
        CameraData& cam = CameraOf(idx);
        if (cam.focal <= 0 || cam.zoom <= 0)
            return false;
        s_savedCam.active = true;
        s_savedCam.player = idx;
        s_savedCam.x = cam.x;
        s_savedCam.y = cam.y;
        s_savedCam.focal = cam.focal;
        s_savedCam.zoom = cam.zoom;
        // focal bestimmt den Maßstab beim Zeichnen, zoom den Sichtbereich (ViewRect: (h + 384) * 160 / zoom)
        shrink = std::clamp(shrink, 1.0f, 4.0f);
        cam.focal = std::max(1, (int)std::lround(cam.focal / shrink));
        cam.zoom = std::max(1, (int)std::lround(cam.zoom / shrink));
        used = (float)s_savedCam.focal / cam.focal;
        cam.x = std::clamp((int)std::lround(centerX), 0, 0x3FFF);
        cam.y = std::clamp((int)std::lround(centerY), 0, 0x3FFF);
        if (!s_inViewRect)
            CallViewRect(idx);
        return true;
    }

    bool SetViewOptions(float viewRectScale, int vehicleHeight, int vehicleZoom, int footHeight, int footZoom)
    {
        if (!s_supported || !A.Camera || !HaveViewRect() || !A.PlayerCtrl)
            return false;
        if (!HookViewRect())
            return false;
        s_viewRectScale = std::clamp(viewRectScale, 1.0f, 3.0f);
        s_vehicleHeight = std::clamp(vehicleHeight, 0, 716);
        s_vehicleZoom = std::clamp(vehicleZoom, 0, 500);
        s_footHeight = std::clamp(footHeight, 0, 716);
        s_footZoom = std::clamp(footZoom, 0, 500);
        return true;
    }

    bool SetCameraOverride(void (*cb)())
    {
        if (!s_supported || !A.Camera || !HaveViewRect())
            return false;
        if (!HookViewRect())
            return false;
        s_cameraOverride = cb;
        return true;
    }

    void SetBeforeHudCallback(void (*cb)()) { s_beforeHud = cb; }
    void SetHudDrawer(void (*draw)(void (*drawHud)())) { s_hudDrawer = draw; }
    bool TiltCameraAvailable() { return s_supported && A.DrawBits && A.Camera && HaveViewRect(); }

    bool CanRedirectHud()
    {
        return s_supported && A.DrawBits && A.DrawSetRows && A.DrawSetTarget && A.ViewWidth && A.ViewHeight && A.ViewCenterX &&
               A.ViewCenterY && A.ViewZoom;
    }

    // Was BeginHudLayer verstellt hat
    static struct
    {
        bool active = false;
        uint8_t* bits;
        int width, height, viewWidth, viewHeight, centerX, centerY, zoom;
    } s_hudLayer;

    static void SetDrawTarget(uint8_t* bits, int pitch, int width, int height)
    {
        reinterpret_cast<void(__cdecl*)(uint8_t*, int, int)>(A.DrawSetRows)(bits, pitch, height);
        reinterpret_cast<void(__cdecl*)(int, int, uint8_t*)>(A.DrawSetTarget)(width, height, bits);
        *reinterpret_cast<uint8_t**>(A.DrawBits) = bits;
        *reinterpret_cast<int*>(A.DrawWidth) = width;
        *reinterpret_cast<int*>(A.DrawHeight) = height;
    }

    bool BeginHudLayer(uint8_t* bits, int width, int height, int factor)
    {
        DrawBuffer real;
        if (!CanRedirectHud() || s_hudLayer.active || factor < 2 || !bits || !GetDrawBuffer(real))
            return false;
        int& viewW = *reinterpret_cast<int*>(A.ViewWidth);
        int& viewH = *reinterpret_cast<int*>(A.ViewHeight);
        int& centerX = *reinterpret_cast<int*>(A.ViewCenterX);
        int& centerY = *reinterpret_cast<int*>(A.ViewCenterY);
        int& zoom = *reinterpret_cast<int*>(A.ViewZoom);
        s_hudLayer = { true, real.bits, real.width, real.height, viewW, viewH, centerX, centerY, zoom };

        SetDrawTarget(bits, real.pitch, width, height);
        viewW = (viewW + factor - 1) / factor;
        viewH = (viewH + factor - 1) / factor;
        centerX /= factor;
        centerY /= factor;
        zoom /= factor; // Weltpunkte (z.B. Pfeile über Zielen) rücken im kleinen Bild entsprechend zur Mitte
        return true;
    }

    void EndHudLayer()
    {
        if (!s_hudLayer.active)
            return;
        s_hudLayer.active = false;
        SetDrawTarget(s_hudLayer.bits, *reinterpret_cast<int*>(A.DrawPitch), s_hudLayer.width, s_hudLayer.height);
        *reinterpret_cast<int*>(A.ViewWidth) = s_hudLayer.viewWidth;
        *reinterpret_cast<int*>(A.ViewHeight) = s_hudLayer.viewHeight;
        *reinterpret_cast<int*>(A.ViewCenterX) = s_hudLayer.centerX;
        *reinterpret_cast<int*>(A.ViewCenterY) = s_hudLayer.centerY;
        *reinterpret_cast<int*>(A.ViewZoom) = s_hudLayer.zoom;
    }

    bool GetDrawBuffer(DrawBuffer& out)
    {
        if (!s_supported || !A.DrawBits)
            return false;
        out.bits = *reinterpret_cast<uint8_t**>(A.DrawBits);
        out.pitch = *reinterpret_cast<int*>(A.DrawPitch);
        out.bytesPerPixel = *reinterpret_cast<uint8_t*>(A.DrawBytes);
        out.width = *reinterpret_cast<int*>(A.DrawWidth);
        out.height = *reinterpret_cast<int*>(A.DrawHeight);
        return out.bits && out.width > 0 && out.width <= 8192 && out.height > 0 && out.height <= 8192 &&
               out.bytesPerPixel >= 1 && out.pitch >= out.width * out.bytesPerPixel;
    }

    bool PlayerScreenPos(float& x, float& y)
    {
        if (!InGame() || !A.Camera)
            return false;
        const int idx = *reinterpret_cast<int*>(A.LocalPlayer);
        int type = -1;
        const GtaPos* p = ControlledPos(idx, type);
        if (!p || type > 2)
            return false;
        const CameraData& cam = CameraOf(idx);
        const float depth = cam.height + p->z / 65536.0f;
        if (depth <= 0 || cam.focal <= 0)
            return false;
        const float k = cam.focal / depth;
        x = cam.centerX + (p->x / 65536.0f - cam.x) * k;
        y = cam.centerY + (p->y / 65536.0f - cam.y) * k * (cam.squash ? 5.0f / 6.0f : 1.0f);
        return true;
    }

    bool PixelsPerTexel(float& x, float& y)
    {
        if (!InGame() || !A.Camera)
            return false;
        const int idx = *reinterpret_cast<int*>(A.LocalPlayer);
        int type = -1;
        const GtaPos* p = ControlledPos(idx, type);
        const CameraData& cam = CameraOf(idx);
        // Tiefe wächst nach unten, ein Feld ist 64 Weltpunkte und 64 Texturpunkte breit
        const float depth = cam.height + (p && type <= 2 ? p->z / 65536.0f : 4 * 64.0f);
        if (depth <= 0 || cam.focal <= 0)
            return false;
        x = cam.focal / depth;
        y = x * (cam.squash ? 5.0f / 6.0f : 1.0f);
        return true;
    }

    int PlayerCharacter()
    {
        const int idx = s_supported && A.PlayerCharacter ? *reinterpret_cast<int*>(A.LocalPlayer) : -1;
        if (idx < 0 || idx > 3)
            return -1;
        return *reinterpret_cast<uint8_t*>(A.PlayerCharacter + idx * L.PlayerStride);
    }

    int PlayerDefaultRemap()
    {
        const int idx = s_supported ? *reinterpret_cast<int*>(A.LocalPlayer) : -1;
        const int character = PlayerCharacter();
        if (idx < 0 || idx > 3 || character < 0 || character > 7 || !A.CharacterColors || !A.ColorToRemap)
            return -1;
        const uint8_t color = *reinterpret_cast<uint8_t*>(A.CharacterColors + character * 4 + idx);
        return *reinterpret_cast<uint8_t*>(A.ColorToRemap + color);
    }

    bool GetPlayerPedRemap(int& remap)
    {
        const int ped = s_supported && A.PedRemap ? PlayerPed() : -1;
        if (ped < 0)
            return false;
        remap = *reinterpret_cast<uint8_t*>(A.PedRemap + ped * L.PedStride);
        return true;
    }

    void SetPlayerPedRemap(int remap)
    {
        const int ped = s_supported && A.PedRemap && A.PedDrawRemap ? PlayerPed() : -1;
        if (ped < 0 || remap < 0 || remap > 63)
            return;
        *reinterpret_cast<uint8_t*>(A.PedRemap + ped * L.PedStride) = (uint8_t)remap;
        *reinterpret_cast<uint8_t*>(A.PedDrawRemap + ped * L.PedStride) = (uint8_t)remap;
    }

    std::string MapFile()
    {
        EnterCriticalSection(&s_mapLock);
        std::string p = s_mapPath;
        LeaveCriticalSection(&s_mapLock);
        return p;
    }

    unsigned MapGeneration() { return s_mapGen; }

    bool IsLondon() { return s_supported && A.London; }

    void SetStyleChooser(std::wstring (*choose)(const std::wstring& file)) { s_chooseStyle = choose; }

    std::wstring StyleFile()
    {
        EnterCriticalSection(&s_mapLock);
        std::wstring p = s_styleUsed;
        LeaveCriticalSection(&s_mapLock);
        return p;
    }

    std::string MissionFile()
    {
        EnterCriticalSection(&s_mapLock);
        std::string p = s_missionPath;
        LeaveCriticalSection(&s_mapLock);
        return p;
    }

    bool ScriptObjectLines(std::vector<int>& lines)
    {
        lines.clear();
        if (!s_supported || !A.ScriptObjSlot)
            return false;
        // Zeilennummer -> Platz in der Objekttabelle, unbenutzte Zeilen sind 0 (der erste Platz fällt dadurch weg)
        const int16_t* map = reinterpret_cast<const int16_t*>(A.ScriptObjSlot);
        for (int line = 0; line < 32768; ++line)
            if (map[line] > 0 && map[line] < 2000)
                lines.push_back(line);
        return !lines.empty();
    }

    bool ScriptObjectHandle(int line, int32_t& type, int32_t& handle)
    {
        if (!s_supported || !A.ScriptObjSlot || !A.ScriptObjects || line < 0 || line >= 32768 || !InGame())
            return false;
        // Unbenutzte Zeilen verweisen auf Platz 0, der gehört aber der Zeile 0 (in Vice City ein Telefon)
        const int16_t slot = *reinterpret_cast<const int16_t*>(A.ScriptObjSlot + line * 2);
        if (slot < 0 || slot >= 2000 || (slot == 0 && line != 0))
            return false;
        const uint8_t* o = reinterpret_cast<const uint8_t*>(A.ScriptObjects + slot * L.ScriptObjSize);
        memcpy(&type, o, 4);
        memcpy(&handle, o + 4, 4);
        return true;
    }

    bool ScriptTrigger(int line, int& kind, int& state, float& x, float& y)
    {
        int32_t type, handle;
        if (!A.Triggers || !ScriptObjectHandle(line, type, handle) || handle < 0 || handle >= 210)
            return false;
        const uint8_t* e = reinterpret_cast<const uint8_t*>(A.Triggers + handle * L.TriggerSize);
        memcpy(&state, e, 4);
        memcpy(&kind, e + 4, 4);
        x = e[0x10] + 0.5f;
        y = e[0x11] + 0.5f;
        return true;
    }

    bool ScriptCarPos(int line, float& x, float& y)
    {
        constexpr int32_t kObjCar = 0;   // PARKED, auch nach PARKED_ON aus FUTURECAR
        int32_t type, handle;
        if (!A.Cars || !ScriptObjectHandle(line, type, handle) || type != kObjCar || handle < 0 || handle >= 400)
            return false;
        if (A.CarDamage && *reinterpret_cast<const uint8_t*>(A.CarDamage + handle * A.CarStride) >= 100)
            return false;
        const GtaPos& p = CarGtaPos(handle);
        x = p.x / 4194304.0f;
        y = p.y / 4194304.0f;
        return x >= 0 && x < 256 && y >= 0 && y < 256;
    }

    unsigned LevelLoads() { return s_levelLoads; }

    // ---- Spielregeln ([Gameplay]) ----

    namespace
    {
        // Befehlsnummern = Reihenfolge der Namenstabelle 0x4C26B8
        enum : uint16_t
        {
            CmdSurvive = 4, CmdDonowt = 17, CmdDisable = 18, CmdEnable = 19, CmdDecCount = 20,
            CmdLockDoor = 27, CmdUnlockDoor = 28, CmdArrowOff = 36, CmdKillObj = 43, CmdKillCar = 50,
            CmdDummyOff = 63, CmdDoorOn = 70, CmdDoorOff = 71, CmdCloseDoor = 74, CmdKillPed = 79,
            CmdBankAlarmOff = 81, CmdCancelBriefing = 91, CmdKillProcess = 96, CmdKillSideProc = 98,
            CmdPowerupOff = 100, CmdKillSpecProc = 101, CmdScoreCheck = 102, CmdIsGoalDead = 105,
            CmdMobileBrief = 111, CmdMessageBrief = 116, CmdDropWantedLevel = 119, CmdIncCount = 127,
            CmdKickStart = 89, CmdCompare = 128, CmdReset = 129, CmdKeepThisProc = 130, CmdDeadArrested = 132,
            CmdStopFrenzy = 134, CmdKfCancelBriefing = 138, CmdKfCancelGeneral = 140,
            CmdResetWithBriefs = 145, CmdRedArrowOff = 146,
            CmdAnswer = 2, CmdMPhone = 16, CmdPedOn = 31, CmdMissionEnd = 45, CmdBrief = 15, CmdSpeechBrief = 110,
            CmdPBrief = 37, CmdPBriefTimed = 68, CmdFrenzyBrief = 135, CmdKfBriefTimed = 137, CmdKfBriefGeneral = 139,
        };
        // Objekttypen in der Objekttabelle (= Index der Namenstabelle 0x4C2580 minus 4)
        constexpr int32_t kObjMPhones = 34, kObjPhoneToggle = 39, kObjMissionCounter = 66;
        constexpr int32_t kBriefMissionFailed = 2501; // "MISSION FEHLGESCHLAGEN!"
        constexpr int32_t kRetryWait = 30;            // Frames (~1 s), damit die Meldungen nacheinander kommen
        constexpr DWORD   kRetryTimeout = 180000;

        // Befehle, mit denen die Skripte nach einem Fehlschlag aufräumen und warten, bevor sie die Mission
        // neu aufbauen. Alles andere (ARROW, PARKED_ON, POWERUP_ON ...) beendet die Wartephase, damit
        // SURVIVE als Missionsziel ("überlebe 60 Sekunden") nie verkürzt wird.
        bool IsCleanupCommand(uint16_t c)
        {
            switch (c)
            {
            case CmdSurvive: case CmdDonowt: case CmdDisable: case CmdEnable: case CmdDecCount:
            case CmdLockDoor: case CmdUnlockDoor: case CmdArrowOff: case CmdKillObj: case CmdKillCar:
            case CmdDummyOff: case CmdDoorOn: case CmdDoorOff: case CmdCloseDoor: case CmdKillPed:
            case CmdBankAlarmOff: case CmdCancelBriefing: case CmdKillProcess: case CmdKillSideProc:
            case CmdPowerupOff: case CmdKillSpecProc: case CmdScoreCheck: case CmdIsGoalDead:
            case CmdMobileBrief: case CmdMessageBrief: case CmdDropWantedLevel: case CmdIncCount:
            case CmdCompare: case CmdReset: case CmdKeepThisProc: case CmdDeadArrested:
            case CmdStopFrenzy: case CmdKfCancelBriefing: case CmdKfCancelGeneral:
            case CmdResetWithBriefs: case CmdRedArrowOff:
                return true;
            default:
                return false;
            }
        }

        DWORD s_failedAt[addr::ScriptProcs] = {}; // "MISSION FEHLGESCHLAGEN" je Skriptprozess, 0 = normal
        int   s_failedCount = 0;

        // Telefone klingeln nur, wenn ein Prozess frisch auf ANSWER oder MPHONE kommt (Zustand 1; MPHONE außerdem nur, solange
        // PhoneRinging aus ist). Ein geladener Stand steht schon dahinter: Das Telefon blieb still, bis man sich so weit
        // entfernte, dass MPHONE von vorn begann. Nach dem Laden bekommt jeder Prozess, der als Erstes einen dieser Befehle
        // ausführt, wieder den frischen Einstieg.
        bool s_ringRefresh[addr::ScriptProcs] = {};
        // Wer um die Telefone herumläuft, macht ihre Gruppe wieder scharf, während sie noch klingelt: Sie wartet dann auf
        // das Ende des Klingelns. Nach dem Laden klingelt aber erst einmal nichts, und die Gruppe startete einen zweiten
        // Prozess für dieselben Telefone. Darum bleibt PhoneRinging an, bis der geladene MPHONE an der Reihe ist.
        bool s_ringHold = false;

        void RefreshRinging(int proc, uint32_t command)
        {
            s_ringRefresh[proc] = false;
            if (command == CmdMPhone && s_ringHold)
            {
                s_ringHold = false;
                *reinterpret_cast<uint8_t*>(A.PhoneRinging) = 0;
            }
            if (command == CmdAnswer || command == CmdMPhone)
            {
                *reinterpret_cast<int16_t*>(A.ScriptState + proc * 2) = 1;
                LOG("Spielstand: Telefon von Prozess %d klingelt wieder (%s)", proc, command == CmdAnswer ? "ANSWER" : "MPHONE");
            }
        }

        // Objekt aus der Zeile <line> von mission.ini: +0 Typ, +4 Wert (Zähler) bzw. Handle (Telefon)
        uint8_t* ScriptObject(int line)
        {
            if (line < 0 || line >= 32768)
                return nullptr;
            const int16_t slot = *reinterpret_cast<int16_t*>(A.ScriptObjSlot + line * 2);
            if (slot < 0 || slot >= 2000)
                return nullptr;
            return reinterpret_cast<uint8_t*>(A.ScriptObjects + slot * L.ScriptObjSize);
        }
        int32_t* ObjectValue(int line)
        {
            uint8_t* o = ScriptObject(line);
            return o ? reinterpret_cast<int32_t*>(o + 4) : nullptr;
        }

        // Telefongruppe (MPHONE): Wer abhebt, dessen Telefon setzt das Spiel dauerhaft auf Handle -1 (0x4776F4)
        // und es klingelt nie wieder. Außerdem zählt die Mission ihren Zähler "noch zu haben" herunter und wandelt
        // ihre "künftigen" Objekte um (PARKED_ON macht aus FUTURECAR ein Auto und überschreibt Modell und Typ).
        // Für einen neuen Versuch sichern wir beim Abheben die ganze Objekttabelle und stellen nach dem Fehlschlag
        // Zähler, umgewandelte Objekte und das Telefon wieder her.
        constexpr int32_t kObjCounter = 12;
        constexpr DWORD   kGroupWindow = 5000;       // so lange nach dem Abheben gilt ein DISABLE als die eigene Telefongruppe
        constexpr DWORD   kOtherGroupWait = 3000;    // so lange nach einer fremden Telefongruppe auf die eigene warten
        constexpr int     kTriggerSlots = 210;
        constexpr int32_t kTriggerOff = 4;           // Zustand eines Auslösers nach DISABLE
        struct PhoneGroup { int line = -1, count = 0, proc = -1; int32_t handles[8] = {}; };
        // Eine Telefonmission vom Abheben, bis das Skript ihre Telefongruppe wieder einschaltet. Liberty City tut das
        // nach jeder Mission, San Andreas erst am Ende einer Kette aus mehreren Missionen: dort meldet jeder Teil
        // MISSION_END, und ein gescheiterter Teil führt direkt zum nächsten.
        struct MissionLog
        {
            bool active = false, failed = false, succeeded = false;
            DWORD startTick = 0;
            int phoneLine = -1;
            int32_t phoneHandle = -1;
            int slots = 0;                   // Anzahl gesicherter Objekte
            std::vector<uint8_t> start;      // Objekttabelle beim Abheben
            std::vector<int> groups;         // Telefongruppen (MPHONES/PHONE_TOGG), die das Skript beim Abheben abschaltet
            std::vector<int> paid;           // Zeilen, die in diesem Versuch schon Punkte ausgezahlt haben
            std::vector<int> counted;        // MISSION_COUNTER, die ein geschaffter Teil heruntergezählt hat (je Mal einer)
            int multiplierGained = 0;        // MISSION_END: der Multiplikator steigt jedes Mal um 1
            int16_t multiplier = 1;          // Multiplikator beim Abheben
            bool armed[kTriggerSlots] = {};  // Auslöser, die beim Abheben schon scharf waren: nicht von dieser Mission
            bool foreign[addr::ScriptProcs] = {}; // Prozesse, die nicht zur Mission gehören (Auftrag aus einem Auto ...)
            DWORD otherGroupTick = 0;        // das Skript hat eine andere Telefongruppe eingeschaltet (0 = nicht)
            int otherGroup = -1;
        };
        PhoneGroup s_phones;
        MissionLog s_mission;

        uint8_t* ObjectSlot(int slot) { return reinterpret_cast<uint8_t*>(A.ScriptObjects + slot * L.ScriptObjSize); }
        int32_t SlotType(const uint8_t* entry) { int32_t t; memcpy(&t, entry, 4); return t; }

        // Höchster belegter Platz der Objekttabelle (Zeilennummer -> Platz, unbenutzte Zeilen sind 0)
        int ObjectSlotCount()
        {
            int top = -1;
            const int16_t* map = reinterpret_cast<const int16_t*>(A.ScriptObjSlot);
            for (int line = 0; line < 32768; ++line)
                if (map[line] > top && map[line] < 2000)
                    top = map[line];
            return top + 1;
        }

        void WatchPhones(const uint8_t* line, int proc)
        {
            s_phones.line = Field(line, FObj);
            s_phones.proc = proc;
            s_phones.count = std::min<int>(std::max<int>(Field(line, FFail), 0), 8);
            for (int k = 0; k < s_phones.count; ++k)
            {
                const int32_t* v = ObjectValue(s_phones.line + k);
                s_phones.handles[k] = v ? *v : -1;
            }
        }

        int16_t* CurrentMultiplier()
        {
            const int p = *reinterpret_cast<int*>(A.LocalPlayer);
            return A.PlayerMultiplier && p >= 0 && p <= 3 ? reinterpret_cast<int16_t*>(A.PlayerMultiplier + p * L.PlayerStride) : nullptr;
        }

        // Gehört der Prozess zur laufenden Telefonmission? Neben ihr kann ein anderer Auftrag laufen (Auto mit Auftrag):
        // Seine Erfolge bleiben bei einem neuen Versuch stehen. Den Prozess hat entweder ein Auslöser gestartet - dann
        // zählt, ob den erst diese Mission scharf geschaltet hat -, oder KICKSTART: dann gilt, was für den Auftraggeber
        // gilt (der neue Prozess bekommt den ersten freien Platz ab 4, 1.0.0.1: 0x472E39).
        void TrackLineage(uint32_t command, const uint8_t* line, int proc)
        {
            if (A.ProcTrigger)
            {
                const int t = *reinterpret_cast<const int16_t*>(A.ProcTrigger + proc * 2);
                if (t >= 0 && t < kTriggerSlots && proc >= 4)
                    s_mission.foreign[proc] = s_mission.armed[t];
            }
            if (command == CmdEnable && !s_mission.foreign[proc])
            {
                const int32_t* t = ObjectValue(Field(line, FObj));
                if (t && *t >= 0 && *t < kTriggerSlots)
                    s_mission.armed[*t] = false;
            }
            if (command == CmdKickStart)
                for (int i = 4; i < addr::ScriptProcs; ++i)
                    if (!*reinterpret_cast<const int16_t*>(A.ScriptActive + i * 2))
                    {
                        s_mission.foreign[i] = s_mission.foreign[proc];
                        break;
                    }
        }

        void CheckAnswered()
        {
            for (int k = 0; k < s_phones.count; ++k)
            {
                const int32_t* v = ObjectValue(s_phones.line + k);
                if (!v || s_phones.handles[k] == -1 || *v != -1)
                    continue;
                s_mission = MissionLog();
                s_mission.active = true;
                s_mission.startTick = GetTickCount();
                s_mission.phoneLine = s_phones.line + k;
                s_mission.phoneHandle = s_phones.handles[k];
                s_mission.slots = ObjectSlotCount();
                s_mission.start.assign(ObjectSlot(0), ObjectSlot(0) + s_mission.slots * L.ScriptObjSize);
                s_mission.multiplier = CurrentMultiplier() ? *CurrentMultiplier() : 1;
                for (int t = 0; A.Triggers && t < kTriggerSlots; ++t)
                    s_mission.armed[t] = *reinterpret_cast<const int32_t*>(A.Triggers + t * L.TriggerSize) != kTriggerOff;
                // Was beim Abheben schon läuft, gehört nicht dazu - außer dem Prozess, der abgehoben hat (bemerkt wird es
                // erst beim nächsten Befehl, den oft schon ein anderer Prozess ausführt)
                for (int i = 0; i < addr::ScriptProcs; ++i)
                    s_mission.foreign[i] = i != s_phones.proc;
                const int own = A.ProcTrigger && s_phones.proc >= 0 ? *reinterpret_cast<const int16_t*>(A.ProcTrigger + s_phones.proc * 2) : -1;
                if (own >= 0 && own < kTriggerSlots)
                    s_mission.armed[own] = false;   // die Telefongruppe selbst
                s_phones.line = -1;
                LOG("Telefon aus Zeile %d abgenommen - Missionsstand (%d Objekte) für einen neuen Versuch gemerkt",
                    s_mission.phoneLine, s_mission.slots);
                return;
            }
        }

        // Gibt das Skript nach dem Fehlschlag die Telefongruppe wieder frei (ENABLE auf MPHONES/PHONE_TOGG), steht
        // die gescheiterte Mission wieder zur Wahl, als wäre sie nie angenommen worden. Das geschieht genau dort,
        // bevor das Skript prüft, welche Missionen noch zu haben sind (Liberty City: COMPARE auf 548..551).
        // Die Aufräumbefehle davor sind je Mission verschieden (die dritte in Liberty City setzt erst Power-ups).
        void RestoreMission()
        {
            if (ObjectSlotCount() != s_mission.slots)
            {
                LOG("Gemerkter Missionsstand verworfen (anderes Level)");
                s_mission = MissionLog();
                return;
            }
            // Umgewandelte Objekte wieder in den Ausgangszustand (z.B. FUTURECAR mit Modell statt Auto-Handle)
            int converted = 0;
            for (int i = 0; i < s_mission.slots; ++i)
            {
                if (SlotType(ObjectSlot(i)) == SlotType(&s_mission.start[i * L.ScriptObjSize]))
                    continue;
                memcpy(ObjectSlot(i), &s_mission.start[i * L.ScriptObjSize], L.ScriptObjSize);
                ++converted;
            }
            // Zähler auf den Stand vor der Mission
            int counters = 0;
            for (int i = 0; i < s_mission.slots; ++i)
            {
                uint8_t* entry = ObjectSlot(i);
                const uint8_t* before = &s_mission.start[i * L.ScriptObjSize];
                if (SlotType(entry) == kObjCounter && SlotType(before) == kObjCounter && memcmp(entry + 4, before + 4, 4) != 0)
                {
                    memcpy(entry + 4, before + 4, 4);
                    ++counters;
                }
            }
            // Geschaffte Teile einer Kette zählen erst, wenn sie beim neuen Versuch wieder geschafft sind: Missionszähler
            // zurück (er zählt von <data> herunter) und die Multiplikatoren von MISSION_END wieder weg. Sonst standen am
            // Ende 14 von 13 Missionen in der Auswertung.
            int missions = 0;
            for (int line : s_mission.counted)
            {
                uint8_t* entry = ScriptObject(line);
                int32_t left, all;
                if (!entry || SlotType(entry) != kObjMissionCounter)
                    continue;
                memcpy(&left, entry + 4, 4);
                memcpy(&all, entry + 8, 4);
                if (left >= all)
                    continue;
                ++left;
                memcpy(entry + 4, &left, 4);
                ++missions;
            }
            if (int16_t* multiplier = s_mission.multiplierGained ? CurrentMultiplier() : nullptr)
            {
                // Hat eine Verhaftung ihn inzwischen halbiert, nicht noch tiefer
                const int now = *multiplier;
                const int back = std::max({ now - s_mission.multiplierGained, std::min<int>(now, s_mission.multiplier), 1 });
                LOG("Geschaffte Teile der Kette zählen neu: %d Missionen, Multiplikator %d -> %d", missions, now, back);
                *multiplier = static_cast<int16_t>(back);
            }
            int32_t* phone = ObjectValue(s_mission.phoneLine);
            if (phone && *phone == -1)
                *phone = s_mission.phoneHandle;
            // Belohnungen, die der gescheiterte Versuch schon gezahlt hat, gibt es kein zweites Mal
            for (int index : s_mission.paid)
            {
                uint8_t* paid = LineAt(index);
                LOG("Belohnung aus Zeile %d (%d Punkte) wird beim neuen Versuch nicht noch einmal gezahlt", index, (int)Field(paid, FScore));
                Field(paid, FScore) = 0;
            }
            LOG("Neuer Versuch möglich: Telefon aus Zeile %d klingelt wieder, %d Objekte und %d Zähler zurückgesetzt",
                s_mission.phoneLine, converted, counters);
            s_mission = MissionLog();
        }

        // Belohnungen mitten in einer Mission (z.B. STEAL mit 5000 Punkten, Liberty City Mission 3) sollen bei einem
        // neuen Versuch nicht noch einmal fließen. Ob eine Zeile gezahlt hat, zeigt der Punktestand: er ist um mindestens
        // ihren <score> gestiegen, wenn ihr Prozess zur nächsten Zeile weitergeht (der Multiplikator erhöht nur).
        int     s_procLine[addr::ScriptProcs] = {};   // zuletzt ausgeführte Zeile je Prozess (+1, 0 = keine)
        int32_t s_procScore[addr::ScriptProcs] = {};  // Punktestand, als der Prozess dort ankam

        int32_t CurrentScore()
        {
            const int p = *reinterpret_cast<int*>(A.LocalPlayer);
            return A.PlayerScore && p >= 0 && p <= 3 ? *reinterpret_cast<int32_t*>(A.PlayerScore + p * L.PlayerStride) : 0;
        }

        // Befehle, deren <score> eine Textnummer ist
        bool IsTextCommand(uint16_t c)
        {
            switch (c)
            {
            case CmdBrief: case CmdSpeechBrief: case CmdMobileBrief: case CmdMessageBrief: case CmdPBrief:
            case CmdPBriefTimed: case CmdFrenzyBrief: case CmdKfBriefTimed: case CmdKfBriefGeneral:
                return true;
            default:
                return false;
            }
        }

        void TrackRewards(int proc, const uint8_t* line)
        {
            if (!A.ScriptLines || reinterpret_cast<uintptr_t>(line) < A.ScriptLines)
                return;
            const int index = (int)((reinterpret_cast<uintptr_t>(line) - A.ScriptLines) / L.LineSize);
            if (index >= 5000 || index + 1 == s_procLine[proc])
                return;
            const int32_t score = CurrentScore();
            const int prev = s_procLine[proc] - 1;
            if (prev >= 0 && s_mission.active)
            {
                const uint8_t* left = LineAt(prev);
                if (Field(left, FScore) > 0 && !IsTextCommand(LineCommand(left)) && score - s_procScore[proc] >= Field(left, FScore) &&
                    std::find(s_mission.paid.begin(), s_mission.paid.end(), prev) == s_mission.paid.end())
                    s_mission.paid.push_back(prev);
            }
            s_procLine[proc] = index + 1;
            s_procScore[proc] = score;
        }

        // Ende der Wartephase nach einem Fehlschlag; der gemerkte Missionsstand bleibt bis zur Freigabe erhalten
        void FinishFailure(int proc)
        {
            s_failedAt[proc] = 0;
        }

        bool s_quickRetry = false;
        void (*s_scriptEvent)(ScriptEvent event, int value) = nullptr;

        // Objekt einer Telefongruppe (MPHONES/PHONE_TOGG) aus der Zeile <line>
        bool IsPhoneGroup(int line)
        {
            const uint8_t* o = ScriptObject(line);
            const int32_t type = o ? SlotType(o) : -1;
            return type == kObjMPhones || type == kObjPhoneToggle;
        }

        // Die eigene Telefongruppe ist wieder frei: Mission bzw. Kette vorbei. Gab es einen Fehlschlag, klingelt das
        // Telefon mit schnellem neuen Versuch wieder, sonst wird (nach einem geschafften Teil) automatisch gespeichert.
        void EndMission()
        {
            if (s_mission.failed && s_quickRetry)
            {
                RestoreMission();
                return;
            }
            const bool save = s_mission.succeeded;
            LOG("Telefonmission vorbei (%s)", s_mission.failed ? "mit Fehlschlag" : save ? "geschafft" : "ohne Ergebnis");
            s_mission = MissionLog();
            if (save && s_scriptEvent)
                s_scriptEvent(ScriptEvent::MissionEnd, 0);
        }

        // Start eines Levels. Das Skript richtet ihn über mehrere Sekunden ein, mit einem Befehl je Prozess und
        // Bild: die Folge hinter STARTUP legt Waffen aus und schaltet Tore, Schranken und Auslöser (130 bis 190
        // Befehle, 6 bis 8 Sekunden), ein zweiter Prozess stellt die Autokräne auf. Wer vorher einen Spielstand
        // lädt, ersetzt diese Prozesse durch die gespeicherten, und der Rest der Einrichtung fällt aus: Bombenläden
        // und Schranken bleiben zu (ihre Tore schaltet erst DOOR_ON ein), Waffen und Kräne fehlen.
        // Eingerichtet ist der Level, sobald jeder Prozess, der seit dem Start solche Befehle ausgeführt hat,
        // beendet ist oder seit zwei Sekunden keinen mehr ausführt.
        constexpr int kSetupMinTicks = 60, kSetupQuietTicks = 46, kSetupMaxTicks = 500;
        constexpr int kSetupNoStartup = 150;        // Level ohne STARTUP (Mehrspieler-Karten): so lange abwarten
        unsigned s_setupLevel = ~0u;
        int  s_setupTick = 0;                       // Durchläufe des Skripts seit dem Levelstart
        int  s_setupLastProc = addr::ScriptProcs;
        int  s_setupSeen[addr::ScriptProcs] = {};   // Durchlauf des letzten Einrichtungsbefehls je Prozess, 0 = keiner
        bool s_setupStartup = false, s_setupDone = false;

        bool IsSetupCommand(uint32_t c)
        {
            switch (c)
            {
            case 8: case 11:            // DUMMYON, MAKEOBJ
            case CmdDisable: case CmdEnable:
            case 22:                    // CRANE
            case CmdLockDoor: case CmdUnlockDoor:
            case 30: case 31: case 33:  // DROP_ON, PED_ON, CAR_ON
            case 47: case 59: case 60:  // START_MODEL, MODEL_FUTURE, STARTUP
            case CmdDummyOff: case 64:  // POWERUP_ON
            case 66: case 67:           // CHANGE_BLOCK, CHANGE_TYPE
            case CmdDoorOn: case CmdDoorOff: case 73: case CmdCloseDoor:
            case 83: case 88: case 89:  // DUMMY_DRIVE_ON, PARKED_ON, KICKSTART
            case CmdPowerupOff: case 112: case 117: case 121:   // PIXEL_CAR_ON, PARKED_PIXELS_ON, HELL_ON
            case CmdKeepThisProc:
                return true;
            default:
                return false;
            }
        }

        void TrackSetup(uint32_t command, int proc)
        {
            if (s_setupLevel != s_levelLoads)
            {
                s_setupLevel = s_levelLoads;
                s_setupTick = 0;
                s_setupLastProc = addr::ScriptProcs;
                memset(s_setupSeen, 0, sizeof(s_setupSeen));
                s_setupStartup = s_setupDone = false;
            }
            if (s_setupDone)
                return;
            if (proc <= s_setupLastProc)    // die Prozesse kommen je Durchlauf in aufsteigender Folge dran
                ++s_setupTick;
            s_setupLastProc = proc;
            if (IsSetupCommand(command))
            {
                s_setupSeen[proc] = s_setupTick;
                s_setupStartup |= command == 60;
            }
        }

        // Mehr Zeit für Missionen (missiontimers.cpp ordnet zu, was verlängert wird). Den Wert in <data> liest der
        // Befehl nur beim ersten Ausführen: P_BRIEF_TIMED die angezeigten Sekunden, KF_BRIEF_TIMED die Zeit des
        // Amoklaufs (mal 25 in den Spieler), SURVIVE kopiert die Bilder nach <fail> und zählt dort herunter, LOCATE,
        // STEAL und GOTO setzen ihren Prozesszustand auf Bilder + 5 (int16), ANSWER auf Klingeltöne + 10 (ein Ton alle
        // 50 Bilder, also 2 Sekunden je Ton). <data> wird nur für diesen einen Aufruf
        // erhöht und beim nächsten Befehl wieder zurückgesetzt, so bleibt die Skriptzeile (auch im Spielstand) unverändert.
        const std::vector<uint8_t>* s_timerMarks = nullptr;
        int s_timerSeconds = 0;
        int32_t* s_timerField = nullptr;
        int32_t s_timerOriginal = 0;

        void RestoreTimerPatch()
        {
            if (s_timerField)
                *s_timerField = s_timerOriginal;
            s_timerField = nullptr;
        }

        void ExtendTimer(uint32_t command, uint8_t* line, int proc)
        {
            RestoreTimerPatch();
            if (!s_timerMarks || s_timerSeconds <= 0)
                return;
            const int index = (int)((reinterpret_cast<uintptr_t>(line) - A.ScriptLines) / L.LineSize);
            if (index < 0 || index >= (int)s_timerMarks->size() || !(*s_timerMarks)[index])
                return;
            int add = 0;
            if ((*s_timerMarks)[index] == TimerBrief && (command == 68 || command == 137))
                add = s_timerSeconds;
            else if ((*s_timerMarks)[index] == TimerDeadline && *reinterpret_cast<const int16_t*>(A.ScriptState + proc * 2) == 1)
            {
                if (command == CmdSurvive || command == 109 || command == 3 || command == 21)
                    add = s_timerSeconds * 25;
                else if (command == 2)
                    add = (s_timerSeconds + 1) / 2;   // aufgerundet, die Frist ist nie kürzer als die Anzeige
            }
            if (!add)
                return;
            int32_t* data = reinterpret_cast<int32_t*>(line + L.LineFields + 12);
            s_timerField = data;
            s_timerOriginal = *data;
            *data = std::min(*data + add, command == 68 ? 30000 : command == 137 ? 1300 : 32000);
            LOG("Mehr Zeit für Missionen: %s in Zeile %d von %d auf %d", (*s_timerMarks)[index] == TimerBrief ? "Countdown" : "Frist",
                index, s_timerOriginal, *data);
        }

        void __cdecl OnScriptCommand(uint32_t command, uint8_t* line)
        {
            const int proc = *reinterpret_cast<int16_t*>(A.ScriptProc);
            if (proc < 0 || proc >= addr::ScriptProcs)
                return;
            if (s_ringRefresh[proc])
                RefreshRinging(proc, command);
            TrackSetup(command, proc);
            ExtendTimer(command, line, proc);
            // Einmal je Level festhalten, dass der Hook läuft (hilft bei Fehlerberichten und neuen Spielversionen)
            static unsigned s_seenLevel = ~0u;
            if (s_seenLevel != s_levelLoads)
            {
                s_seenLevel = s_levelLoads;
                LOG("Missionsskript läuft: erster Befehl %u in Zeile %d (Prozess %d)", command,
                    (int)((reinterpret_cast<uintptr_t>(line) - A.ScriptLines) / L.LineSize), proc);
            }

            if (s_scriptEvent)
            {
                // Text der Telefon-/Pager-Ansagen steht in <score>
                switch (command)
                {
                case CmdBrief: case CmdSpeechBrief: case CmdMobileBrief: case CmdPBrief: case CmdPBriefTimed:
                case CmdFrenzyBrief: case CmdKfBriefTimed: case CmdKfBriefGeneral:
                    s_scriptEvent(ScriptEvent::Brief, Field(line, FScore));
                    break;
                default:
                    break;
                }
            }

            // Beendete Prozesse vergessen, damit ein neuer Prozess im selben Platz normal läuft
            if (s_failedCount)
            {
                s_failedCount = 0;
                for (int i = 0; i < addr::ScriptProcs; ++i)
                {
                    if (s_failedAt[i] && !*reinterpret_cast<int16_t*>(A.ScriptActive + i * 2))
                        FinishFailure(i);
                    s_failedCount += s_failedAt[i] != 0;
                }
            }

            if (s_phones.line >= 0)
                CheckAnswered();
            // Eine andere Telefongruppe ist an, die eigene kam nicht nach: Nach der letzten Kette eines Auftraggebers
            // bleibt seine Gruppe aus, und das Skript schickt zum nächsten (San Andreas 1: "Go to the phones in Sunview",
            // ENABLE 3540/3550 statt 81/82). Die Mission ist damit vorbei, ein neuer Versuch passt nicht mehr. Vice City
            // schaltet nach jeder Mission alle Gruppen nacheinander ein (27704 ff.), die eigene ein paar Bilder später -
            // darum erst nach einer Weile.
            if (s_mission.active && s_mission.otherGroupTick && GetTickCount() - s_mission.otherGroupTick > kOtherGroupWait)
            {
                LOG("Skript hat die Telefongruppe aus Zeile %d eingeschaltet, die eigene nicht - Mission bzw. Kette vorbei",
                    s_mission.otherGroup);
                s_mission.failed = false;
                EndMission();
            }
            if (s_mission.active)
                TrackLineage(command, line, proc);
            switch (command)
            {
            case CmdMPhone:
                WatchPhones(line, proc);
                break;
            case CmdDecCount:
                if (s_mission.active && !s_mission.foreign[proc])
                {
                    const uint8_t* counter = ScriptObject(Field(line, FObj));
                    if (counter && SlotType(counter) == kObjMissionCounter)
                        s_mission.counted.push_back(Field(line, FObj));
                }
                break;
            case CmdMissionEnd:
                if (s_mission.active && !s_mission.foreign[proc])
                    ++s_mission.multiplierGained;
                // Mitten in einer Telefonmission (Kette) erst speichern, wenn die Gruppe wieder frei ist
                if (s_mission.active)
                    s_mission.succeeded = true;
                else if (s_scriptEvent)
                    s_scriptEvent(ScriptEvent::MissionEnd, 0);
                break;
            case CmdMessageBrief:
                if (Field(line, FScore) == kBriefMissionFailed && s_mission.active)
                    s_mission.failed = true;
                break;
            case CmdDisable:
                // Direkt nach dem Abheben schaltet das Skript seine Telefongruppe ab; ihr ENABLE beendet die Mission
                if (s_mission.active && GetTickCount() - s_mission.startTick < kGroupWindow && IsPhoneGroup(Field(line, FObj)) &&
                    std::find(s_mission.groups.begin(), s_mission.groups.end(), Field(line, FObj)) == s_mission.groups.end())
                {
                    s_mission.groups.push_back(Field(line, FObj));
                    LOG("Telefongruppe aus Zeile %d gehört zur Mission, ihr Wiedereinschalten beendet sie", (int)Field(line, FObj));
                }
                break;
            case CmdEnable:
                if (s_mission.active && IsPhoneGroup(Field(line, FObj)))
                {
                    if (s_mission.groups.empty() ||
                        std::find(s_mission.groups.begin(), s_mission.groups.end(), Field(line, FObj)) != s_mission.groups.end())
                        EndMission();
                    else if (!s_mission.otherGroupTick)
                    {
                        s_mission.otherGroupTick = GetTickCount();
                        s_mission.otherGroup = Field(line, FObj);
                    }
                }
                break;
            default:
                break;
            }
            if (!s_quickRetry)
                return;
            TrackRewards(proc, line);

            DWORD& failedAt = s_failedAt[proc];
            if (command == CmdMessageBrief && Field(line, FScore) == kBriefMissionFailed)
            {
                if (!failedAt)
                {
                    LOG("Mission fehlgeschlagen (Skriptprozess %d) - Wartezeit bis zum neuen Versuch wird verkürzt", proc);
                    ++s_failedCount;
                }
                failedAt = GetTickCount() | 1;
                return;
            }
            if (!failedAt)
                return;
            if (!IsCleanupCommand(static_cast<uint16_t>(command)) || command == CmdDonowt || GetTickCount() - failedAt > kRetryTimeout)
            {
                FinishFailure(proc);
                return;
            }
            // SURVIVE kopiert beim ersten Durchlauf die Dauer <data> nach <fail> und zählt dort jeden Frame herunter
            if (command == CmdSurvive && *reinterpret_cast<int16_t*>(A.ScriptState + proc * 2) != 1 && Field(line, FFail) > kRetryWait)
                Field(line, FFail) = kRetryWait;
        }

    }

    bool EnableKeepMultiplier()
    {
        // 1.0.0.1: mov ax,[edi+6576BC]; shr ax,1; mov [edi+6576BC],ax  ->  "shr ax,1" (3 Byte) entfällt
        // London:  shr word ptr [edx+eax+Multiplikator],1 in einer eigenen Funktion  ->  8 Byte entfallen
        // Classics: dasselbe als shr word ptr [eax*4+Multiplikator],1
        static const uint8_t r2p[] = { 0x66, 0x8B, 0x87, 0xBC, 0x76, 0x65, 0x00, 0x66, 0xD1, 0xE8, 0x66, 0x89, 0x87, 0xBC, 0x76, 0x65, 0x00 };
        static const uint8_t shrMem[] = { 0x66, 0xD1, 0xAC, 0x02 };
        static const uint8_t shrIndex[] = { 0x66, 0xD1, 0x2C, 0x85 };
        static const uint8_t nop3[] = { 0x0F, 0x1F, 0x00 };
        static const uint8_t nop8[] = { 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 };
        if (!s_supported || !A.MultHalve)
            return false;
        if (hooks::BytesMatch(A.MultHalve - 7, r2p, sizeof(r2p)))
            return hooks::WriteMemory(reinterpret_cast<void*>(A.MultHalve), nop3, sizeof(nop3));
        if (hooks::BytesMatch(A.MultHalve, shrMem, sizeof(shrMem)) || hooks::BytesMatch(A.MultHalve, shrIndex, sizeof(shrIndex)))
            return hooks::WriteMemory(reinterpret_cast<void*>(A.MultHalve), nop8, sizeof(nop8));
        return false;
    }

    bool EnableAllCharacters()
    {
        // "call NotEnglish" durch "xor al,al" (+ 3-Byte-NOP) ersetzen: nie überspringen
        static const uint8_t patch[5] = { 0x32, 0xC0, 0x0F, 0x1F, 0x00 };
        if (!s_supported || !A.PickPrevCheck || !A.PickNextCheck || !A.NotEnglish)
            return false;
        for (uintptr_t site : { A.PickPrevCheck, A.PickNextCheck })
        {
            int32_t rel;
            memcpy(&rel, reinterpret_cast<const void*>(site + 1), 4);
            const bool original = *reinterpret_cast<const uint8_t*>(site) == 0xE8 && site + 5 + rel == A.NotEnglish;
            const bool patched = hooks::BytesMatch(site, patch, sizeof(patch));
            if (!original && !patched)
                return false;
        }
        return hooks::WriteMemory(reinterpret_cast<void*>(A.PickPrevCheck), patch, sizeof(patch)) &&
               hooks::WriteMemory(reinterpret_cast<void*>(A.PickNextCheck), patch, sizeof(patch));
    }

    // Einstieg in den Missions-Interpreter; wird einmal installiert und von schnellem neuem Versuch, Briefings
    // und Spielständen gemeinsam benutzt
    static bool EnableScriptHook()
    {
        static bool s_installed = false;
        if (s_installed)
            return true;
        if (!s_supported || !A.ScriptDispatch || !A.ScriptJumps || !A.ScriptSurvive)
            return false;
        // jmp dword ptr [Befehl*4 + ScriptJumps]: FF 24, dann 9D (ebx), B5 (esi) oder BD (edi) und die Adresse
        uint8_t dispatch[7] = { 0xFF, 0x24, static_cast<uint8_t>(0x85 | (A.ScriptCmdReg << 3)) };
        memcpy(dispatch + 3, &A.ScriptJumps, 4);
        // SURVIVE (alle Versionen): beim ersten Durchlauf ScriptState 1 -> 2 und Dauer nach <fail> (Zeile + 0x0A),
        // danach zählt <fail> jeden Frame herunter. Stichprobe: "mov ...,[ecx*2 + ScriptState]" am Anfang
        uint8_t state[4];
        memcpy(state, &A.ScriptState, 4);
        const uint8_t* survive = reinterpret_cast<const uint8_t*>(A.ScriptSurvive);
        bool stateRef = false;
        for (int i = 0; i + 4 <= 0x20 && !stateRef; ++i)
            stateRef = memcmp(survive + i, state, 4) == 0;
        if (!hooks::BytesMatch(A.ScriptDispatch, dispatch, sizeof(dispatch)) || !stateRef)
            return false;

        // Sprungstück: OnScriptCommand(Befehl, Zeile) aufrufen, alle Register und Flags erhalten, dann der Sprung
        // des Spiels
        uint8_t* stub = AllocStub(32);
        if (!stub)
            return false;
        Emitter e{ stub };
        e.Byte(0x9C); e.Byte(0x60);                 // pushfd, pushad
        e.Byte(0x50 + A.ScriptLineReg);             // push Zeile
        e.Byte(0x50 + A.ScriptCmdReg);              // push Befehl
        e.Byte(0xE8); e.Rel32(reinterpret_cast<uintptr_t>(&OnScriptCommand));
        e.Byte(0x83); e.Byte(0xC4); e.Byte(0x08);
        e.Byte(0x61); e.Byte(0x9D);
        e.Bytes(dispatch, sizeof(dispatch));
        s_installed = PatchJump(A.ScriptDispatch, 0xE9, stub, sizeof(dispatch));
        return s_installed;
    }

    bool EnableQuickRetry()
    {
        s_quickRetry = EnableScriptHook();
        return s_quickRetry;
    }

    bool SetScriptEventCallback(void (*cb)(ScriptEvent event, int value))
    {
        if (!EnableScriptHook())
            return false;
        s_scriptEvent = cb;
        return true;
    }

    bool MissionActive() { return s_mission.active; }

    // ---- Spielstände ----

    namespace
    {
        constexpr int kScriptLines = 5000, kProcBlockSize = 0x4A0, kTriggerCount = 210;
        // Plätze der Objekttabelle insgesamt (alle vier Fassungen). Über den Objekten der mission.ini legt das Skript
        // im Spiel weitere an, von Platz 1399 abwärts: KICKSTART merkt sich darin den gestarteten Prozess (+0x10),
        // KILL_SIDE_PROC beendet über die Zeile des KICKSTART genau diesen Prozess.
        constexpr int kObjectTableSlots = 1400, kSideProcOfs = 0x10;

        uint32_t Fnv(uint32_t h, const void* data, size_t n)
        {
            const uint8_t* p = static_cast<const uint8_t*>(data);
            for (size_t i = 0; i < n; ++i)
                h = (h ^ p[i]) * 16777619u;
            return h;
        }

        bool StateAddressesKnown()
        {
            return s_supported && A.ScriptLines && A.ScriptProcBlock && A.ScriptState && A.ScriptObjects && A.ScriptObjSlot &&
                   A.PlayerScore && A.PlayerMultiplier && A.PlayerLives && A.PlayerAmmo && A.PlayerArmor && A.PlayerCharacter;
        }
    }

    // Level (Abschnitt der mission.ini) an den unveränderlichen Feldern der Skriptzeilen erkennen: Befehl und
    // <obj> ändern sich im Spiel nie; so unterscheiden sich auch zwei Levels mit derselben Stadtkarte.
    // Die übrigen Felder benutzen manche Befehle als Speicher (SURVIVE zählt in <fail>, Befehl 89 schreibt
    // beim Levelstart <data> und <score>).
    uint32_t LevelHash()
    {
        if (!StateAddressesKnown())
            return 0;
        uint32_t h = Fnv(2166136261u, &A.timestamp, 4);   // auch je Spielversion verschieden
        for (int i = 0; i < kScriptLines; ++i)
        {
            // Befehl und obj (in den gepackten Zeilen die ersten sechs Byte)
            const uint8_t* line = LineAt(i);
            uint8_t key[6];
            memcpy(key, line, 2);
            memcpy(key + 2, line + L.LineFields, 4);
            h = Fnv(h, key, sizeof(key));
        }
        return h;
    }

    bool CanUseSaves() { return StateAddressesKnown() && InGame() && IsSinglePlayer(); }

    bool GetScriptCommand(int index, ScriptCommand& out)
    {
        if (!s_supported || !A.ScriptLines || index < 0 || index >= kScriptLines)
            return false;
        const uint8_t* line = LineAt(index);
        int32_t f[5];
        memcpy(f, line + L.LineFields, sizeof(f));
        out.command = LineCommand(line);
        out.obj = f[0];
        out.succ = f[1];
        out.fail = f[2];
        out.data = f[3];
        out.score = f[4];
        return true;
    }

    void SetTimerExtension(const std::vector<uint8_t>* marks, int seconds)
    {
        // Ohne den Skript-Hook gibt es nichts zu verlängern
        if (marks && seconds > 0 && !EnableScriptHook())
            marks = nullptr;
        s_timerMarks = marks;
        s_timerSeconds = seconds;
    }

    bool LevelSetUp(unsigned msSinceLevelStart)
    {
        // Ohne den Skript-Hook bleibt nur die Uhr
        if (!EnableScriptHook())
            return msSinceLevelStart >= 15000;
        if (s_setupLevel != s_levelLoads)
            return false;   // in diesem Level lief noch kein Befehl
        if (s_setupDone)
            return true;
        if (s_setupTick < kSetupMinTicks || (!s_setupStartup && s_setupTick < kSetupNoStartup))
            return false;
        if (s_setupTick < kSetupMaxTicks)
            for (int i = 0; i < addr::ScriptProcs; ++i)
                if (s_setupSeen[i] && s_setupTick - s_setupSeen[i] < kSetupQuietTicks &&
                    *reinterpret_cast<const int16_t*>(A.ScriptActive + i * 2) != 0)
                    return false;
        s_setupDone = true;
        LOG("Level eingerichtet nach %d Skript-Durchläufen", s_setupTick);
        return true;
    }

    // Tore und Schranken: ein Byte je Tor, 1 = aus. Den Schalter setzen nur DOOR_ON und DOOR_OFF des Skripts; er
    // steht in keiner der Skript-Tabellen, ein geladener Stand hätte sonst die Tore des frischen Levels.
    static uint8_t* DoorAt(int index) { return reinterpret_cast<uint8_t*>(A.Triggers + L.DoorTable + index * L.DoorSize); }

    static int DoorCount()
    {
        if (!A.Triggers)
            return 0;
        const int32_t n = *reinterpret_cast<const int32_t*>(A.Triggers + L.DoorCount);
        return n > 0 && n <= 64 ? n : 0;
    }

    static void CaptureDoors(std::vector<uint8_t>& out)
    {
        out.clear();
        for (int i = 0, n = DoorCount(); i < n; ++i)
            out.push_back(*reinterpret_cast<const int32_t*>(DoorAt(i) + L.DoorOff) != 0);
    }

    // Missionspfeil und roter Pfeil. Sie stehen in keiner Skript-Tabelle: ohne sie zeigte der Pfeil nach dem Laden
    // weiter dorthin, wohin ihn der frisch gestartete Level gesetzt hat - etwa auf das Telefon der Startmission von
    // Liberty City Kapitel 2, die im geladenen Stand längst erledigt ist. Ziele auf Fahrzeuge und Fußgänger (Typ 0
    // und 3) sind Nummern der gespeicherten Sitzung und werden nicht übernommen; ohne Angaben (ältere Stände) aus.
    static void CaptureArrows(std::vector<uint8_t>& out)
    {
        out.clear();
        if (!A.ArrowMainOn || !A.ArrowMain || !A.ArrowRedOn || !A.ArrowRed)
            return;
        for (const uintptr_t on : { A.ArrowMainOn, A.ArrowRedOn })
        {
            const uint8_t* target = reinterpret_cast<const uint8_t*>(on == A.ArrowMainOn ? A.ArrowMain : A.ArrowRed);
            const uint8_t* flag = reinterpret_cast<const uint8_t*>(on);
            out.insert(out.end(), flag, flag + 4);
            out.insert(out.end(), target, target + L.ArrowSize);
        }
    }

    static int32_t RemapArrowTarget(int32_t type, int16_t handle, const std::vector<uint8_t>& savedObjects);

    static void RestoreArrows(const std::vector<uint8_t>& in, const std::vector<uint8_t>& savedObjects)
    {
        if (!A.ArrowMainOn || !A.ArrowMain || !A.ArrowRedOn || !A.ArrowRed)
            return;
        const bool have = in.size() == 2 * (4 + (size_t)L.ArrowSize);
        int k = 0;
        for (const uintptr_t on : { A.ArrowMainOn, A.ArrowRedOn })
        {
            uint8_t* target = reinterpret_cast<uint8_t*>(on == A.ArrowMainOn ? A.ArrowMain : A.ArrowRed);
            int32_t savedOn = 0, type = -1;
            const uint8_t* saved = have ? in.data() + k * (4 + L.ArrowSize) : nullptr;
            if (saved)
            {
                memcpy(&savedOn, saved, 4);
                memcpy(&type, saved + 4, 4);
            }
            // Ziel Fahrzeug (0) oder Figur (3): die Nummer der gespeicherten Sitzung auf die jetzige umschreiben, wenn ein
            // Skriptobjekt sie hielt (die Fahrzeuge und Figuren hat RestoreGameState da schon neu aufgestellt)
            int32_t now = -1;
            if (savedOn && (type == 0 || type == 3))
            {
                int16_t old;
                memcpy(&old, saved + 4 + 4, 2);
                now = RemapArrowTarget(type, old, savedObjects);
            }
            const bool keep = savedOn && ((type != 0 && type != 3) || now >= 0);
            if (keep)
            {
                memcpy(target, saved + 4, L.ArrowSize);
                if (now >= 0)
                    *reinterpret_cast<int16_t*>(target + 4) = static_cast<int16_t>(now);
                *reinterpret_cast<int32_t*>(on) = savedOn;
            }
            else
            {
                memset(target, 0, L.ArrowSize);
                *reinterpret_cast<int32_t*>(on) = 0;
            }
            LOG("Spielstand: %s %s", k ? "roter Pfeil" : "Missionspfeil", !have ? "aus (Stand ohne Pfeil)" :
                !keep ? "aus" : now >= 0 ? "auf das neu zugeordnete Ziel" : "wie beim Speichern");
            ++k;
        }
    }

    // Wie DOOR_ON / DOOR_OFF des Spiels: nicht, solange das Tor in Bewegung ist; der Zähler geht mit
    static int RestoreDoors(const std::vector<uint8_t>& in)
    {
        int changed = 0;
        if (in.empty() || (int)in.size() != DoorCount())
            return 0;
        int32_t& on = *reinterpret_cast<int32_t*>(A.Triggers + L.DoorsOn);
        for (int i = 0; i < (int)in.size(); ++i)
        {
            const int32_t state = *reinterpret_cast<const int32_t*>(DoorAt(i) + L.DoorState);
            int32_t& off = *reinterpret_cast<int32_t*>(DoorAt(i) + L.DoorOff);
            if (state == 2 || state == 3 || (off != 0) == (in[i] != 0))
                continue;
            if (in[i])
                --on;
            else
                ++on;
            off = in[i] ? 1 : 0;
            ++changed;
        }
        return changed;
    }

    // Fahrzeuge der Skriptobjekte (PARKED, umgewandeltes FUTURECAR): Das Objekt hält nur die Nummer des Fahrzeugs.
    // Ohne ihren Ort stünde nach dem Laden die Nummer des gespeicherten Stands im Objekt, das Fahrzeug selbst aber
    // nicht mehr da - etwa der Coach der Busbomben-Mission (Liberty City), nachdem er beim Fehlschlag explodiert ist:
    // CARTRIGGER fand nichts mehr zum Einsteigen, CHECK_CAR und IS_GOAL_DEAD sahen ein fremdes oder kein Fahrzeug.
    namespace
    {
        constexpr int32_t kObjCar = 0, kObjTelephone = 7, kObjFutureCar = 29;

        struct ScriptCar
        {
            int16_t slot, line, model, angle;
            int32_t x, y, z;        // GtaPos
            uint8_t damage, pad[3];
        };
        static_assert(sizeof(ScriptCar) == 24, "Satz im Spielstand");

        bool ScriptCarsAvailable()
        {
            return A.CarScriptLine && A.CarCreate && A.Cars && A.CarDamage && A.CarPlaced && A.CarBounds && A.CarBoundsCommit;
        }

        int16_t& CarLine(int car) { return *reinterpret_cast<int16_t*>(CarBase(car) + A.CarScriptLine); }
        bool CarUsed(int car) { return car >= 0 && car < 400 && *reinterpret_cast<const int16_t*>(CarBase(car) + A.CarUsed) != -1; }
        int CarDamageOf(int car) { return *reinterpret_cast<const uint8_t*>(A.CarDamage + car * A.CarStride); }
        // Wie IS_GOAL_DEAD: weggeräumt oder Schaden 100 (Wrack)
        bool CarAlive(int car) { return CarUsed(car) && CarDamageOf(car) < 100; }

        // Zeile der mission.ini je Platz der Objekttabelle (Platz 0 lässt sich nicht zuordnen, siehe ObjectSlotCount)
        std::vector<int> SlotLines(int slots)
        {
            std::vector<int> lines(slots, -1);
            const int16_t* map = reinterpret_cast<const int16_t*>(A.ScriptObjSlot);
            for (int line = 1; line < 32768; ++line)
                if (map[line] > 0 && map[line] < slots)
                    lines[map[line]] = line;
            return lines;
        }

        int32_t ObjectCar(int slot) { int32_t car; memcpy(&car, ObjectSlot(slot) + 4, 4); return car; }
        void SetObjectCar(int slot, int32_t car) { memcpy(ObjectSlot(slot) + 4, &car, 4); }

        // Stehend an einen Ort (Weltpixel), Physik und Umriss nachziehen
        void MoveCar(int car, float x, float y, float z, int angle)
        {
            SetCarPlace(car, x, y, z, angle);
            for (uint16_t field : A.CarStop)
                if (field)
                    *reinterpret_cast<float*>(CarBase(car) + field) = 0.0f;
            SyncCar(car);
        }

        void PlaceScriptCar(int car, const ScriptCar& r)
        {
            MoveCar(car, r.x / 65536.0f, r.y / 65536.0f, r.z / 65536.0f, r.angle);
        }

        // Ein Wrack auf dem Platz (etwa der Coach, der dort explodiert ist): Ein neues Fahrzeug darin finge Feuer bzw.
        // stieße ständig mit ihm zusammen und explodierte ebenfalls. Es kommt weit weg vom Spieler in die andere Ecke
        // der Karte und darf vom Spiel weggeräumt werden (wie Verkehr; PARKED setzt dieses byte auf 0).
        int ClearSpot(const ScriptCar& r)
        {
            const float x = r.x / 65536.0f, y = r.y / 65536.0f, z = r.z / 65536.0f;
            float px = x, py = y, pz;
            int pa;
            PlayerFoot(px, py, pz, pa);
            const float fx = (px < 128 * 64 ? 240 : 15) * 64 + 32.0f, fy = (py < 128 * 64 ? 240 : 15) * 64 + 32.0f;
            int cleared = 0;
            for (int car = 0; car < 400; ++car)
            {
                if (!CarUsed(car) || CarDamageOf(car) < 100 || (CarLine(car) >= 0 && CarLine(car) != r.line))
                    continue;
                const GtaPos& p = CarGtaPos(car);
                if (std::fabs(p.x / 65536.0f - x) > 128 || std::fabs(p.y / 65536.0f - y) > 128 || std::fabs(p.z / 65536.0f - z) > 48)
                    continue;
                CarLine(car) = -1;
                CarBase(car)[A.CarScriptFlag] = 1;
                MoveCar(car, fx, fy, GroundBelow(fx, fy, 0) - 1, 0);
                ++cleared;
            }
            return cleared;
        }
    }

    static void CaptureScriptCars(std::vector<uint8_t>& out)
    {
        out.clear();
        if (!ScriptCarsAvailable())
            return;
        const int slots = ObjectSlotCount();
        const std::vector<int> lines = SlotLines(slots);
        for (int slot = 1; slot < slots; ++slot)
        {
            const int car = ObjectCar(slot);
            if (SlotType(ObjectSlot(slot)) != kObjCar || lines[slot] < 0 || !CarAlive(car) || CarLine(car) != lines[slot])
                continue;
            ScriptCar r = {};
            float x, y, z;
            int angle;
            CarPlace(car, x, y, z, angle);
            const GtaPos& p = CarGtaPos(car);
            r.slot = static_cast<int16_t>(slot);
            r.line = static_cast<int16_t>(lines[slot]);
            r.model = *reinterpret_cast<const int16_t*>(CarBase(car) + A.CarModel);
            r.angle = static_cast<int16_t>(angle);
            r.x = p.x;
            r.y = p.y;
            r.z = p.z;
            r.damage = static_cast<uint8_t>(CarDamageOf(car));
            const uint8_t* b = reinterpret_cast<const uint8_t*>(&r);
            out.insert(out.end(), b, b + sizeof(r));
        }
    }

    // Nach dem Zurückschreiben der Objekttabelle: jedes Fahrzeug-Objekt wieder mit seinem Fahrzeug verbinden.
    // haveSaved: der Stand hat die Fahrzeuge (ab Version 7); ältere nur so weit, wie die Fahrzeuge noch da sind
    static void RestoreScriptCars(const std::vector<uint8_t>& in, bool haveSaved)
    {
        if (!ScriptCarsAvailable())
            return;
        const int slots = ObjectSlotCount();
        const std::vector<int> lines = SlotLines(slots);
        std::vector<ScriptCar> saved(in.size() / sizeof(ScriptCar));
        if (!saved.empty())
            memcpy(saved.data(), in.data(), saved.size() * sizeof(ScriptCar));
        int adopted = 0, moved = 0, created = 0, detached = 0, cleared = 0;
        for (int slot = 1; slot < slots; ++slot)
        {
            const int line = lines[slot];
            if (SlotType(ObjectSlot(slot)) != kObjCar || line < 0)
                continue;
            const ScriptCar* r = nullptr;
            for (const ScriptCar& s : saved)
                if (s.slot == slot && s.line == line)
                    r = &s;
            int car = ObjectCar(slot);
            if (!r && (haveSaved || car < 0))
                continue;   // beim Speichern schon zerstört oder weggeräumt
            // Die gespeicherte Nummer gilt nur in der gespeicherten Sitzung: sonst das Fahrzeug mit dieser Zeile suchen
            // (nach einem Neustart des Levels steht es unter Umständen unter einer anderen Nummer)
            if (!CarAlive(car) || CarLine(car) != line)
                for (int other = 0; other < 400; ++other)
                    if (CarAlive(other) && CarLine(other) == line &&
                        (!r || *reinterpret_cast<const int16_t*>(CarBase(other) + A.CarModel) == r->model))
                    {
                        car = other;
                        ++adopted;
                        break;
                    }
            if (r)
            {
                if (!CarAlive(car) || CarLine(car) != line)
                {
                    // Nicht mehr da oder ein Wrack: neu aufstellen wie PARKED (Höhe: Block, auf dessen Deckel es steht)
                    cleared += ClearSpot(*r);
                    const int fresh = CreateCar(r->x >> 22, r->y >> 22, ((r->z - 1) >> 22) + 1, r->model, r->angle);
                    if (fresh < 0)
                    {
                        LOG("Spielstand: Fahrzeug %d der Zeile %d ließ sich nicht neu aufstellen", r->model, line);
                        continue;
                    }
                    car = fresh;
                    CarLine(car) = static_cast<int16_t>(line);
                    CarBase(car)[A.CarScriptFlag] = 0;
                    PlaceScriptCar(car, *r);
                    ++created;
                }
                else
                {
                    float x, y, z;
                    int angle;
                    CarPlace(car, x, y, z, angle);
                    const int turn = std::abs(((angle - r->angle) & 1023) - 512);   // 512 = gleiche Richtung
                    if (std::fabs(x - r->x / 65536.0f) > 16 || std::fabs(y - r->y / 65536.0f) > 16 ||
                        std::fabs(z - r->z / 65536.0f) > 16 || turn < 512 - 16)
                    {
                        PlaceScriptCar(car, *r);
                        ++moved;
                    }
                }
                SetCarDamage(car, r->damage);
            }
            if (car != ObjectCar(slot) && CarUsed(car) && CarLine(car) == line)
                SetObjectCar(slot, car);
        }
        // Übrige Fahrzeuge mit Zeile, deren Objekt jetzt ein anderes Fahrzeug hält (das Wrack des neu aufgestellten)
        // oder wieder auf seine Umwandlung wartet (FUTURECAR aus einer Mission nach dem Speichern): lösen. Sonst setzte
        // das Spiel beim Wegräumen den Verweis des Objekts auf -1, und CARTRIGGER reagierte auf beide.
        for (int car = 0; car < 400; ++car)
        {
            if (!CarUsed(car) || CarLine(car) < 0)
                continue;
            const int line = CarLine(car);
            const int16_t slot = *reinterpret_cast<const int16_t*>(A.ScriptObjSlot + line * 2);
            if (slot <= 0 || slot >= slots)
                continue;
            const int32_t type = SlotType(ObjectSlot(slot));
            if ((type == kObjCar && ObjectCar(slot) != car) || type == kObjFutureCar)
            {
                CarLine(car) = -1;
                ++detached;
            }
        }
        if (!saved.empty() || adopted || detached)
            LOG("Spielstand: Skriptfahrzeuge: %d gespeichert, %d neu zugeordnet, %d zurückgestellt, %d neu aufgestellt "
                "(%d Wracks vom Platz geräumt), %d gelöst", (int)saved.size(), adopted, moved, created, cleared, detached);
    }

    // Figuren der Skriptobjekte (PED_ON macht aus FUTUREPED den Typ 0x63 mit der Nummer der Figur). Auch hier hält das
    // Objekt nur die Nummer: In einem frisch gestarteten Level gab es die Figur nicht, und das Skript hielt sie für tot -
    // etwa Sonettis rechte Hand (Liberty City 1, ab einer Million Punkten), deren Tod den Level scheitern lässt.
    namespace
    {
        constexpr int32_t kObjFuturePed = 24, kObjPed = 0x63;
        constexpr int kMaxPeds = 1000;   // Schutzgrenze für Nummern aus dem Spielstand

        struct ScriptPed
        {
            int16_t slot, line;
            int32_t x, y, z;        // GtaPos
            int16_t angle, pad;
        };
        static_assert(sizeof(ScriptPed) == 20, "Satz im Spielstand");

        bool ScriptPedsAvailable() { return A.PedOn && A.ScriptLine && A.PedStruct; }
        uint8_t* PedAt(int ped) { return reinterpret_cast<uint8_t*>(A.PedStruct + ped * L.PedStride); }

        // Platz belegt (Bildwort nicht 0, vgl. Suche nach einem freien Platz 1.0.0.1: 0x447D40) und lebendig wie für
        // IS_GOAL_DEAD (keine Flammen, nicht erschossen/tot/im Wasser, Lebensenergie). Nur die Lebensenergie reichte nicht:
        // ein freigegebener Platz behält sie, etwa der eines Fahrgasts, den das Spiel nach der Mission entfernt hat.
        bool PedAlive(int ped)
        {
            if (ped < 0 || ped >= kMaxPeds)
                return false;
            const uint8_t* b = PedAt(ped);
            int16_t anim, flames;
            int32_t pose;
            memcpy(&anim, b + L.PedAnim, 2);
            memcpy(&flames, b + L.PedFlames, 2);
            memcpy(&pose, b + L.PedPose, 4);
            return anim != 0 && flames < 0 && pose != 5 && pose != 0x17 && pose != 0x18 && static_cast<int8_t>(b[L.PedHealth]) > 0;
        }

        // Ein laufender Skriptprozess steht gerade auf einer Zeile mit diesem Objekt. Im Prozessblock: +0 int16 aktiv je
        // Prozess, +0x460 int16 aktuelle Zeile je Prozess (1.0.0.1: 0x6FB768 / 0x6FBBC8, so liest sie der Verteiler
        // 0x48225C; in allen Fassungen gleich weit auseinander). Nur solche Figuren braucht das Skript noch - etwa Sonettis
        // rechte Hand, die ein Nebenprozess mit IS_GOAL_DEAD bewacht -, nicht die Fahrgäste erledigter Missionen.
        bool ProcessUses(const std::vector<uint8_t>& block, int line)
        {
            if (block.size() < 0x460 + addr::ScriptProcs * 2)
                return false;
            for (int p = 0; p < addr::ScriptProcs; ++p)
            {
                int16_t active, index;
                memcpy(&active, block.data() + p * 2, 2);
                memcpy(&index, block.data() + 0x460 + p * 2, 2);
                if (active && index >= 0 && index < kScriptLines && Field(LineAt(index), FObj) == line)
                    return true;
            }
            return false;
        }

        std::vector<uint8_t> CurrentProcBlock()
        {
            const uint8_t* b = reinterpret_cast<const uint8_t*>(A.ScriptProcBlock);
            return std::vector<uint8_t>(b, b + kProcBlockSize);
        }
    }

    static void CaptureScriptPeds(std::vector<uint8_t>& out)
    {
        out.clear();
        if (!ScriptPedsAvailable())
            return;
        const int slots = ObjectSlotCount();
        const std::vector<int> lines = SlotLines(slots);
        const std::vector<uint8_t> block = CurrentProcBlock();
        for (int slot = 1; slot < slots; ++slot)
        {
            const int ped = ObjectCar(slot);
            if (SlotType(ObjectSlot(slot)) != kObjPed || lines[slot] < 0 || !PedAlive(ped) || !ProcessUses(block, lines[slot]))
                continue;
            ScriptPed r = {};
            r.slot = static_cast<int16_t>(slot);
            r.line = static_cast<int16_t>(lines[slot]);
            memcpy(&r.x, PedAt(ped) + L.PedPos, 12);
            memcpy(&r.angle, PedAt(ped) + L.PedAngleOfs, 2);
            const uint8_t* b = reinterpret_cast<const uint8_t*>(&r);
            out.insert(out.end(), b, b + sizeof(r));
        }
    }

    // Vor dem Zurückschreiben der Objekttabelle, solange sie noch die des laufenden Levels ist: Lebte die Figur beim
    // Speichern und gibt es sie hier nicht, stellt sie PED_ON des Spiels neu auf - mit den Angaben ihres FUTUREPED
    // (Art, Richtung, Ziel) wie im Skript. Dafür zeigt die aktuelle Skriptzeile kurz auf ein PED_ON dieses Objekts; was
    // der Befehl sonst am Skriptzustand ändert, überschreibt gleich danach der Spielstand. Liefert Platz -> Figur.
    // Ältere Stände (bis Version 7) kennen die Figuren nicht. Dort wird nur aufgestellt, was das Objekt als aufgestellt
    // führt und dessen Tod das Skript irgendwo mit IS_GOAL_DEAD prüft - sonst stünden auch erledigte Missionsziele wieder
    // da. Sie bleiben dort, wo PED_ON sie hinstellt (pos = false).
    static std::vector<std::pair<int, int32_t>> PrepareScriptPeds(const GameState& in)
    {
        std::vector<std::pair<int, int32_t>> out;
        if (!ScriptPedsAvailable())
            return out;
        const int slots = ObjectSlotCount();
        std::vector<ScriptPed> saved(in.peds.size() / sizeof(ScriptPed));
        if (!saved.empty())
            memcpy(saved.data(), in.peds.data(), saved.size() * sizeof(ScriptPed));
        const bool pos = in.hasPeds;
        if (!in.hasPeds)
        {
            const std::vector<int> lines = SlotLines(slots);
            for (int slot = 1; slot < slots && (slot + 1) * L.ScriptObjSize <= (int)in.objects.size(); ++slot)
            {
                int32_t type;
                memcpy(&type, in.objects.data() + slot * L.ScriptObjSize, 4);
                if (type == kObjPed && lines[slot] >= 0 && ProcessUses(in.procBlock, lines[slot]))
                {
                    ScriptPed r = {};
                    r.slot = static_cast<int16_t>(slot);
                    r.line = static_cast<int16_t>(lines[slot]);
                    saved.push_back(r);
                }
            }
        }
        if (saved.empty())
            return out;
        int adopted = 0, created = 0, missing = 0, unused = 0;
        for (const ScriptPed& r : saved)
        {
            if (r.slot <= 0 || r.slot >= slots)
                continue;
            // Auch Stände, die noch jede lebende Skriptfigur festhielten (Version 8 bis 10 ohne diese Prüfung)
            if (!ProcessUses(in.procBlock, r.line))
            {
                ++unused;
                continue;
            }
            int32_t ped = -1;
            const int32_t type = SlotType(ObjectSlot(r.slot));
            if (type == kObjPed && PedAlive(ObjectCar(r.slot)))
            {
                ped = ObjectCar(r.slot);    // schon beim Einrichten des Levels aufgestellt
                ++adopted;
            }
            else if (type == kObjFuturePed)
            {
                int index = -1;
                for (int i = 0; i < kScriptLines && index < 0; ++i)
                    if (LineCommand(LineAt(i)) == CmdPedOn && Field(LineAt(i), FObj) == r.line)
                        index = i;
                if (index >= 0)
                {
                    // Der Befehl schreibt am Ende in die Felder des laufenden Prozesses: einen gültigen nehmen (0)
                    int32_t& current = *reinterpret_cast<int32_t*>(A.ScriptLine);
                    int16_t& proc = *reinterpret_cast<int16_t*>(A.ScriptProc);
                    const int32_t keepLine = current;
                    const int16_t keepProc = proc;
                    current = index;
                    proc = 0;
                    reinterpret_cast<void(__cdecl*)()>(A.PedOn)();
                    current = keepLine;
                    proc = keepProc;
                    if (SlotType(ObjectSlot(r.slot)) == kObjPed && PedAlive(ObjectCar(r.slot)))
                    {
                        ped = ObjectCar(r.slot);
                        ++created;
                    }
                }
            }
            if (ped < 0)
            {
                LOG("Spielstand: Figur aus Zeile %d ließ sich nicht neu aufstellen", r.line);
                ++missing;
                continue;
            }
            if (pos)
            {
                memcpy(PedAt(ped) + L.PedPos, &r.x, 12);
                memcpy(PedAt(ped) + L.PedAngleOfs, &r.angle, 2);
                RegridPed(ped);
            }
            out.emplace_back(r.slot, ped);
        }
        LOG("Spielstand: Skriptfiguren: %d %s, %d vorhanden, %d neu aufgestellt, %d fehlen, %d braucht kein Prozess mehr",
            (int)saved.size(), pos ? "gespeichert" : "laut altem Stand aufgestellt", adopted, created, missing, unused);
        return out;
    }

    // Pfeil auf Fahrzeug (Art 0) oder Figur (Art 3): Skriptobjekt suchen, das im Spielstand diese Nummer hielt, und dessen
    // jetzige Nummer liefern, wenn das Ziel lebt; sonst -1 (Pfeil aus)
    static int32_t RemapArrowTarget(int32_t type, int16_t handle, const std::vector<uint8_t>& savedObjects)
    {
        const int32_t want = type == 0 ? kObjCar : kObjPed;
        const int slots = ObjectSlotCount();
        for (int slot = 1; slot < slots && (slot + 1) * L.ScriptObjSize <= (int)savedObjects.size(); ++slot)
        {
            int32_t savedType, savedHandle;
            memcpy(&savedType, savedObjects.data() + slot * L.ScriptObjSize, 4);
            memcpy(&savedHandle, savedObjects.data() + slot * L.ScriptObjSize + 4, 4);
            if (savedType != want || static_cast<int16_t>(savedHandle) != handle || SlotType(ObjectSlot(slot)) != want)
                continue;
            const int32_t now = ObjectCar(slot);
            if (type == 0 ? CarAlive(now) : PedAlive(now))
                return now;
        }
        return -1;
    }

    // Kisten: Das Skript stellt sie mit POWERUP_ON auf und räumt sie mit POWERUP_OFF über ihre Lage ab; geöffnet und
    // aufgehoben werden sie ohne Skript. Nach dem Laden in einen frischen Level fehlten deshalb Kisten, die Missionen erst
    // später aufgestellt haben (Belohnungen), und schon geleerte standen wieder da. Der Stand merkt sich alle stehenden
    // Kisten; beim Laden räumt der Mod die des Levels ab und stellt die gespeicherten über das Spiel neu auf.
    namespace
    {
        constexpr int kCrates = 256, kCrateSize = 0x1C;

        struct SavedCrate
        {
            int32_t x, y, z, type, amount;
        };
        static_assert(sizeof(SavedCrate) == 20, "Satz im Spielstand");

        bool CratesAvailable() { return A.CrateTable && A.CrateAdd && A.CrateRemove; }
        const int32_t* CrateEntry(int i) { return reinterpret_cast<const int32_t*>(A.CrateTable + i * kCrateSize); }
    }

    // Ort einer Kiste: x, y, z in Blöcken * 2^22 (Mitte des Blocks), +0xC Objekt, -1 = Platz frei
    bool CrateAt(int bx, int by)
    {
        if (!s_supported || !A.CrateTable || !InGame())
            return false;
        for (int i = 0; i < kCrates; ++i)
        {
            const int32_t* e = CrateEntry(i);
            if (e[3] != -1 && (e[0] >> 22) == bx && (e[1] >> 22) == by)
                return true;
        }
        return false;
    }

    static void CaptureCrates(std::vector<uint8_t>& out)
    {
        out.clear();
        if (!CratesAvailable())
            return;
        for (int i = 0; i < kCrates; ++i)
        {
            const int32_t* e = CrateEntry(i);
            if (e[3] == -1)
                continue;
            const SavedCrate c = { e[0], e[1], e[2], e[5], e[6] };
            const uint8_t* b = reinterpret_cast<const uint8_t*>(&c);
            out.insert(out.end(), b, b + sizeof(c));
        }
    }

    static void RestoreCrates(const std::vector<uint8_t>& in)
    {
        if (!CratesAvailable())
            return;
        int removed = 0, added = 0;
        for (int i = 0; i < kCrates; ++i)
        {
            const int32_t* e = CrateEntry(i);
            if (e[3] != -1 && reinterpret_cast<int(__cdecl*)(int32_t, int32_t)>(A.CrateRemove)(e[0], e[1]))
                ++removed;
        }
        for (size_t k = 0; k + sizeof(SavedCrate) <= in.size(); k += sizeof(SavedCrate))
        {
            SavedCrate c;
            memcpy(&c, in.data() + k, sizeof(c));
            if (reinterpret_cast<int(__cdecl*)(int32_t, int32_t, int32_t, int32_t, int32_t)>(A.CrateAdd)(c.type, c.amount, c.x, c.y, c.z))
                ++added;
        }
        LOG("Spielstand: Kisten: %d des Levels abgeräumt, %d von %d gespeicherten aufgestellt", removed, added,
            (int)(in.size() / sizeof(SavedCrate)));
    }

    // Telefongruppen (MPHONES / PHONE_TOGG) sind Auslöser: Kommt die Figur in ihren Umkreis, starten sie einen Prozess
    // auf MPHONE (Zustand 1 -> 3), der klingelt und endet; scharf (1) werden sie erst wieder, wenn man den Umkreis verlässt.
    // Ein Stand neben den Telefonen lädt also einen Auslöser in Zustand 3, und es klingelte nichts, bis man weg- und
    // wiederkam. Nach dem Laden wie frisch angekommen: Telefon-Auslöser, an denen kein laufender Prozess mehr hängt,
    // wieder scharf.
    static int RearmPhoneTriggers()
    {
        constexpr int32_t kTrigMPhones = 12, kTrigPhoneToggle = 13, kTrigFired = 3, kTrigArmed = 1;
        constexpr int kTriggerCount = 210;
        if (!A.ProcTrigger || !A.Triggers || !A.ScriptActive)
            return 0;
        bool busy[kTriggerCount] = {};
        for (int p = 0; p < addr::ScriptProcs; ++p)
        {
            const int16_t t = *reinterpret_cast<const int16_t*>(A.ProcTrigger + p * 2);
            if (*reinterpret_cast<const int16_t*>(A.ScriptActive + p * 2) != 0 && t >= 0 && t < kTriggerCount)
                busy[t] = true;
        }
        int rearmed = 0;
        for (int t = 0; t < kTriggerCount; ++t)
        {
            int32_t* e = reinterpret_cast<int32_t*>(A.Triggers + t * L.TriggerSize);
            if (e[0] == kTrigFired && (e[1] == kTrigMPhones || e[1] == kTrigPhoneToggle) && !busy[t])
            {
                e[0] = kTrigArmed;
                ++rearmed;
            }
        }
        return rearmed;
    }

    bool CaptureGameState(GameState& out)
    {
        if (!CanUseSaves())
            return false;
        const int p = *reinterpret_cast<int*>(A.LocalPlayer);
        if (p < 0 || p > 3)
            return false;
        const uintptr_t po = p * L.PlayerStride;
        out = GameState();
        out.exeStamp = A.timestamp;
        out.levelHash = LevelHash();
        out.character = *reinterpret_cast<uint8_t*>(A.PlayerCharacter + po);
        out.score = *reinterpret_cast<int32_t*>(A.PlayerScore + po);
        out.multiplier = *reinterpret_cast<int16_t*>(A.PlayerMultiplier + po);
        out.jailCard = *reinterpret_cast<uint8_t*>(A.PlayerJailCard + po);
        out.lives = *reinterpret_cast<uint8_t*>(A.PlayerLives + po);
        memcpy(out.ammo, reinterpret_cast<const void*>(A.PlayerAmmo + po), 4);
        out.armor = *reinterpret_cast<int16_t*>(A.PlayerArmor + po);
        if (A.PlayerCrimes)
        {
            memcpy(out.crimes, reinterpret_cast<const void*>(A.PlayerCrimes + po), sizeof(out.crimes));
            out.hasCrimes = true;
        }

        // Position zu Fuß oder im Fahrzeug; geladen wird sie nur auf die Figur zu Fuß
        int type = -1;
        if (const GtaPos* pos = ControlledPos(p, type))
        {
            out.hasPos = true;
            out.x = pos->x;
            out.y = pos->y;
            out.z = pos->z;
        }
        const int ped = PlayerPed();
        if (ped >= 0)
        {
            out.angle = *reinterpret_cast<const int16_t*>(A.PedStruct + ped * L.PedStride + L.PedAngleOfs);
            out.hasAngle = true;
        }

        const int slots = ObjectSlotCount();
        const uint8_t* objects = reinterpret_cast<const uint8_t*>(A.ScriptObjects);
        out.objects.assign(objects, objects + slots * L.ScriptObjSize);
        if (slots < kObjectTableSlots)
            out.sideObjects.assign(objects + slots * L.ScriptObjSize, objects + kObjectTableSlots * L.ScriptObjSize);
        out.hasSideObjects = true;
        const uint8_t* block = reinterpret_cast<const uint8_t*>(A.ScriptProcBlock);
        out.procBlock.assign(block, block + kProcBlockSize);
        const uint8_t* state = reinterpret_cast<const uint8_t*>(A.ScriptState);
        out.procState.assign(state, state + addr::ScriptProcs * 2);
        const uint8_t* lines = reinterpret_cast<const uint8_t*>(A.ScriptLines);
        out.lines.assign(lines, lines + kScriptLines * L.LineSize);
        if (A.Triggers)
        {
            const uint8_t* triggers = reinterpret_cast<const uint8_t*>(A.Triggers);
            out.triggers.assign(triggers, triggers + kTriggerCount * L.TriggerSize);
        }
        CaptureDoors(out.doors);
        CaptureArrows(out.arrows);
        CaptureScriptCars(out.cars);
        out.hasCars = true;
        CaptureScriptPeds(out.peds);
        CaptureCrates(out.crates);
        out.hasCrates = true;
        if (A.ProcTrigger)
        {
            const uint8_t* links = reinterpret_cast<const uint8_t*>(A.ProcTrigger);
            out.procTriggers.assign(links, links + addr::ScriptProcs * 2);
        }
        if (A.TargetReached)
            out.targetReached = static_cast<int8_t>(*reinterpret_cast<const uint8_t*>(A.TargetReached + po) != 0);
        return true;
    }

    // Objekte über denen der mission.ini (siehe kObjectTableSlots), nach Prozessen und Zeilen des Spielstands. Ab
    // Version 13 stehen sie im Stand. Ältere Stände kennen sie nicht: dann bleiben die des laufenden Levels, deren
    // Prozessnummern aber aus dessen Einrichtung stammen. Ein KICKSTART-Verweis auf einen Prozess, der beim Speichern
    // nicht lief, wird gelöscht - sonst beendet KILL_SIDE_PROC später den Prozess, der diesen Platz inzwischen belegt
    // (London 1969, vierte Mission: das Telefon nach dem Laden beendete sich beim Abheben selbst).
    static void RestoreSideObjects(const GameState& in)
    {
        const int slots = ObjectSlotCount();
        if (slots >= kObjectTableSlots)
            return;
        if (in.hasSideObjects && in.sideObjects.size() == (size_t)(kObjectTableSlots - slots) * L.ScriptObjSize)
        {
            memcpy(ObjectSlot(slots), in.sideObjects.data(), in.sideObjects.size());
            return;
        }
        int cleared = 0;
        for (int i = 0; i < kScriptLines; ++i)
        {
            const uint8_t* line = LineAt(i);
            const int32_t obj = Field(line, FData);
            if (LineCommand(line) != CmdKickStart || obj < slots || obj >= kObjectTableSlots || SlotType(ObjectSlot(obj)) != 100)
                continue;
            int32_t proc;
            memcpy(&proc, ObjectSlot(obj) + kSideProcOfs, 4);
            int16_t active = 0;
            if (proc > 0 && proc < addr::ScriptProcs)
                memcpy(&active, in.procBlock.data() + proc * 2, 2);
            if (proc <= 0 || active)
                continue;
            const int32_t none = 0;     // wie nach KILL_SIDE_PROC
            memcpy(ObjectSlot(obj) + kSideProcOfs, &none, 4);
            ++cleared;
        }
        if (cleared)
            LOG("Spielstand: %d Verweise von KICKSTART auf beim Speichern nicht laufende Prozesse gelöscht", cleared);
    }

    const char* RestoreGameState(const GameState& in)
    {
        if (!CanUseSaves())
            return "nicht im Level";
        const int p = *reinterpret_cast<int*>(A.LocalPlayer);
        if (p < 0 || p > 3)
            return "kein Spieler";
        const uintptr_t po = p * L.PlayerStride;
        if (in.exeStamp != A.timestamp || in.levelHash != LevelHash())
            return "anderes Level";
        if (in.objects.size() != (size_t)ObjectSlotCount() * L.ScriptObjSize || in.procBlock.size() != kProcBlockSize ||
            in.procState.size() != addr::ScriptProcs * 2 || in.lines.size() != (size_t)kScriptLines * L.LineSize)
            return "Daten passen nicht";

        // Alle Telefone erst still (wie das Spiel, wenn das Klingeln endet): Klingeln soll nur, was im geladenen Stand
        // klingelt, nicht was der laufende Level gerade klingeln lässt (nach dem Abheben steht dort sonst kein Verweis mehr)
        int silenced = 0;
        if (A.PhoneState && A.PhoneQuiet && A.PhoneRinging)
            for (int slot = 1, n = ObjectSlotCount(); slot < n; ++slot)
            {
                int32_t phone;
                memcpy(&phone, ObjectSlot(slot) + 4, 4);
                if (SlotType(ObjectSlot(slot)) != kObjTelephone || phone < 0)
                    continue;
                reinterpret_cast<void(__cdecl*)(int32_t, int32_t)>(A.PhoneState)(phone, 1);
                reinterpret_cast<void(__cdecl*)(int32_t)>(A.PhoneQuiet)(phone);
                ++silenced;
            }

        // Skriptfiguren, die es im laufenden Level nicht gibt, jetzt aufstellen (braucht noch dessen Skriptzustand)
        const std::vector<std::pair<int, int32_t>> peds = PrepareScriptPeds(in);

        // Skript: Objekte (Zähler, Telefone, Missionsobjekte), Prozesse und Zeilen genau wie beim Speichern
        memcpy(reinterpret_cast<void*>(A.ScriptObjects), in.objects.data(), in.objects.size());
        for (const auto& [slot, ped] : peds)
            SetObjectCar(slot, ped);
        memcpy(reinterpret_cast<void*>(A.ScriptProcBlock), in.procBlock.data(), in.procBlock.size());
        memcpy(reinterpret_cast<void*>(A.ScriptState), in.procState.data(), in.procState.size());
        memcpy(reinterpret_cast<void*>(A.ScriptLines), in.lines.data(), in.lines.size());
        RestoreSideObjects(in);
        // Ein- und ausgeschaltete Objekte: ohne diese Tabelle bliebe z.B. die beim Missionsstart abgeschaltete
        // Telefongruppe aus, während das geladene Skript schon auf einen Anruf wartet
        if (A.Triggers && in.triggers.size() == (size_t)kTriggerCount * L.TriggerSize)
            memcpy(reinterpret_cast<void*>(A.Triggers), in.triggers.data(), in.triggers.size());
        // Tore so ein- und ausgeschaltet wie beim Speichern (ältere Stände: wie nach dem Start des Levels)
        const int doors = RestoreDoors(in.doors);
        if (doors)
            LOG("Spielstand: %d Tore umgeschaltet", doors);
        RestoreScriptCars(in.cars, in.hasCars);
        RestoreArrows(in.arrows, in.objects);   // nach Fahrzeugen und Figuren: Pfeile auf sie bekommen deren jetzige Nummer
        if (in.hasCrates)
            RestoreCrates(in.crates);
        // Welcher Auslöser welchen Prozess gestartet hat, gehört zum Skriptzustand (ab Version 10 im Stand). Ohne diese
        // Angabe ließe sich nicht sagen, ob an einer Telefongruppe noch ein Prozess hängt: dann bleibt sie, wie sie ist,
        // sonst liefen womöglich zwei MPHONE für dieselben Telefone
        const bool links = A.ProcTrigger && in.procTriggers.size() == addr::ScriptProcs * 2;
        if (links)
            memcpy(reinterpret_cast<void*>(A.ProcTrigger), in.procTriggers.data(), in.procTriggers.size());
        if (A.PhoneState && A.PhoneQuiet && A.PhoneRinging)
        {
            s_ringHold = false;
            for (int i = 0; i < addr::ScriptProcs; ++i)
            {
                int16_t active, index;
                memcpy(&active, in.procBlock.data() + i * 2, 2);
                memcpy(&index, in.procBlock.data() + 0x460 + i * 2, 2);     // aktuelle Zeile, siehe ProcessUses
                if (active && index >= 0 && index < kScriptLines && LineCommand(LineAt(index)) == CmdMPhone && EnableScriptHook())
                    s_ringHold = true;
            }
            *reinterpret_cast<uint8_t*>(A.PhoneRinging) = s_ringHold ? 1 : 0;
            std::fill(std::begin(s_ringRefresh), std::end(s_ringRefresh), true);
            LOG("Spielstand: %d Telefone still, klingeln lässt sie das geladene Skript; %d Telefongruppen wieder bereit",
                silenced, links ? RearmPhoneTriggers() : 0);
        }
        s_mission = MissionLog();
        s_phones = PhoneGroup();
        memset(s_failedAt, 0, sizeof(s_failedAt));
        s_failedCount = 0;

        *reinterpret_cast<int32_t*>(A.PlayerScore + po) = in.score;
        *reinterpret_cast<int16_t*>(A.PlayerMultiplier + po) = in.multiplier;
        *reinterpret_cast<uint8_t*>(A.PlayerJailCard + po) = in.jailCard;
        *reinterpret_cast<uint8_t*>(A.PlayerLives + po) = in.lives;
        memcpy(reinterpret_cast<void*>(A.PlayerAmmo + po), in.ammo, 4);
        if (in.hasCrimes && A.PlayerCrimes)
            memcpy(reinterpret_cast<void*>(A.PlayerCrimes + po), in.crimes, sizeof(in.crimes));
        if (in.armor >= 0)
            *reinterpret_cast<int16_t*>(A.PlayerArmor + po) = in.armor;   // den Merker an der Figur zieht SyncArmorFlag nach
        // Punkteziel erreicht (rote Punktzahl); ältere Stände ohne die Angabe: aus Punktzahl und Ziel des Levels
        if (A.TargetReached)
        {
            int32_t target = 0;
            if (A.TargetScore)
                target = *reinterpret_cast<const int32_t*>(A.TargetScore);
            const bool reached = in.targetReached >= 0 ? in.targetReached != 0 : target > 0 && in.score >= target;
            *reinterpret_cast<uint8_t*>(A.TargetReached + po) = reached ? 1 : 0;
        }

        // Position nur zu Fuß: Figur versetzen und die Kamera gleich mitnehmen
        const int ped = PlayerPed();
        if (in.hasPos && ped >= 0)
        {
            uint8_t* pd = reinterpret_cast<uint8_t*>(A.PedStruct + ped * L.PedStride);
            memcpy(pd + L.PedPos, &in.x, 4);
            memcpy(pd + L.PedPos + 4, &in.y, 4);
            memcpy(pd + L.PedPos + 8, &in.z, 4);
            if (in.hasAngle)
                memcpy(pd + L.PedAngleOfs, &in.angle, 2);
            RegridPed(ped);
            if (A.Camera)
            {
                CameraData& cam = CameraOf(p);
                cam.x = in.x >> 16;
                cam.y = in.y >> 16;
            }
        }
        else if (in.hasPos)
            LOG("Spielstand: Position nicht übernommen, der Spieler sitzt in einem Fahrzeug");
        return nullptr;
    }

    bool LookupText(int id, std::wstring& out)
    {
        out.clear();
        if (!s_supported || !A.TextReady || !A.TextBuffer || !*reinterpret_cast<int*>(A.TextReady))
            return false;
        const char* p = *reinterpret_cast<const char* const*>(A.TextBuffer);
        if (!p)
            return false;
        // Aufbau: "[Schlüssel]Text\0[Schlüssel]Text\0 ... []", Einträge durch Null-Bytes getrennt
        char key[16];
        const int keyLen = sprintf_s(key, "[%d]", id);
        for (int entry = 0; entry < 50000 && p[0] == '['; ++entry)
        {
            if (p[1] == ']')
                return false;
            size_t len = 0;
            while (p[len] && len < 4000)
                ++len;
            if (strncmp(p, key, keyLen) != 0)
            {
                p += len + 1;
                continue;
            }
            p += keyLen;
            // Die Texte des R2P-Pakets sind UTF-8, die der Original-CD Windows-1252. London (R2P) schreibt Sonderzeichen
            // als 0x83 + (zweites UTF-8-Byte - 0x80), z.B. "bi\x83\x1Fchen" = "bißchen": zurück in UTF-8 (0xC3 ..)
            std::string text(p, len - keyLen);
            for (size_t k = 0; k + 1 < text.size(); ++k)
            {
                const unsigned char next = (unsigned char)text[k + 1];
                if ((unsigned char)text[k] == 0x83 && next < 0x40)
                {
                    text[k] = (char)0xC3;
                    text[k + 1] = (char)(next + 0x80);
                    ++k;
                }
            }
            UINT cp = CP_UTF8;
            int w = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, text.data(), (int)text.size(), nullptr, 0);
            if (w <= 0)
            {
                cp = 1252;
                w = MultiByteToWideChar(cp, 0, text.data(), (int)text.size(), nullptr, 0);
            }
            if (w <= 0)
                return false;
            out.resize(w);
            MultiByteToWideChar(cp, 0, text.data(), (int)text.size(), &out[0], w);
            return true;
        }
        return false;
    }

    bool EnableSteadyCamera()
    {
        // lea eax,[eax+eax*4] / shl eax,5 / cdq  ->  shl eax,2: die Figur darf nur ein Achtel so weit aus der
        // Bildmitte, bevor die Kamera nachzieht. Mit dem Hex-Editor schon gepatchte Stellen gelten als erledigt.
        static const uint8_t original[] = { 0x8D, 0x04, 0x80, 0xC1, 0xE0, 0x05, 0x99 };
        static const uint8_t steady[] = { 0x8D, 0x04, 0x80, 0xC1, 0xE0, 0x02, 0x99 };
        if (!s_supported || !A.SteadyCamera[0])
            return false;
        for (uintptr_t site : A.SteadyCamera)
            if (site && !hooks::BytesMatch(site, original, sizeof(original)) && !hooks::BytesMatch(site, steady, sizeof(steady)))
                return false;
        bool ok = true;
        for (uintptr_t site : A.SteadyCamera)
            if (site && hooks::BytesMatch(site, original, sizeof(original)))
                ok &= hooks::WriteMemory(reinterpret_cast<void*>(site + 5), &steady[5], 1);
        return ok;
    }
}
