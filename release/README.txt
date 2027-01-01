EasyPit 1.2.1 for Automobilista 2
==================================
Quick pit stops: pick tyres with the D-pad, see how much fuel you need to
reach the finish, and leave the box when you have enough.

Free and open source (MIT). AI-assisted.

HOW IT WORKS
------------
1. Request a pit stop while driving. The EasyPit tyre menu pops up.
2. Pick your tyres with the D-pad: press a direction, then the same one
   again to confirm. No pick = no tyre change. EasyPit also sets the fuel
   you need to reach the finish.
3. Drive into the box and watch the fuel bar fill toward the finish flag.
4. Wait, or press your pit button to stop refuelling early. The crew lets
   you go once your tyres are done. Some cars get fuel first and tyres
   after, others get both at once.

Your own pit strategies stay as they are.

WHAT YOU NEED
-------------
- Automobilista 2, version 1.7.1.1 (1.7.0.24 to 1.7.1.0 work too).
  Single player only.
- ReShade WITH FULL ADD-ON SUPPORT: the SECOND download button on
  reshade.me (the file name ends in _Addon.exe). The normal ReShade can't
  load EasyPit.

INSTALL
-------
1. Run the ReShade setup, pick AMS2AVX.exe and DirectX 10/11/12.
   You don't need any shader effects.
   (To find the game folder in Steam: right-click Automobilista 2 >
   Manage > Browse local files.)
2. Drag EasyPit.addon64 into the game folder, next to AMS2AVX.exe.
3. In the game, set Options > System > Shared Memory to "Project CARS 2".
   Without it, nothing shows on track.
4. Start a single-player session and press the Home key. This opens the
   ReShade menu. EasyPit should be ticked in the Add-ons tab.

UPDATING: just replace EasyPit.addon64. Your settings and buttons are kept.
Coming from 1.1 on a gamepad? Set your pit button once (see below).

SET YOUR BUTTONS
----------------
1. In AMS2's control settings, give "Request Pitstop" a button.
2. Press Home > Add-ons > EasyPit > Controls. Click "Pit button" and press
   the button you want. Use the same one as in step 1.

The D-pad works from the start. You can change any button the same way, on a
gamepad, wheel, button box or keyboard. It doesn't matter if AMS2 uses that
device or not. A pedal works too, but only for "Pit button" and
"Custom release button".

AUTOMATIC FUEL
--------------
On by default: the crew stops at the fuel you need to reach the finish.
It also works without a tyre pick, or with the tyre menu turned off.
To set the fuel yourself, turn off "Stop fuelling automatically" in
Settings > Fuel.

REPAIRS (WORK IN PROGRESS)
--------------------------
When your car is damaged, a small repair box pops up when you request a stop
or drive into the pits. Switch it in the Damage tab, or with your own
button (set "Repairs" in Controls).
- ON: the crew repairs the car as your pit setup in the game says.
- OFF: bodywork and suspension repairs are skipped, so the stop is quicker.
  The game still decides about the engine and brakes, and the crew may still
  fix the body if a part has come off.
Repairs must be on in your pit setup in the game. EasyPit can skip them, but
it can't turn them on for you.

VR (WORK IN PROGRESS)
---------------------
On the flat screen, press Home > Add-ons > EasyPit > VR > "Set up ReShade
for VR", then restart the game. In the VR tab you can
place the fuel bar, the tyre menu and the repair box.
Tested with SteamVR only, not OpenXR.

IF SOMETHING DOESN'T WORK
-------------------------
- Nothing shows on track: check Shared Memory (Install, step 3), and that
  you're in a single-player session. EasyPit's menu tells you if Shared Memory
  is off.
- You can't leave the box early: check that "Pit button" is set in Controls.
  If you use a pedal, let go of it when you stop, then push it again.
- The tyre menu doesn't open: check that "Request Pitstop" has a button in
  AMS2. The menu opens when you request the stop, not when you enter the pits.
- ReShade says "only limited add-on functionality": you have the normal
  ReShade. Install the one with full add-on support over it.
- ReShade loads slowly: tick "Load only enabled effects" in its Settings.
- The VR button doesn't work: rename dxgi.dll to dinput8.dll in the game
  folder yourself.
- The game won't start after you ran ReShade's setup again (VR only): delete
  the new dxgi.dll it added to the game folder.
- After a game update: EasyPit checks the game first and turns off what it
  can't confirm, so some things may not work until EasyPit is updated.
- Still stuck? Send me EasyPit.log from the game folder in a private message
  on OverTake.

UNINSTALL
---------
Delete EasyPit.addon64 (and EasyPitVR.dll and EasyPit.log if they're there).
ReShade stays as it is.

Source code: https://github.com/mrofflff/EasyPit
Not affiliated with Reiza Studios or ReShade.
Happy pit stops!
