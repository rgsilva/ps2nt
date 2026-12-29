# GUI-mode setup of the Workstation CD, Typical, no network, to the first logon. Buttons are clicked by position
# (a text search also finds "Next" in message texts); text fields are filled by keyboard focus. Texts are
# MS Sans Serif 8 as drawn on the screen. @CDKEY@: nt/cdkey-wks.txt.
@wait Welcome to the Windows NT Setup Wizard
@shot gui-05-wizard
@clickat 424 393
@wait Click the kind of Setup you prefer
@sleep 5
@shot gui-05b-setup-options
@clickat 424 393
@wait Please type your full name in the box below
@sleep 5
@type PS2 User\tps2nt
@sleep 3
@shot gui-06-name
@clickat 424 393
@wait Please locate your 20 digit
@sleep 5
@type @CDKEY@
@sleep 3
@clickat 424 393
@wait Windows NT needs a Computer Name to identify your
@sleep 5
@type PS2NT
@sleep 3
@clickat 424 393
@wait Please enter a password of 14 characters or less
@sleep 5
@clickat 424 393
@wait Setup can create an emergency repair disk
@sleep 5
@click do not create an emergency repair disk
@sleep 3
@clickat 424 393
@wait Windows NT comes with a variety of
@sleep 5
@shot gui-09-components
@clickat 424 393
# part 2: networking
@wait To begin installing Windows NT Networking
@sleep 5
@clickat 424 393
@wait Windows NT needs to know how this computer should
@sleep 5
@click not connect this computer to a network at this time
@sleep 3
@shot gui-10-network
@clickat 424 393
# part 3: finishing setup
@wait Setup is almost finished
@sleep 5
@clickat 424 393
@wait Automatically adjust clock for daylight saving changes
@shot gui-11-timezone
@click Close
@wait The system found the following video adapter in your
@shot gui-12-display-detected
@clickat 239 295
@wait 640 by 480 pixels
@sleep 5
@shot gui-13-display-page
@click Test
@wait The new mode will be tested
@sleep 3
@clickat 297 297
@wait Did you see the test bitmap properly
@shot gui-14-display-test-question
@click Yes
@wait To save the settings you have just tested
@sleep 3
@clickat 324 292
@sleep 10
@clickat 219 447
@gone 640 by 480 pixels
@wait Windows NT 4.00 has been installed successfully
@shot gui-15-installed
@clickat 320 277
# installed system
@log ARC: restart (Reboot), restart 2
