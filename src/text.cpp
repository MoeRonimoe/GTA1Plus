#include "text.h"
#include "log.h"

#include <windows.h>
#include <cwchar>
#include <string>
#include <vector>

namespace text
{
    namespace
    {
        const wchar_t* const kKeys[Count] = {
            L"PauseTitle", L"Resume", L"MapAndWaypoints", L"Map", L"QuitLevel",
            L"OnFoot", L"InVehicle", L"OnTrain",
            L"GpsTarget", L"GpsNone", L"TargetWaypoint", L"TargetMission", L"TargetMissionRed", L"WaypointCount",
            L"StyleTextured", L"StyleSchematic", L"ViewFree", L"CursorPos", L"MapUnavailable",
            L"ConfirmTitle", L"ConfirmText", L"Yes", L"No",
            L"HelpList", L"HelpMap", L"HelpMapNoWaypoints", L"HelpConfirm",
            L"HintActive", L"HintMenu", L"HintMap", L"HintMinimap",
            L"HelpMapMouse", L"HelpMapMouseNoWaypoints",
            L"HintBurning", L"PadJumpButton", L"KeySpace",
            L"MenuBriefings", L"MenuSave", L"MenuLoad", L"MenuOptions", L"OptOn", L"OptOff", L"OptRestart", L"OptGroupDisplay", L"OptGroupControls", L"OptGroupCamera", L"OptGroupGameplay", L"OptGroupOther", L"OptMinimap", L"OptMinimapOnStart", L"OptHint", L"OptGps", L"OptGpsArrow", L"OptWaypoints", L"OptHearts", L"OptMapStyle", L"OptMinimapCorner", L"OptPauseGame", L"OptTwinStick", L"OptAlwaysAim", L"OptWasdDriving", L"OptController", L"OptCamera", L"OptCameraMouseVehicle", L"OptRangeFoot", L"OptRangeVehicle", L"OptDeadZone", L"OptSteady", L"OptKeepMultiplier", L"OptAllCharacters", L"OptQuickRetry", L"OptExtinguish", L"OptPortraitColors", L"OptAutosave", L"OptLanguage", L"OptShowInfo", L"CornerBottomLeft", L"CornerBottomRight", L"CornerTopLeft", L"CornerTopRight", L"LanguageAuto", L"HelpOptions", L"BriefingsEmpty", L"HelpBriefings", L"SaveDone", L"SaveBlocked", L"SaveFailed", L"LoadTitle", L"LoadText", L"LoadDone", L"LoadFailed", L"NoSave", L"AutoSaved", L"SaveSlotInfo", L"StartLoadTitle", L"StartLoadText", L"OptTilt", L"OptTiltAngle", L"OptTiltRotate", L"TiltAlways", L"OptVehicleView", L"OptTrafficRange", L"ViewGame", L"ViewHigh", L"ViewHigher", L"ViewMax", L"OptPois", L"PoiSpray", L"PoiBombShop", L"PoiCrane", L"OptPistolDamage", L"OptMachineGunDamage", L"OptPunchDamage", L"OptRumble", L"MenuProgress", L"HelpProgress", L"ProgScore", L"ProgMissions", L"ProgSecrets", L"ProgLives", L"ProgMultiplier", L"ProgUnavailable", L"OptHudScale", L"HudScaleAuto", L"OptNoPostCollision",
            L"OptSteerAssist", L"AssistGentle", L"AssistMedium", L"AssistStrong", L"OptFootView", L"LevelStarting", L"OptWalkToCrosshair", L"OptExtraMissionTime",
            L"OnFootOnly", L"OptTrams", L"OptFirebomb", L"FirebombPicked", L"OptMinimapSize", L"OptMinimapZoom", L"HeliName", L"HeliHelp", L"OptGroupCutContent", L"OptHelicopter",
            L"LoadingSave", L"FirebombPickup",
            L"OptMissions", L"MissionsMain", L"MissionsAll", L"PoiPhone", L"PoiCarMission", L"PoiFrenzy", L"PoiPrize",
            L"OptDriveBy",
            L"OptLowColor", L"LowColorOn", L"LowColorCoarse", L"LowColorVeryCoarse", L"LowColorNextLevel", L"OptSmooth",
            L"OptShowCrosshair",
            L"OptMissionArrow", L"OptRedArrow", L"OptCoverArrow", L"OptTankTurret", L"OptWantedDecay", L"WantedOne", L"WantedAll",
        };

        struct LangTable
        {
            const wchar_t* code;
            const wchar_t* texts[Count];
        };

        const LangTable kBuiltin[] = {
            { L"de", {
                L"PAUSE", L"Fortsetzen", L"Karte & Wegpunkte", L"Karte", L"Level beenden",
                L"zu Fuß", L"im Fahrzeug", L"im Zug",
                L"GPS: %s  ·  %d m", L"GPS: kein Ziel", L"Wegpunkt", L"Missionsziel", L"Missionsziel (rot)", L"Wegpunkte: %d",
                L"Texturen", L"Schema", L"frei", L"Fadenkreuz  X %d  Y %d", L"Karte nicht verfügbar",
                L"Level beenden?", L"Du kehrst ins Hauptmenü des Spiels zurück.", L"Ja", L"Nein",
                L"[↑ / ↓] Auswahl    [Enter] Bestätigen    [%s] Karte    [Esc] Weiterspielen",
                L"[Pfeile] Verschieben   [+ / -] Zoom   [Enter] Wegpunkt setzen/entfernen   [Entf] Alle löschen   [Leertaste] Zum Spieler   [Tab] Stil   [Esc] Zurück",
                L"[Pfeile] Verschieben   [+ / -] Zoom   [Leertaste] Zum Spieler   [Tab] Stil   [Esc] Zurück",
                L"[← / →] Auswahl    [Enter] Bestätigen    [Esc] Abbrechen",
                L"GTA1Plus aktiv", L"[Esc] Pausemenü", L"[%s] Karte", L"[%s] Minimap",
                L"[Ziehen] Verschieben   [Mausrad] Zoom   [Klick] Wegpunkt setzen/entfernen   [Entf] Alle löschen   [Leertaste] Zum Spieler   [Rechtsklick] Zurück",
                L"[Ziehen] Verschieben   [Mausrad] Zoom   [Leertaste] Zum Spieler   [Tab] Stil   [Rechtsklick] Zurück",
                L"Du brennst!   %s  am Boden wälzen und löschen", L"Kreuz/A", L"Leertaste",
                L"Briefings",
                L"Spiel speichern",
                L"Spiel laden",
                L"GTA1Plus-Optionen",
                L"An",
                L"Aus",
                L"wirkt nach Neustart",
                L"Anzeige",
                L"Steuerung",
                L"Kamera",
                L"Spielregeln",
                L"Sonstiges",
                L"Minimap",
                L"Minimap beim Levelstart",
                L"Hinweis beim Levelstart",
                L"GPS-Route",
                L"GPS-Pfeil",
                L"Eigene Wegpunkte",
                L"Herzen (Lebensenergie)",
                L"Kartenstil",
                L"Position der Minimap",
                L"Spiel im Menü pausieren",
                L"Twin-Stick (WASD + Maus)",
                L"Immer zum Fadenkreuz schauen",
                L"Mit WASD fahren",
                L"Controller",
                L"Kamera mit Maus/Stick",
                L"Maus-Kamera im Fahrzeug",
                L"Kamera-Weite zu Fuß",
                L"Kamera-Weite im Fahrzeug",
                L"Innerer Bereich (Maus)",
                L"Ruhigere Kamera",
                L"Multiplikator bei Verhaftung behalten",
                L"Alle Charaktere wählbar",
                L"Schneller neuer Versuch",
                L"Feuer löschen (Springen)",
                L"Farbe passend zum Portrait",
                L"Autosave nach Missionen",
                L"Sprache",
                L"Debug-Anzeige",
                L"unten links",
                L"unten rechts",
                L"oben links",
                L"oben rechts",
                L"wie im Spiel",
                L"[↑ / ↓] Auswahl    [← / →] Ändern    [Esc] Zurück",
                L"Noch keine Nachrichten in diesem Level",
                L"[↑ / ↓] Blättern    [Esc] Zurück",
                L"Spielstand gespeichert",
                L"Speichern geht nur außerhalb von Missionen",
                L"Speichern fehlgeschlagen",
                L"Spielstand laden?",
                L"Der aktuelle Fortschritt in diesem Level geht verloren.",
                L"Spielstand geladen",
                L"Laden fehlgeschlagen",
                L"Kein Spielstand für diesen Charakter und dieses Level",
                L"Automatisch gespeichert",
                L"Stand vom %s  ·  %d Punkte",
                L"Gespeicherten Stand laden?",
                L"Für diesen Charakter und dieses Level gibt es einen Spielstand.",
                L"Kippkamera (Chinatown Wars)",
                L"Neigung der Kippkamera",
                L"Bild dreht mit dem Fahrzeug",
                L"immer",
                L"Kamerahöhe im Fahrzeug",
                L"Entfernung für neuen Verkehr",
                L"wie im Spiel",
                L"hoch",
                L"sehr hoch",
                L"maximal",
                L"Orte auf der Karte",
                L"Lackiererei",
                L"Bombenladen",
                L"Autokran",
                L"Schaden Pistole",
                L"Schaden Maschinenpistole",
                L"Schaden Faustschlag",
                L"Controller-Vibration",
                L"Fortschritt",
                L"[Esc] Zurück",
                L"Punkte",
                L"Missionen",
                L"Geheimnisse",
                L"Leben",
                L"Multiplikator",
                L"Keine Angaben für dieses Level",
                L"HUD-Größe", L"automatisch (%d\u00D7)",
                L"Durch Bäume, Laternen und Schilder fahren",
                L"Lenkhilfe: Wagen gerade ausrichten", L"leicht", L"mittel", L"stark",
                L"Kamerahöhe zu Fuß", L"Der Level startet noch – bitte gleich noch einmal",
                L"W läuft zum Fadenkreuz",
                L"Mehr Zeit für Missionen",
                L"Speichern und Laden nur zu Fuß – bitte erst aussteigen",
                L"Straßenbahnen in San Andreas",
                L"Brandbombe (gestrichene Waffe)", L"Brandbomben!",
                L"Größe der Minimap", L"Zoom der Minimap", L"Hubschrauber",
                L"Hubschrauber: [%s]/RB steigen · [%s]/LB sinken · langsam aufsetzen · Aussteigen in der Luft ist tödlich",
                L"Cut Content", L"Hubschrauber (gestrichenes Fahrzeug)",
                L"Spielstand wird geladen …",
                L"Brandbomben",
                L"Missionen auf der Karte", L"Telefone und Autos", L"alle, auch Kill Frenzies",
                L"Missionstelefon", L"Auto mit Auftrag", L"Kill Frenzy", L"Belohnung",
                L"Drive-by (aus London 1961)",
                L"256 Farben (DOS-Fassung)", L"an", L"grobe Pixel", L"sehr grobe Pixel",
                L"Die Grafik der Stadt wechselt beim nächsten Levelstart oder Laden", L"Weiche Texturen (wie in GTA 2)",
                L"Fadenkreuz anzeigen",
                L"Gelber Pfeil (Missionsziel)",
                L"Roter Pfeil (Missionsziel)",
                L"Pfeil auf der Figur unter Brücken",
                L"Panzerturm folgt dem Fadenkreuz",
                L"Fahndung baut sich ab",
                L"Nur Stufe 1",
                L"Alle Stufen",
            } },
            { L"en", {
                L"PAUSED", L"Resume", L"Map & waypoints", L"Map", L"Quit level",
                L"on foot", L"in a vehicle", L"on a train",
                L"GPS: %s  ·  %d m", L"GPS: no destination", L"Waypoint", L"Mission target", L"Mission target (red)", L"Waypoints: %d",
                L"Textured", L"Schematic", L"free", L"Cursor  X %d  Y %d", L"Map not available",
                L"Quit level?", L"You will return to the game's main menu.", L"Yes", L"No",
                L"[↑ / ↓] Select    [Enter] Confirm    [%s] Map    [Esc] Resume",
                L"[Arrows] Pan   [+ / -] Zoom   [Enter] Set/remove waypoint   [Del] Clear all   [Space] Center on player   [Tab] Style   [Esc] Back",
                L"[Arrows] Pan   [+ / -] Zoom   [Space] Center on player   [Tab] Style   [Esc] Back",
                L"[← / →] Select    [Enter] Confirm    [Esc] Cancel",
                L"GTA1Plus active", L"[Esc] Pause menu", L"[%s] Map", L"[%s] Minimap",
                L"[Drag] Pan   [Wheel] Zoom   [Click] Set/remove waypoint   [Del] Clear all   [Space] Center on player   [Right-click] Back",
                L"[Drag] Pan   [Wheel] Zoom   [Space] Center on player   [Tab] Style   [Right-click] Back",
                L"You're on fire!   %s  roll on the ground to put it out", L"Cross/A", L"Space",
                L"Briefings",
                L"Save game",
                L"Load game",
                L"GTA1Plus options",
                L"On",
                L"Off",
                L"takes effect after restart",
                L"Display",
                L"Controls",
                L"Camera",
                L"Gameplay",
                L"Other",
                L"Minimap",
                L"Minimap at level start",
                L"Hint at level start",
                L"GPS route",
                L"GPS arrow",
                L"Own waypoints",
                L"Hearts (health)",
                L"Map style",
                L"Minimap position",
                L"Pause game in menu",
                L"Twin-stick (WASD + mouse)",
                L"Always face the crosshair",
                L"Drive with WASD",
                L"Controller",
                L"Camera with mouse/stick",
                L"Mouse camera in vehicles",
                L"Camera range on foot",
                L"Camera range in vehicles",
                L"Inner area (mouse)",
                L"Steadier camera",
                L"Keep multiplier when busted",
                L"All characters selectable",
                L"Quick retry",
                L"Put out fire (jump)",
                L"Colour to match portrait",
                L"Autosave after missions",
                L"Language",
                L"Debug info",
                L"bottom left",
                L"bottom right",
                L"top left",
                L"top right",
                L"as in the game",
                L"[↑ / ↓] Select    [← / →] Change    [Esc] Back",
                L"No messages in this level yet",
                L"[↑ / ↓] Scroll    [Esc] Back",
                L"Game saved",
                L"You can only save outside of missions",
                L"Saving failed",
                L"Load saved game?",
                L"Your current progress in this level will be lost.",
                L"Game loaded",
                L"Loading failed",
                L"No saved game for this character and level",
                L"Autosaved",
                L"Saved %s  ·  %d points",
                L"Load your saved game?",
                L"There is a saved game for this character and level.",
                L"Tilted camera (Chinatown Wars)",
                L"Tilt angle",
                L"Picture turns with vehicle",
                L"always",
                L"Camera height in vehicles",
                L"Traffic spawn distance",
                L"as in the game",
                L"high",
                L"very high",
                L"maximum",
                L"Places on the map",
                L"Paint shop",
                L"Bomb shop",
                L"Car crane",
                L"Pistol damage",
                L"Machine gun damage",
                L"Punch damage",
                L"Controller vibration",
                L"Progress",
                L"[Esc] Back",
                L"Score",
                L"Missions",
                L"Secrets",
                L"Lives",
                L"Multiplier",
                L"No figures for this level",
                L"HUD size", L"automatic (%d\u00D7)",
                L"Drive through trees, lamp posts and signs",
                L"Steering aid: straighten the car", L"gentle", L"medium", L"strong",
                L"Camera height on foot", L"The level is still starting – please try again in a moment",
                L"W walks towards the crosshair",
                L"Extra time for timed missions",
                L"Saving and loading only on foot – get out of the vehicle first",
                L"Trams in San Andreas",
                L"Firebomb (cut weapon)", L"Firebombs!",
                L"Minimap size", L"Minimap zoom", L"Helicopter",
                L"Helicopter: [%s]/RB climb · [%s]/LB descend · touch down slowly · bailing out in the air is fatal",
                L"Cut Content", L"Helicopter (cut vehicle)",
                L"Loading save …",
                L"Firebombs",
                L"Missions on the map", L"phones and cars", L"all, incl. kill frenzies",
                L"Mission phone", L"Car with a job", L"Kill frenzy", L"Prize",
                L"Drive-by (from London 1961)",
                L"256 colours (DOS version)", L"on", L"coarse pixels", L"very coarse pixels",
                L"The city graphics change with the next level start or loaded save", L"Smooth textures (as in GTA 2)",
                L"Show crosshair",
                L"Yellow arrow (mission target)",
                L"Red arrow (mission target)",
                L"Arrow on the character under bridges",
                L"Tank turret follows the crosshair",
                L"Wanted level wears off",
                L"Level 1 only",
                L"All levels",
            } },
            { L"fr", {
                L"PAUSE", L"Reprendre", L"Carte et repères", L"Carte", L"Quitter le niveau",
                L"à pied", L"en véhicule", L"dans le train",
                L"GPS : %s  ·  %d m", L"GPS : aucune destination", L"Repère", L"Objectif", L"Objectif (rouge)", L"Repères : %d",
                L"Textures", L"Schéma", L"libre", L"Réticule  X %d  Y %d", L"Carte indisponible",
                L"Quitter le niveau ?", L"Vous retournerez au menu principal du jeu.", L"Oui", L"Non",
                L"[↑ / ↓] Choisir    [Entrée] Valider    [%s] Carte    [Échap] Reprendre",
                L"[Flèches] Déplacer   [+ / -] Zoom   [Entrée] Placer/retirer un repère   [Suppr] Tout effacer   [Espace] Centrer sur le joueur   [Tab] Style   [Échap] Retour",
                L"[Flèches] Déplacer   [+ / -] Zoom   [Espace] Centrer sur le joueur   [Tab] Style   [Échap] Retour",
                L"[← / →] Choisir    [Entrée] Valider    [Échap] Annuler",
                L"GTA1Plus actif", L"[Échap] Menu pause", L"[%s] Carte", L"[%s] Mini-carte",
                L"[Glisser] Déplacer   [Molette] Zoom   [Clic] Placer/retirer un repère   [Suppr] Tout effacer   [Espace] Centrer sur le joueur   [Clic droit] Retour",
                L"[Glisser] Déplacer   [Molette] Zoom   [Espace] Centrer sur le joueur   [Tab] Style   [Clic droit] Retour",
                L"Tu es en feu !   %s  te rouler par terre pour l'éteindre", L"Croix/A", L"Espace",
                L"Briefings",
                L"Sauvegarder",
                L"Charger",
                L"Options GTA1Plus",
                L"Oui",
                L"Non",
                L"après redémarrage",
                L"Affichage",
                L"Commandes",
                L"Caméra",
                L"Règles du jeu",
                L"Divers",
                L"Mini-carte",
                L"Mini-carte au début",
                L"Astuce au début",
                L"Itinéraire GPS",
                L"Flèche GPS",
                L"Repères perso",
                L"Cœurs (santé)",
                L"Style de carte",
                L"Position mini-carte",
                L"Pause dans le menu",
                L"Twin-stick (ZQSD + souris)",
                L"Toujours viser",
                L"Conduire avec ZQSD",
                L"Manette",
                L"Caméra souris/stick",
                L"Caméra souris en véhicule",
                L"Portée à pied",
                L"Portée en véhicule",
                L"Zone morte (souris)",
                L"Caméra plus stable",
                L"Garder le multiplicateur",
                L"Tous les personnages",
                L"Nouvel essai rapide",
                L"Éteindre le feu (sauter)",
                L"Couleur selon portrait",
                L"Sauvegarde auto",
                L"Langue",
                L"Infos de débogage",
                L"en bas à gauche",
                L"en bas à droite",
                L"en haut à gauche",
                L"en haut à droite",
                L"comme le jeu",
                L"[↑ / ↓] Choisir    [← / →] Modifier    [Échap] Retour",
                L"Aucun message dans ce niveau",
                L"[↑ / ↓] Défiler    [Échap] Retour",
                L"Partie sauvegardée",
                L"Sauvegarde hors mission seulement",
                L"Échec de la sauvegarde",
                L"Charger la sauvegarde ?",
                L"La progression actuelle de ce niveau sera perdue.",
                L"Partie chargée",
                L"Échec du chargement",
                L"Aucune sauvegarde pour ce personnage et ce niveau",
                L"Sauvegarde automatique",
                L"Sauvegarde du %s  ·  %d points",
                L"Charger votre sauvegarde ?",
                L"Il existe une sauvegarde pour ce personnage et ce niveau.",
                L"Caméra inclinée (Chinatown Wars)",
                L"Angle d'inclinaison",
                L"L'image tourne avec le véhicule",
                L"toujours",
                L"Hauteur caméra en véhicule",
                L"Distance d'apparition du trafic",
                L"comme le jeu",
                L"haute",
                L"très haute",
                L"maximale",
                L"Lieux sur la carte",
                L"Carrosserie",
                L"Magasin de bombes",
                L"Grue",
                L"Dégâts du pistolet",
                L"Dégâts de la mitraillette",
                L"Dégâts des coups de poing",
                L"Vibration de la manette",
                L"Progression",
                L"[Échap] Retour",
                L"Score",
                L"Missions",
                L"Secrets",
                L"Vies",
                L"Multiplicateur",
                L"Pas de données pour ce niveau",
                L"Taille du HUD", L"automatique (%d\u00D7)",
                L"Traverser arbres, lampadaires et panneaux",
                L"Aide au volant : redresser la voiture", L"légère", L"moyenne", L"forte",
                L"Hauteur caméra à pied", L"Le niveau démarre encore – réessayez dans un instant",
                L"W avance vers le viseur",
                L"Temps en plus pour les missions",
                L"Sauvegarde et chargement uniquement à pied – descendez d'abord du véhicule",
                L"Tramways à San Andreas",
                L"Bombe incendiaire (arme supprimée)", L"Bombes incendiaires !",
                L"Taille mini-carte", L"Zoom mini-carte", L"Hélicoptère",
                L"Hélicoptère : [%s]/RB monter · [%s]/LB descendre · se poser doucement · sauter en vol est mortel",
                L"Contenu coupé", L"Hélicoptère (véhicule supprimé)",
                L"Chargement de la sauvegarde …",
                L"Bombes incendiaires",
                L"Missions sur la carte", L"téléphones et voitures", L"toutes, frénésies comprises",
                L"Téléphone de mission", L"Voiture avec un job", L"Frénésie meurtrière", L"Récompense",
                L"Tir depuis la voiture (Londres 1961)",
                L"256 couleurs (version DOS)", L"activé", L"gros pixels", L"très gros pixels",
                L"Les graphismes de la ville changent au prochain niveau ou chargement", L"Textures lissées (comme dans GTA 2)",
                L"Afficher le viseur",
                L"Flèche jaune (objectif)",
                L"Flèche rouge (objectif)",
                L"Flèche sur le personnage sous les ponts",
                L"La tourelle du char suit le viseur",
                L"L'indice de recherche baisse",
                L"Niveau 1 seulement",
                L"Tous les niveaux",
            } },
            { L"it", {
                L"PAUSA", L"Riprendi", L"Mappa e segnaposti", L"Mappa", L"Esci dal livello",
                L"a piedi", L"in un veicolo", L"sul treno",
                L"GPS: %s  ·  %d m", L"GPS: nessuna destinazione", L"Segnaposto", L"Obiettivo", L"Obiettivo (rosso)", L"Segnaposti: %d",
                L"Texture", L"Schema", L"libera", L"Mirino  X %d  Y %d", L"Mappa non disponibile",
                L"Uscire dal livello?", L"Tornerai al menu principale del gioco.", L"Sì", L"No",
                L"[↑ / ↓] Seleziona    [Invio] Conferma    [%s] Mappa    [Esc] Riprendi",
                L"[Frecce] Sposta   [+ / -] Zoom   [Invio] Aggiungi/rimuovi segnaposto   [Canc] Rimuovi tutti   [Spazio] Centra sul giocatore   [Tab] Stile   [Esc] Indietro",
                L"[Frecce] Sposta   [+ / -] Zoom   [Spazio] Centra sul giocatore   [Tab] Stile   [Esc] Indietro",
                L"[← / →] Seleziona    [Invio] Conferma    [Esc] Annulla",
                L"GTA1Plus attiva", L"[Esc] Menu di pausa", L"[%s] Mappa", L"[%s] Minimappa",
                L"[Trascina] Sposta   [Rotella] Zoom   [Clic] Aggiungi/rimuovi segnaposto   [Canc] Rimuovi tutti   [Spazio] Centra sul giocatore   [Clic destro] Indietro",
                L"[Trascina] Sposta   [Rotella] Zoom   [Spazio] Centra sul giocatore   [Tab] Stile   [Clic destro] Indietro",
                L"Stai bruciando!   %s  rotola a terra per spegnerti", L"Croce/A", L"Spazio",
                L"Briefing",
                L"Salva partita",
                L"Carica partita",
                L"Opzioni GTA1Plus",
                L"Sì",
                L"No",
                L"dopo il riavvio",
                L"Schermo",
                L"Controlli",
                L"Telecamera",
                L"Regole di gioco",
                L"Altro",
                L"Minimappa",
                L"Minimappa all'inizio",
                L"Suggerimento all'inizio",
                L"Percorso GPS",
                L"Freccia GPS",
                L"Segnaposti propri",
                L"Cuori (salute)",
                L"Stile mappa",
                L"Posizione minimappa",
                L"Pausa nel menu",
                L"Twin-stick (WASD + mouse)",
                L"Mira sempre",
                L"Guida con WASD",
                L"Controller",
                L"Telecamera con mouse/stick",
                L"Telecamera mouse nei veicoli",
                L"Portata a piedi",
                L"Portata nei veicoli",
                L"Zona morta (mouse)",
                L"Telecamera più stabile",
                L"Mantieni moltiplicatore",
                L"Tutti i personaggi",
                L"Nuovo tentativo rapido",
                L"Spegnere il fuoco (salto)",
                L"Colore del ritratto",
                L"Salvataggio automatico",
                L"Lingua",
                L"Info di debug",
                L"in basso a sinistra",
                L"in basso a destra",
                L"in alto a sinistra",
                L"in alto a destra",
                L"come il gioco",
                L"[↑ / ↓] Seleziona    [← / →] Modifica    [Esc] Indietro",
                L"Nessun messaggio in questo livello",
                L"[↑ / ↓] Scorri    [Esc] Indietro",
                L"Partita salvata",
                L"Salva solo fuori dalle missioni",
                L"Salvataggio non riuscito",
                L"Caricare il salvataggio?",
                L"I progressi attuali in questo livello andranno persi.",
                L"Partita caricata",
                L"Caricamento non riuscito",
                L"Nessun salvataggio per questo personaggio e livello",
                L"Salvataggio automatico",
                L"Salvato il %s  ·  %d punti",
                L"Caricare il salvataggio?",
                L"Esiste un salvataggio per questo personaggio e livello.",
                L"Telecamera inclinata (Chinatown Wars)",
                L"Angolo di inclinazione",
                L"L'immagine ruota col veicolo",
                L"sempre",
                L"Altezza telecamera nei veicoli",
                L"Distanza di comparsa del traffico",
                L"come il gioco",
                L"alta",
                L"molto alta",
                L"massima",
                L"Luoghi sulla mappa",
                L"Carrozzeria",
                L"Negozio di bombe",
                L"Gru",
                L"Danno pistola",
                L"Danno mitragliatrice",
                L"Danno pugni",
                L"Vibrazione del controller",
                L"Progressi",
                L"[Esc] Indietro",
                L"Punteggio",
                L"Missioni",
                L"Segreti",
                L"Vite",
                L"Moltiplicatore",
                L"Nessun dato per questo livello",
                L"Dimensione HUD", L"automatica (%d\u00D7)",
                L"Attraversare alberi, lampioni e cartelli",
                L"Aiuto sterzo: raddrizzare l'auto", L"leggero", L"medio", L"forte",
                L"Altezza telecamera a piedi", L"Il livello sta ancora partendo – riprova tra un attimo",
                L"W cammina verso il mirino",
                L"Tempo extra per le missioni",
                L"Salvare e caricare solo a piedi – scendi prima dal veicolo",
                L"Tram a San Andreas",
                L"Bomba incendiaria (arma tagliata)", L"Bombe incendiarie!",
                L"Dimensione minimappa", L"Zoom minimappa", L"Elicottero",
                L"Elicottero: [%s]/RB sali · [%s]/LB scendi · atterra piano · lanciarsi in volo è mortale",
                L"Contenuti tagliati", L"Elicottero (veicolo tagliato)",
                L"Caricamento del salvataggio …",
                L"Bombe incendiarie",
                L"Missioni sulla mappa", L"telefoni e auto", L"tutte, anche le frenesie",
                L"Telefono di missione", L"Auto con un lavoro", L"Frenesia omicida", L"Premio",
                L"Drive-by (da Londra 1961)",
                L"256 colori (versione DOS)", L"attivo", L"pixel grandi", L"pixel molto grandi",
                L"La grafica della città cambia al prossimo livello o caricamento", L"Texture morbide (come in GTA 2)",
                L"Mostra il mirino",
                L"Freccia gialla (obiettivo)",
                L"Freccia rossa (obiettivo)",
                L"Freccia sul personaggio sotto i ponti",
                L"La torretta del carro segue il mirino",
                L"Il livello di ricercato cala",
                L"Solo livello 1",
                L"Tutti i livelli",
            } },
        };
        constexpr int kBuiltinCount = sizeof(kBuiltin) / sizeof(kBuiltin[0]);

        std::wstring g_texts[Count];
        std::wstring g_language = L"en";
        std::vector<std::wstring> g_languages;

        // Sprachcode des Spiels (Registry-Wert "Language": 0 en, 1 fr, 2 de, 3 it, 4 jp)
        std::wstring GameLanguage()
        {
            DWORD value = 0, size = sizeof(value);
            if (RegGetValueW(HKEY_CURRENT_USER, L"SOFTWARE\\DMA Design\\Grand Theft Auto", L"Language",
                             RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS)
                return L"en";
            switch (value)
            {
            case 1: return L"fr";
            case 2: return L"de";
            case 3: return L"it";
            default: return L"en";
            }
        }

        const LangTable* Builtin(const std::wstring& code)
        {
            for (const LangTable& l : kBuiltin)
                if (code == l.code)
                    return &l;
            return nullptr;
        }

        // Neue Datei als UTF-16 anlegen, damit GetPrivateProfileStringW Umlaute korrekt liest
        void EnsureFile(const wchar_t* path)
        {
            if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
                return;
            HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f == INVALID_HANDLE_VALUE)
                return;
            std::wstring content =
                L"﻿; GTA1Plus - Texte / texts\r\n"
                L"; One section per language, chosen via [Language] in the main INI.\r\n"
                L"; Placeholders such as %s and %d must be kept.\r\n"
                L"; To add a language, simply add another section (e.g. [es]).\r\n";
            for (const LangTable& l : kBuiltin)
            {
                content += L"\r\n[";
                content += l.code;
                content += L"]\r\n";
                for (int i = 0; i < Count; ++i)
                {
                    content += kKeys[i];
                    content += L"=";
                    content += l.texts[i];
                    content += L"\r\n";
                }
            }
            DWORD written;
            WriteFile(f, content.data(), (DWORD)(content.size() * sizeof(wchar_t)), &written, nullptr);
            CloseHandle(f);
        }
    }

    void Init(const wchar_t* langFile, const wchar_t* language)
    {
        EnsureFile(langFile);

        // Fehlende Einträge der mitgelieferten Sprachen ergänzen, eigene Änderungen bleiben erhalten
        wchar_t buf[512];
        for (const LangTable& l : kBuiltin)
            for (int i = 0; i < Count; ++i)
                if (!GetPrivateProfileStringW(l.code, kKeys[i], L"", buf, 512, langFile))
                    WritePrivateProfileStringW(l.code, kKeys[i], l.texts[i], langFile);

        // Sprachen zur Auswahl: eigene Sektionen (z.B. [es]) kommen nach den mitgelieferten
        g_languages.clear();
        for (const LangTable& l : kBuiltin)
            g_languages.push_back(l.code);
        std::vector<wchar_t> names(65536);
        const DWORD n = GetPrivateProfileSectionNamesW(names.data(), (DWORD)names.size(), langFile);
        for (const wchar_t* p = names.data(); p < names.data() + n && *p; p += wcslen(p) + 1)
        {
            bool known = wcslen(p) >= 16 || _wcsicmp(p, L"auto") == 0;    // 16: Länge von Config::language
            for (const std::wstring& have : g_languages)
                known = known || _wcsicmp(have.c_str(), p) == 0;
            if (!known)
                g_languages.push_back(p);
        }

        g_language = (!language[0] || _wcsicmp(language, L"auto") == 0) ? GameLanguage() : std::wstring(language);
        const LangTable* fallback = Builtin(g_language);
        if (!fallback)
            fallback = Builtin(L"en");
        for (int i = 0; i < Count; ++i)
        {
            GetPrivateProfileStringW(g_language.c_str(), kKeys[i], fallback->texts[i], buf, 512, langFile);
            g_texts[i] = buf;
        }
        LOG("Sprache: %ls (%d zur Auswahl)", g_language.c_str(), (int)g_languages.size());
    }

    const std::vector<std::wstring>& Languages() { return g_languages; }

    const wchar_t* Get(Id id) { return g_texts[id].c_str(); }
    const wchar_t* Language() { return g_language.c_str(); }
}
