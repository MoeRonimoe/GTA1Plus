===============================================================================
  GTA1Plus - modern comfort features for Grand Theft Auto (1997, Windows)
===============================================================================

GTA1Plus adds a pause menu with a city map, GPS, a minimap, save games,
twin-stick and controller support and more to the original GTA and the
London expansions. It does not change any game files: it is a plugin that
is loaded into the running game.


-------------------------------------------------------------------------------
  SUPPORTED GAME VERSIONS
-------------------------------------------------------------------------------

  GTA.exe 1.0.0.1 (October 1997, e.g. the "Ready2Play" package,
  also GTA_Intro.exe) ..................................... all features
  GTA_London.exe (London 1969) ............ all features except portrait colours
  GTA_London_1961.exe (London 1961) ....... all features except portrait colours
  Grand Theft Auto.exe (Rockstar Classics release, 2002, folder WINO)
  .................................................................. all features

  Not supported:
  - the DOS version (e.g. in DOSBox)

With an unknown game version the game starts normally, just without the
mod's features.


-------------------------------------------------------------------------------
  INSTALLATION
-------------------------------------------------------------------------------

1. Copy the contents of this folder into your game folder (the folder that
   contains GTA.exe):

     dsound.dll                          -> next to GTA.exe
     scripts\GTA1Plus.asi                -> into the "scripts" subfolder
     scripts\GTA1Plus_PlayerColors.png   -> into the "scripts" subfolder

   Create the "scripts" folder if it does not exist yet.

2. Start the game. On the first start the mod creates GTA1Plus.ini
   (settings) and GTA1Plus_lang.ini (texts) in the scripts folder.

About dsound.dll: this is a small loader. It passes all sound calls on to
Windows unchanged and loads every .asi file from the scripts folder. It works
together with the CD music replacement (winmm.dll) of the Ready2Play package.

  - If your game folder already has a dsound.dll from another mod, back it up
    before you replace it.
  - If you already use another ASI loader that loads the scripts folder, you
    only need the scripts folder. Note: the Ultimate ASI Loader by
    ThirteenAG crashes the game together with the Ready2Play music
    replacement, which is why GTA1Plus brings its own loader.

ROCKSTAR CLASSICS RELEASE (2002): the game is WINO\Grand Theft Auto.exe.
If that folder already has the Ultimate ASI Loader (ddraw.dll, for example
from the widescreen fix), only copy the two files from "scripts" into
WINO\scripts; dsound.dll is not needed there. This is the tested setup.
In that setup the mod also removes the flicker of half-drawn pictures,
enlarges the main menu, which the game draws small into the top left corner,
to the screen height, and enlarges the game's own displays (score, lives,
weapon, phone messages), which get tiny at high resolutions. All three can
be changed in GTA1Plus.ini under [Display] (FrameBuffer, ScaleMenu,
HudScale); the HUD size is also in the pause menu under "GTA1Plus options".

LINUX / STEAM DECK (WINE, PROTON): the Windows versions of the game run in
Wine, and the mod with them. Two things are different from Windows:
  - Wine ignores DLLs next to the game unless told otherwise, so the game
    starts without the mod. In Steam, add this line under Properties ->
    General -> Launch Options:

      WINEDLLOVERRIDES="dsound,ddraw,winmm=n,b" %command%

    In other launchers set the environment variable WINEDLLOVERRIDES to
    dsound,ddraw,winmm=n,b. If scripts/GTA1Plus.log appears after a start,
    the mod is loaded.
  - "Error 257.426 Please run 'Settings' first (error: open registry key)"
    comes from the game itself: its settings do not exist yet in this Wine
    prefix. Run Settings.exe from the game folder once and close it with OK.
    It has to be the same prefix as the game. Steam gives every non-Steam
    shortcut a prefix of its own, so do not add Settings.exe as a second
    shortcut: change the target of the game's shortcut to Settings.exe,
    start it once, press OK and change the target back.

UNINSTALL: delete dsound.dll and the GTA1Plus files in the scripts folder.
Your saves are in scripts\GTA1Plus_saves.


-------------------------------------------------------------------------------
  FEATURES
-------------------------------------------------------------------------------

PAUSE MENU (Esc)
  - City map with your position, mission targets and your own waypoints.
    Paint shops, bomb shops and car cranes are marked with icons.
  - Missions on the map: a phone for your employer's phones, a car for
    parked cars that come with a job when you get in, a skull for kill
    frenzies (the secret missions). Done missions disappear. In the options
    (Display) or with [Features] Missions: 0 = off (default), 1 = phones
    and cars, 2 = also kill frenzies.
  - Vice City: the prize crate after a kill frenzy is marked on the map
    and the GPS leads you to it.
  - Briefings: read the last phone and pager messages of the level again.
  - Progress: score against the level's target, missions passed, secrets
    found, lives and multiplier on one page.
  - Save game / Load game (see below).
  - GTA1Plus options: change the mod's settings while you play.
  - Quit level.
  Works with keyboard, mouse and controller.

GPS AND MINIMAP
  - A route along the roads to your waypoint or the current mission target,
    on the map and on the minimap.
  - A blue arrow at the top of the screen points to the next turn.
  - The game's own arrows can be hidden, each kind on its own: the yellow
    arrow to the mission target, the red arrow some missions use and the
    arrow on your character below bridges and roofs (GTA1Plus options,
    Display). Map, minimap and GPS keep showing the mission target.
  - Round minimap (key N), in a screen corner of your choice; size and
    zoom in the pause menu. It moves aside for the game's own display in
    its corner (weapon and armour at the top, mission messages at the
    bottom).

SAVE GAMES
  - One save per level and character.
  - Saving works between missions, not while a phone mission is running.
  - Saving and loading work on foot only. The game saves automatically
    after every completed mission, as soon as you get out of your vehicle.
  - When you start a level that has a save, the mod offers to load it. This
    comes a few seconds after the level starts, once the game has set the
    level up (weapon crates, bomb shop doors, mission gates, car cranes).
  - Loading from the pause menu during a level first restarts the level
    behind a loading screen and then loads the save, so nothing from the
    current session stays behind (characters a mission has already placed,
    wanted level). Crates are as they were when you saved, and a phone that
    was ringing rings again right away.
  - A save keeps the mission progress, score, multiplier, lives, weapons,
    firebombs, armour and your position. Buildings destroyed by missions
    are back after loading.
  - Vehicles that start a mission when you get in (such as the coach in
    Liberty City) stand where they stood when you saved, even if they were
    destroyed or driven away in a failed attempt. Characters the script has
    placed (such as Sonetti's right-hand man in Liberty City) are back where
    they stood. Saves from earlier GTA1Plus versions do not contain all of
    this yet: save once more.

CONTROLS
  - Twin-stick: walk with WASD in screen directions and aim with the mouse.
    Optionally W walks towards the crosshair instead (S away from it, A and
    D sideways around it).
    Optionally drive with WASD too.
    The crosshair and the cursor for looking around in vehicles can be
    hidden (aiming still works).
  - Controllers: Xbox pads (XInput) and PS4/PS5 or other DirectInput pads,
    in levels and in the main menu.
  - Controller vibration for your shots, hits, crashes and explosions
    nearby, with adjustable strength (Xbox pads, PS4 pads over USB or
    Bluetooth).
  - Weapon switching with Q/E or the mouse wheel.
  - Tank turret follows the mouse (optional, off by default): in a tank the
    turret turns towards the crosshair, or where the right stick points.
    The original way still works: steer with the horn key (Tab) held down.
    In GTA1 the gun itself only fires during a kill frenzy, as in the
    original game; in London it always fires.

CAMERA
  - Look ahead with the mouse (towards the screen edge) or the right stick.
  - Steadier camera: follows the character more closely instead of drifting
    behind (the hex patch shared by amilmand on GTAforums, applied in
    memory).
  - Optional fixed camera height in vehicles, e.g. always zoomed out.
  - Optional camera height on foot: three steps that show more of the
    surroundings, up to the view from a fast car.
  - Ground under bridges: where the map has nothing under a bridge, the
    ground of the neighbouring fields is drawn instead of smeared leftovers.
  - Optional larger traffic range: new cars appear further outside the
    screen, so you have more time to react.
  - Tilted camera (prototype, off by default): a view in the style of
    GTA Chinatown Wars that tilts the picture so you see further ahead and
    turns it with your vehicle. The picture gets softer; needs 32-bit colour.
  - 256 colours (optional, off by default): the 8-bit artwork of the DOS
    version, which is still in the game folder, and the whole picture in its
    palette. Two more steps add coarse pixels. The artwork changes with the
    next level start or loaded save.
  - Smooth textures (optional, off by default): soft textures and sprites as
    in GTA 2. The higher the resolution, the more it shows.

GAMEPLAY
  - Health shown as five hearts below the score.
  - Put out fires: when you burn, press jump to roll on the ground.
    A kill frenzy or mission no longer fails just because you caught fire.
    In the original game burning is certain death.
  - Drive-by (optional, off by default): as in GTA London 1961, the fire
    key in a car or on a motorcycle shoots your weapon diagonally forward -
    hold it to keep firing. In London it replaces the game's own drive-by,
    whose shots hit your own vehicle.
  - Wanted level wears off (optional, off by default): as in GTA2, it drops
    by one level after 30 seconds without a new crime. The time stands still
    while a police car that is after you is within about six blocks. Only
    the first level or all of them; seconds in GTA1Plus.ini
    ([Gameplay] WantedDecaySeconds).
  - Damage instead of instant death: a pistol or machine gun bullet costs
    your character part of the health (35 % and 20 %) instead of killing at
    once, and punches now hurt (10 %, for you and for others). Other
    characters still die from one bullet. Adjustable in the pause menu
    (GTA1Plus options, Gameplay); 100 / 100 / 0 is the original game.
    While you have armour, a bullet only takes one armour point. This now
    also goes for two cases where the original game showed armour that did
    not protect you: armour you keep with a get-out-of-jail card after being
    busted in a vehicle, and the armour of the SUCKMYROCKET cheat.
  - Drive through trees, lamp posts and signs: as in GTA2, tree trunks,
    lamp posts and the posts of road signs and traffic lights no longer
    stop your vehicle. Trees and lamps are lifted a little for that, so
    tree tops look slightly bigger.
  - Extra time for timed missions: adds seconds to every mission countdown
    (and to kill frenzies), e.g. for London 1961. Set it in the pause menu
    (GTA1Plus options, Gameplay); off = original game.
  - Steering aid: as in GTA2 the car straightens itself along the street
    when you let go of the steering, so it keeps its lane and a short tap
    becomes a lane change. The original game does this only when the car
    is almost straight already. Strength (gentle, medium, strong) in the
    pause menu (GTA1Plus options, Gameplay); off = original behaviour.
  - Trams in San Andreas: the game has tram lines in the streets of San
    Andreas and the trams themselves, but they were switched off. Now four
    trams run on two loops and stop at the crossings, each stop marked
    with the game's unused tram stop sign. From the next level start;
    can be switched off in the pause menu (GTA1Plus options, Cut Content).
  - Firebomb, the weapon cut from GTA1: some pistol and machine-gun crates
    hold a red petrol can - break the crate open and pick it up for five
    firebombs. In the weapon cycle the firebomb comes after the
    flamethrower; fire throws it at the crosshair, where it explodes.
    Can be switched off in the pause menu (GTA1Plus options, Cut Content).
  - Helicopter, the vehicle cut from GTA1: four of them stand on open
    squares in every city (marked on the map). On the ground it only
    crawls; the weapon keys (E / Q, RB / LB) climb and descend, and it
    keeps drifting, so brake in time. Below the rooftops it crashes into
    buildings and bridges, and touching down too fast ends in a crash.
    Plain building roofs are no landing pad. Bailing out high up is fatal.
    Can be switched off in the pause menu (GTA1Plus options, Cut Content).
  - Quick retry: after "MISSION FAILED" the phone of the mission rings again
    right away. Rewards already paid in the failed attempt are not paid again.
  - Busted: the multiplier is not halved.
  - The four female characters can be picked in every language version.
  - Your character's colours match the portrait you picked (GTA1 only).

LANGUAGES
  English, German, French and Italian - by default the game's language.
  More can be added in scripts\GTA1Plus_lang.ini (see the end of this file).


-------------------------------------------------------------------------------
  CONTROLS
-------------------------------------------------------------------------------

  Action                       Keyboard / mouse        Controller (PS / Xbox)
  ---------------------------  ----------------------  -------------------------
  Pause menu                   Esc                     Options / Start
  Map                          M                       Share / Back
  Minimap on/off               N                       R3
  Move / steer                 WASD or arrow keys      Left stick or D-pad
  Aim / look around            Mouse                   Right stick
  Fire                         Left click or Ctrl      R2 / RT or Circle / B
  Accelerate / brake           W / S                   R2 / L2
                                                       (or D-pad up / down)
  Enter / exit vehicle         F or Enter              Triangle / Y
  Jump / handbrake             Space                   Cross / A
                                                       (on foot also Square / X)
  Roll when burning            Space                   Cross / A
  Horn (in vehicles)           Tab                     Square / X or Circle / B
  Previous / next weapon       Q / E or mouse wheel    L1 / R1

The keys from the game's own control settings keep working as well.
Main menu with a controller: D-pad or stick to navigate, Cross/A or Options
to confirm, Circle/B to go back.


-------------------------------------------------------------------------------
  SETTINGS
-------------------------------------------------------------------------------

Most settings can be changed in the pause menu under "GTA1Plus options".
They are saved in scripts\GTA1Plus.ini. Settings marked with * in the menu
take effect after restarting the game.

In the INI file every feature can be switched off on its own (0 = off,
1 = on), and keys can be changed under [Keys]. Each setting is explained
in the file.

Texts can be changed or translated in scripts\GTA1Plus_lang.ini. For a new
language copy the [en] section, rename it (e.g. [es]) and translate the
texts; after restarting the game it can be picked in the options (or set
with Language=es in GTA1Plus.ini). Missing entries are shown in English.


-------------------------------------------------------------------------------
  TROUBLESHOOTING
-------------------------------------------------------------------------------

  - The mod writes a log file, scripts\GTA1Plus.log (in German). Its first
    lines show whether your game version was recognised ("erkannt").
  - The game does not start after installing: remove dsound.dll and check
    whether another mod already uses that file name.
  - Twin-stick and the controller can be switched off in the options if you
    prefer the original controls.


-------------------------------------------------------------------------------
  CREDITS
-------------------------------------------------------------------------------

  GTA1Plus by MoeRonimoe.
  Steadier camera: hex patch shared by amilmand on GTAforums, applied in
  memory.
  Ultimate ASI Loader by ThirteenAG: the ASI plugin format and loading from
  the scripts folder follow its conventions.
  Grand Theft Auto (c) 1997 DMA Design / Rockstar Games. This mod is a fan
  project and not affiliated with Rockstar Games.
