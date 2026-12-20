# EasyPit – install

1. Open your AMS2 game folder (Steam: right-click Automobilista 2 > Manage > Browse local files).
2. Copy all files from this zip into that folder (next to AMS2AVX.exe). Already have a dinput8.dll there from another tool? Don't replace it, ask for help first.
3. In the game: Options > System > Shared Memory = Project CARS 2.
4. Start a single-player session. Press Home, click Skip tutorial if asked, then open the Add-ons tab: "EasyPit" should be ticked. Press Home again to close.

## In the car

- D-pad opens the tyre menu when you request a stop.
- Pit button during the stop: stops the fuel and lets you go when the tyres are done.
- Fuel bar: the minutes over it are your driving time; 0:00 is where the race clock runs out, the dashed part after it is the lap you still drive to the flag. Leave at the green = enough to reach the flag; at the end of the white box ("Back to pits") = also enough to drive back to the pits.
- Set your pit button in Home > Add-ons > EasyPit > Controls.

## If it doesn't work

- Nothing on screen: check step 3 and that ReShade's Add-ons tab shows the mod.
- Had ReShade before as dxgi.dll? Run EasyPit_setup.bat once (it turns the old one off).
- Report bugs with your EasyPit.log (game folder).
- After a game update: Home > Add-ons > EasyPit > Settings shows what still works. Green = known game version. Orange = new game version, the mod checked the game code it uses and found it unchanged. Red = changed, that part is off until the mod is updated (fuel bar, laps and the menu always work).

## Remove

Delete dinput8.dll, EasyPit.addon64, EasyPitVR.dll and ReShade.ini from the game folder (and, if you like, the other files from this zip: EasyPit_setup.bat, ReShade.ini.default, ReShade-LICENSE.txt, README.md).

ReShade 6.6.2 (BSD 3-clause, see ReShade-LICENSE.txt) included. Not affiliated with Reiza Studios or ReShade.
