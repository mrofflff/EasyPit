EasyPit 1.1 for Automobilista 2
================================
Quick pit stops: pick tyres with the D-pad, see on a clear fuel bar how much
fuel you need to reach the finish, leave the box the moment you have enough,
and choose whether the crew repairs your car.

Single player only. AI-assisted. Free and open source (MIT).

WHAT YOU NEED
-------------
- Automobilista 2 version 1.7.0.24 or 1.7.0.25 (also 1.6.9.96). On other
  versions EasyPit checks the game first and turns off what it can't confirm,
  so it never changes the game blindly.
- ReShade WITH FULL ADD-ON SUPPORT. On reshade.me this is the SECOND
  download button (the file name ends in _Addon.exe). The normal ReShade
  cannot load add-ons.
- In the game: Options > System > Shared Memory = Project CARS 2.

INSTALL
-------
1. Run the ReShade "full add-on support" setup, pick AMS2AVX.exe
   (Steam: right-click Automobilista 2 > Manage > Browse local files) and
   DirectX 10/11/12. You don't need any shader effects or ReShade add-ons.
2. Drag EasyPit.addon64 into the Automobilista 2 game folder
   (next to AMS2AVX.exe).
3. Start a single-player session and press Home. In the Add-ons tab,
   EasyPit should be there and ticked.
4. Set your buttons: Home > Add-ons > EasyPit > Controls.
   The D-pad works without setting anything. On a wheel or button box, set
   your pit button and your Repairs button there (a gamepad button doesn't
   work for Repairs yet).

UPDATING FROM 1.0: just replace EasyPit.addon64. Your settings and buttons
are kept.

HOW TO USE IT
-------------
1. Ask for a pit stop as usual. The EasyPit tyre menu pops up.
2. Pick your tyres with the D-pad. EasyPit sets them in the game's pit
   menu, together with the fuel you need to reach the finish.
   No pick = no tyre change.
3. Drive into the box. The fuel bar shows how far your fuel lasts,
   with the finish flag, the extra laps and the next rain.
4. Once the bar is past the flag, press the pit button to stop the
   refuelling. The crew finishes the tyres and sends you out.

Automatic fuel is ON by default ("Stop fuelling automatically" in
Settings > Fuel). When you ask for a stop, EasyPit works out the fuel to the
finish, and the crew stops filling at that amount by itself. This is separate
from the pit button. It also works with the tyre menu turned off, or when you
don't pick a tyre. Turn it off if you set the fuel yourself.

Your own saved pit strategies are never changed.

REPAIRS (NEW IN 1.1, WORK IN PROGRESS)
--------------------------------------
When your car is damaged, a small repair box pops up when you ask for a stop
or drive into the pits.
- ON: the crew repairs the car as your pit setup says.
- OFF: bodywork and suspension repairs are skipped, so the stop is quicker.
  The game still decides about the engine and brakes, and the crew may still
  fix the body if a part has come off.
Switch it with your Repairs button while the box shows, or with the
"Repairs" box in the Damage tab. Repairs must be on in your pit setup in the
game: EasyPit can skip repairs, but it can't turn them on for you.
In the Damage tab you can also keep the box on screen while you drive
(Repair box: Always) and move it.

VR (WORK IN PROGRESS)
---------------------
In the game (flat screen): Home > Add-ons > EasyPit > VR >
"Set up ReShade for VR", then restart the game. The button also ticks
"Show EasyPit in the VR headset". The fuel bar, the tyre menu and the repair
box then show in the headset, and you can place them in the VR tab.
(SteamVR needs ReShade as dinput8.dll; the button renames ReShade's dxgi.dll.
If it can't, rename dxgi.dll to dinput8.dll in the game folder yourself.)
Tested with SteamVR (OpenVR) only. OpenXR is not tested yet.
Note: if you run ReShade's setup again later, it puts a dxgi.dll back. Delete
that new dxgi.dll, or the game won't start.

TIPS
----
- "only limited add-on functionality" at the top of ReShade: you have the
  normal ReShade. Install the one with full add-on support over it.
- Nothing on screen: check the Shared Memory option above.
- If ReShade loads slowly, tick "Load only enabled effects" in ReShade's
  Settings, or install fewer shader packs. EasyPit needs no effects.
- Log file for bug reports: EasyPit.log in the game folder.

UNINSTALL
---------
Delete EasyPit.addon64, and EasyPitVR.dll and EasyPit.log if they are there.
ReShade stays as it is.

Bug reports and source: https://github.com/mrofflff/EasyPit
Not affiliated with Reiza Studios or ReShade.
Happy pit stops!
