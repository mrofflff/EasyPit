EasyPit - install
=================

EasyPit is a ReShade add-on. It needs the ReShade version WITH FULL ADD-ON SUPPORT.
The normal ReShade will not load EasyPit.

1. Go to reshade.me > Download. Click the SECOND button: "Download ReShade ... with full add-on support".
   The file name ends in _Addon.exe (for example ReShade_Setup_6.9.1_Addon.exe).
2. Run it: pick AMS2AVX.exe (Steam: right-click Automobilista 2 > Manage > Browse local files),
   choose DirectX 10/11/12. Pick shaders if you like; skip the add-ons list, EasyPit needs none of them.
3. Copy EasyPit.addon64 from this zip into the game folder, next to AMS2AVX.exe.
4. In the game: Options > System > Shared Memory = Project CARS 2.
   Start a single-player session, press Home > Add-ons tab: "EasyPit" should be there and ticked.

In the car
----------
- Request a pit stop: the tyre menu opens. Pick tyres with the D-pad (or your own buttons).
  No pick = no tyre change.
- Pit button during the stop: stops the fuel and lets you go when the tyres are done.
- Fuel bar: leave at the green = enough fuel to reach the flag.
- Set your buttons in Home > Add-ons > EasyPit > Controls.

VR (optional, experimental)
Tested with SteamVR (OpenVR) only. OpenXR (for example OpenComposite or another OpenXR runtime) is not tested yet.
---------------------------
1. In the game (flat screen): Home > Add-ons > EasyPit > Work in progress > "Set up ReShade for VR", then restart.
   (In VR, SteamVR loads Windows' own dxgi.dll first, so ReShade must be dinput8.dll. The button renames
   ReShade's dxgi.dll to dinput8.dll; it works for flat screen too. Undo renames it back.)
   If the button can't do it: rename dxgi.dll to dinput8.dll in the game folder yourself.
2. The button also ticks "Show the pit menu in the VR headset" (same tab). In VR, EasyPit then writes its VR helper
   file EasyPitVR.dll (it draws the panel in the headset) next to EasyPit.addon64 by itself. Move the menu with the sliders there.
Warning: if you run ReShade's setup again later, it puts a dxgi.dll back next to dinput8.dll and the game
won't start: delete that new dxgi.dll.

If it doesn't work
------------------
- "only limited add-on functionality" at the top of ReShade: you have the normal ReShade. Install the
  one with full add-on support (step 1) over it.
- Nothing on screen: check step 4.
- Slow loading: EasyPit needs no shader effects. Tick "Load only enabled effects" in ReShade's Settings,
  or install fewer shader packages.
- Report bugs with your EasyPit.log (in the game folder).

Uninstall
---------
Delete EasyPit.addon64, EasyPitVR.dll (only there if you used VR) and EasyPit.log from the game folder.
Your ReShade stays as it is. To remove ReShade too, run ReShade's setup again and choose Uninstall.

Not affiliated with Reiza Studios or ReShade.
