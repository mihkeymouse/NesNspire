#!/bin/bash
# The in-game menu (src/ndless/menu) on the PC: every screen and state drawn into build/menu-shots/*.png through
# the real code, and what nes_menu_run returns checked for scripted key sequences.
#   tests/menu/run.sh           build, draw, check; exits 1 when a check fails
#   tests/menu/run.sh --arm     also compile the module with the calculator's compiler and print its size
# The pictures are real NES frames, made here by build/host/nes-host from a ROM under $NES_ROMS (default
# ~/nspire/build/nes-testroms): neither ROMs nor pictures are in the repository.
# The scripts' words are tests/menu/menu_test.c's. What a case must print is written out here by hand from
# src/ndless/menu/README.txt ("What the keys do"), not copied from a run.
set -u
cd "$(dirname "$0")/../.."
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
M=src/ndless/menu
OUT=build/menu-shots
SRC=$OUT/src
T=build/menu/menu-test
SOURCES="$M/nes_menu.c $M/nes_menu_screens.c $M/nspire_ui.c $M/nes_settings.c $M/nes_osd.c"
mkdir -p build/menu "$SRC"
rm -f "$OUT"/*.png "$OUT"/*.ppm

# ---- build: the module as C99 with every warning an error (but the kit's own cut-short snprintf), and the test
# with the sanitizers on
gcc -std=c99 -Wall -Wextra -pedantic -Werror -Wno-format-truncation -O1 -g -fsanitize=address,undefined \
    -fno-sanitize-recover=undefined -DNES_MENU_HOST -o $T tests/menu/menu_test.c $SOURCES || exit 1
# the frontend is C++: the two headers it sees must read as C++ too
printf '#include "%s/nes_menu.h"\n#include "%s/menu_port.h"\nint main() { nes_settings s; nes_settings_defaults(&s); return MK_COUNT + NES_MENU_QUIT + s.volume; }\n' "$PWD/$M" "$PWD/$M" \
    | g++ -std=c++11 -Wall -Wextra -Werror -fsyntax-only -x c++ - || exit 1

# ---- the pictures: Super Mario Bros. at ten moments of tests/scenes.txt's smb-1-1, and Zelda's title
make -s -f tests/Makefile build/host/nes-host || exit 1
SMB_IN="150:T,160:-,340:R,420:RA,450:R,520:RA,560:R,600:RA,640:R"
for f in 100 300 420 500 560 620 700 760 820 900; do
    [ -s $SRC/smb-$f.ppm ] || build/host/nes-host "$ROMS/smb.nes" -f $f -i "$SMB_IN" -n -p $SRC/smb-$f.ppm > /dev/null || exit 1
done
[ -s $SRC/zelda-300.ppm ] || build/host/nes-host "$ROMS/zelda.nes" -f 300 -n -p $SRC/zelda-300.ppm > /dev/null || exit 1

# ---- the games the cases open the menu on
# GAME: four saves. Slot 4 is 6 minutes old, slot 2 two hours, slot 1 three days, slot 7's time isn't known.
#       The tiles: RESUME 0, SAVE 1, SLOT 4 2, SLOT 2 3, SLOT 1 4, SLOT 7 5. The first free slot is slot 3 (the
#       host's 2: it counts from 0, the menu says them from 1).
GAME=(--picture $SRC/smb-700.ppm --slot 1:$SRC/smb-300.ppm:260000 --slot 2:$SRC/smb-420.ppm:7300
      --slot 4:$SRC/smb-560.ppm:400 --slot 7:$SRC/smb-100.ppm:0)
# FULL: all nine slots used; the oldest is slot 5 (the host's 4). Eleven tiles, four rows.
FULL=(--picture $SRC/smb-900.ppm --slot 1:$SRC/smb-100.ppm:90000 --slot 2:$SRC/smb-300.ppm:80000
      --slot 3:$SRC/smb-420.ppm:70000 --slot 4:$SRC/smb-500.ppm:60000 --slot 5:$SRC/smb-560.ppm:950000
      --slot 6:$SRC/smb-620.ppm:40000 --slot 7:$SRC/smb-700.ppm:30000 --slot 8:$SRC/smb-760.ppm:2000
      --slot 9:$SRC/smb-820.ppm:30)
# NEW: a game with no save yet
NEW=(--picture $SRC/zelda-300.ppm --title "The Legend of Zelda")
D="settings 14,2,0,0,0,0;"   # the defaults, as every case that changes nothing ends

fails=0
cases=0
err=$(mktemp)
# check NAME "WHAT IT MUST PRINT, ITS LINES JOINED BY ;" ARGS...
check() {
    local name=$1 want=$2 got
    shift 2
    got=$($T --out $OUT "$@" 2> "$err" | tr '\n' ';')
    cases=$((cases + 1))
    if [ -s "$err" ]; then
        echo "FAIL $name: it says on stderr:"; sed 's/^/     /' "$err"; fails=$((fails + 1))
    elif [ "$got" != "$want" ]; then
        echo "FAIL $name"; echo "     want: $want"; echo "     got:  $got"; fails=$((fails + 1))
    else
        echo "ok   $name"
    fi
}

# ---- how it opens, and the ways back to the game
check "opens on SAVES, RESUME picked; enter resumes" "shot saves_resume saves:0;result RESUME;$D" \
    "${GAME[@]}" menu "shot:saves_resume enter"
check "esc resumes" "result RESUME;$D" "${GAME[@]}" menu "esc"
check "menu resumes" "result RESUME;$D" "${GAME[@]}" menu "menu"
check "shift (the NES's B) is esc" "result RESUME;$D" "${GAME[@]}" menu "shift"
check "the menu key still down from opening it does nothing until let go" "at saves:0;at saves:0;result RESUME;$D" \
    "${GAME[@]}" --held menu menu "? wait:30 ? menu"
check "an arrow held when it opens doesn't move" "at saves:0;at saves:1;result RESUME;$D" \
    "${GAME[@]}" --held right menu "? right ? esc"
check "enter held when it opens doesn't resume" "at saves:0;host save 2;result RESUME;$D" \
    "${GAME[@]}" --held enter menu "? right enter"

# ---- SAVES: save
check "SAVE: enter saves to the first free slot and resumes" "shot saves_save saves:1;host save 2;result RESUME;$D" \
    "${GAME[@]}" menu "right shot:saves_save enter"
check "S on RESUME saves as SAVE does" "host save 2;result RESUME;$D" "${GAME[@]}" menu "s"
check "S on SAVE saves" "host save 2;result RESUME;$D" "${GAME[@]}" menu "right s"
check "a save that fails: said, and back on SAVE" \
    "host save 2;shot message_couldnt_save dialog:0;at saves:1;result RESUME;$D" \
    "${GAME[@]}" --fail save menu "right enter shot:message_couldnt_save enter ? esc"
check "a game with no save: RESUME and SAVE alone; SAVE to slot 1" \
    "shot saves_none saves:0;shot saves_none_save saves:1;at saves:1;at saves:1;host save 0;result RESUME;$D" \
    "${NEW[@]}" menu "shot:saves_none right shot:saves_none_save right ? down ? enter"
check "every slot used: SAVE asks to replace the oldest; no keeps it" \
    "shot saves_full_save saves:1;shot question_replace_oldest dialog:0;at saves:1;result RESUME;$D" \
    "${FULL[@]}" menu "right shot:saves_full_save enter shot:question_replace_oldest enter ? esc"
check "every slot used: SAVE, replace: over the oldest" "host save 4;result RESUME;$D" \
    "${FULL[@]}" menu "right enter right enter"

# ---- SAVES: load
check "enter on a state loads it" "shot saves_state saves:2;host load 3;result LOADED;$D" \
    "${GAME[@]}" menu "right right shot:saves_state enter"
check "the second row: down, right; the newest first" "shot saves_second_row saves:3;at saves:4;host load 0;result LOADED;$D" \
    "${GAME[@]}" menu "down shot:saves_second_row right ? enter"
check "a state whose time isn't known is last" "shot saves_time_unknown saves:5;host load 6;result LOADED;$D" \
    "${GAME[@]}" menu "down right right shot:saves_time_unknown enter"
check "a load that fails: said, and back on the state" \
    "host load 3;shot message_cant_load dialog:0;at saves:2;result RESUME;$D" \
    "${GAME[@]}" --fail load menu "right right enter shot:message_cant_load enter ? esc"

# ---- SAVES: S on a state saves over it, after a question
check "S on a state asks; no (picked first) keeps it" "shot question_replace_slot dialog:0;at saves:2;result RESUME;$D" \
    "${GAME[@]}" menu "right right s shot:question_replace_slot enter ? esc"
check "S on a state; esc on the question keeps it" "at dialog:0;at saves:2;result RESUME;$D" \
    "${GAME[@]}" menu "right right s ? esc ? esc"
check "S on a state; replace: saved over it, back to the game" \
    "shot question_replace_slot_picked dialog:1;host save 3;result RESUME;$D" \
    "${GAME[@]}" menu "right right s right shot:question_replace_slot_picked enter"

# ---- SAVES: D deletes, after a question
check "D on a state asks; no keeps it: nothing deleted, the arrows where they were" \
    "shot question_delete_slot dialog:0;shot saves_nothing_deleted saves:2;result RESUME;$D" \
    "${GAME[@]}" menu "right right d shot:question_delete_slot enter shot:saves_nothing_deleted esc"
check "D on a state; delete: gone, the arrows where they were" \
    "shot question_delete_slot_picked dialog:1;host delete 3;shot saves_deleted saves:2;host load 1;result LOADED;$D" \
    "${GAME[@]}" menu "right right d right shot:question_delete_slot_picked enter shot:saves_deleted enter"
check "del deletes as D does (left picks the other answer too)" "host delete 3;at saves:2;result RESUME;$D" \
    "${GAME[@]}" menu "right right del left enter ? esc"
check "the last state deleted: the arrows on the one before" "at saves:5;host delete 6;at saves:4;result RESUME;$D" \
    "${GAME[@]}" menu "down right right ? d right enter ? esc"
check "D on RESUME and on SAVE does nothing" "at saves:0;at saves:1;result RESUME;$D" \
    "${GAME[@]}" menu "d ? right d ? del esc"
check "a delete that fails says so" "host delete 3;shot saves_delete_failed saves:2;result RESUME;$D" \
    "${GAME[@]}" --fail delete menu "right right d right enter shot:saves_delete_failed esc"
check "the menu key on a question is esc" "at dialog:0;at saves:2;result RESUME;$D" \
    "${GAME[@]}" menu "right right d ? menu ? esc"
check "a key held through its question doesn't answer it" "at dialog:0;at dialog:0;at saves:2;result RESUME;$D" \
    "${GAME[@]}" menu "right right d*40 ? wait:5 ? esc ? esc"
check "an answer is taken only once the key that asked is let go" "at dialog:0;at dialog:0;at saves:2;result RESUME;$D" \
    "${GAME[@]}" menu "right right +d wait:3 ? enter ? -d enter ? esc"

# ---- SAVES: the arrows (nothing goes round; up from the first row is the top row)
check "left and right stop at the row's ends" "at saves:0;at saves:2;at saves:3;at saves:5;result RESUME;$D" \
    "${GAME[@]}" menu "left ? right right right ? down left left left ? right right right ? esc"
check "down stops at the last row; up from the first row is the top row" "at saves:3;at saves:0;at main:1;result RESUME;$D" \
    "${GAME[@]}" menu "down down ? up ? up ? esc"
check "four rows: the grid moves a row at a time" \
    "shot saves_nine_first saves:0;at saves:6;shot saves_nine_third_row saves:6;shot saves_nine_last_row saves:9;at saves:10;at saves:10;shot saves_nine_back_up saves:4;at saves:1;result RESUME;$D" \
    "${FULL[@]}" menu "shot:saves_nine_first down down ? shot:saves_nine_third_row down shot:saves_nine_last_row right ? right down ? up up shot:saves_nine_back_up up ? esc"
check "down from a row above a shorter last row: its last tile" "at saves:8;at saves:10;result RESUME;$D" \
    "${FULL[@]}" menu "right right down down ? down ? esc"

# ---- the top row
check "the row: left and right go round; what is under a word shows at once" \
    "shot row_saves main:1;shot row_settings main:0;shot row_quit main:3;shot row_games main:2;at main:1;at main:1;result RESUME;$D" \
    "${GAME[@]}" menu "up shot:row_saves left shot:row_settings left shot:row_quit left shot:row_games left ? right right right right ? esc"
check "the row: menu resumes" "at main:0;result RESUME;$D" "${GAME[@]}" menu "up left ? menu"
check "down from the row: the tile the arrows left" "at main:1;at saves:2;at main:1;at saves:2;result RESUME;$D" \
    "${GAME[@]}" menu "right right up ? down ? up ? enter ? esc"
check "the row with a state picked: it stays in colour, no block on it" "shot row_saves_state_in_colour main:1;result RESUME;$D" \
    "${GAME[@]}" menu "right right up shot:row_saves_state_in_colour esc"
check "GAMES: enter leaves for the game picker" "result GAMES;$D" "${GAME[@]}" menu "up right enter"
check "GAMES: down too" "result GAMES;$D" "${GAME[@]}" menu "up right down"
check "QUIT: enter quits" "result QUIT;$D" "${GAME[@]}" menu "up right right enter"
check "QUIT: down does nothing; left of SETTINGS is QUIT" "at main:3;at main:3;result QUIT;$D" \
    "${GAME[@]}" menu "up left left ? down ? enter"

check "a held arrow repeats: after 0.4 s, 15 a second (ten words along in a second)" "at main:3;result RESUME;$D" \
    "${GAME[@]}" menu "up right*60 ? esc"

# ---- SETTINGS: the tiles (VOLUME 0, SCREEN SIZE 1, FRAMESKIP 2, FPS COUNTER 3, PALETTE 4, EDGES 5, KEYS 6,
# RESET GAME 7, ABOUT 8). A host line is the settings as the host is told of a change: volume, screen size,
# frameskip, fps counter, palette, edges.
S="up left down"   # from RESUME: the row, SETTINGS, into its tiles
check "SETTINGS: down goes into the tiles; esc back to the row, then to the game" \
    "at main:0;shot settings Settings:0;at main:0;result RESUME;$D" "${GAME[@]}" menu "up left ? down shot:settings esc ? esc"
check "SETTINGS: enter goes in too; menu comes back as esc does" "at Settings:0;at main:0;result RESUME;$D" \
    "${GAME[@]}" menu "up left enter ? menu ? menu"
check "the tiles' arrows: left and right in order, going round; down from the last row goes round; up from the first is the row" \
    "at Settings:6;at Settings:0;at Settings:6;at Settings:0;at Settings:4;at Settings:1;at main:0;result RESUME;$D" \
    "${GAME[@]}" menu "$S left ? right ? down down ? down ? right right right right ? up ? up ? esc"
check "up within the tiles; back into them on the tile the arrows left" "at Settings:6;at Settings:4;at main:0;at Settings:2;result RESUME;$D" \
    "${GAME[@]}" menu "$S down down ? up right ? left left up ? down ? esc esc"

check "VOLUME is a range: enter, left and right, enter keeps it; and put back" \
    "shot settings_volume_changing Settings:0;host changed 15,2,0,0,0,0;host changed 16,2,0,0,0,0;shot settings_volume_16 Settings:0;at Settings:0;host changed 15,2,0,0,0,0;host changed 14,2,0,0,0,0;shot settings_volume_back Settings:0;result RESUME;$D" \
    "${GAME[@]}" menu "$S enter shot:settings_volume_changing right right shot:settings_volume_16 enter ? enter left left enter shot:settings_volume_back esc esc"
check "VOLUME: esc puts it back as it was" \
    "host changed 15,2,0,0,0,0;host changed 16,2,0,0,0,0;host changed 17,2,0,0,0,0;host changed 14,2,0,0,0,0;at Settings:0;result RESUME;$D" \
    "${GAME[@]}" menu "$S enter right right right esc ? esc esc"
check "VOLUME: up or down keeps the value and moves on" "host changed 15,2,0,0,0,0;at Settings:3;result RESUME;settings 15,2,0,0,0,0;" \
    "${GAME[@]}" menu "$S enter right down ? esc esc"
check "VOLUME stops at 0; a held arrow changes it 15 times a second" \
    "at Settings:0;$(for n in 1 2 3 4 5 6 7 8 9 10; do printf 'host changed %d,2,0,0,0,0;' $n; done)shot settings_volume_10_changing Settings:0;result RESUME;settings 10,2,0,0,0,0;" \
    "${GAME[@]}" --set 0,2,0,0,0,0 menu "$S enter left ? right*60 shot:settings_volume_10_changing enter esc esc"
check "VOLUME stops at 20" "host changed 20,2,0,0,0,0;shot settings_volume_20 Settings:0;result RESUME;settings 20,2,0,0,0,0;" \
    "${GAME[@]}" --set 19,2,0,0,0,0 menu "$S enter right right right enter shot:settings_volume_20 esc esc"
check "SCREEN SIZE: enter is the next of its three, round to where it was" \
    "shot settings_screen_stretch Settings:1;host changed 14,0,0,0,0,0;shot settings_screen_original Settings:1;host changed 14,1,0,0,0,0;shot settings_screen_fit Settings:1;host changed 14,2,0,0,0,0;at Settings:1;result RESUME;$D" \
    "${GAME[@]}" menu "$S right shot:settings_screen_stretch enter shot:settings_screen_original enter shot:settings_screen_fit enter ? esc esc"
check "FRAMESKIP (on MORE) is a range of five: there and back, stopping at its ends" \
    "shot more Settings:6;shot settings_frameskip_auto More:0;shot settings_frameskip_changing More:0;host changed 14,2,1,0,0,0;shot settings_frameskip_off More:0;host changed 14,2,2,0,0,0;shot settings_frameskip_1 More:0;host changed 14,2,3,0,0,0;host changed 14,2,4,0,0,0;shot settings_frameskip_3 More:0;host changed 14,2,3,0,0,0;host changed 14,2,2,0,0,0;host changed 14,2,1,0,0,0;host changed 14,2,0,0,0,0;at More:0;result RESUME;$D" \
    "${GAME[@]}" menu "$S down down shot:more enter shot:settings_frameskip_auto enter shot:settings_frameskip_changing right shot:settings_frameskip_off right shot:settings_frameskip_1 right right right shot:settings_frameskip_3 left left left left left enter ? esc esc esc"
M="$S down down enter"   # Settings' last tile, MORE
check "MORE: esc and menu back to its tile; up and down go round its tiles, not to the row" \
    "at More:0;at Settings:6;at More:3;at More:0;at Settings:6;result RESUME;$D" \
    "${GAME[@]}" menu "$M ? esc ? enter up ? up ? menu ? esc esc"
check "FPS COUNTER: enter turns it on, enter again off" \
    "at Settings:2;host changed 14,2,0,1,0,0;shot settings_fps_on Settings:2;host changed 14,2,0,0,0,0;shot settings_fps_off Settings:2;result RESUME;$D" \
    "${GAME[@]}" menu "$S right right ? enter shot:settings_fps_on enter shot:settings_fps_off esc esc"
check "PALETTE: NTSC and back" \
    "host changed 14,2,0,0,1,0;shot settings_palette_ntsc Settings:3;host changed 14,2,0,0,0,0;shot settings_palette_default Settings:3;result RESUME;$D" \
    "${GAME[@]}" menu "$S down enter shot:settings_palette_ntsc enter shot:settings_palette_default esc esc"
check "EDGES (on MORE): hidden and back" \
    "host changed 14,2,0,0,0,1;shot settings_edges_hidden More:1;host changed 14,2,0,0,0,0;shot settings_edges_shown More:1;result RESUME;$D" \
    "${GAME[@]}" menu "$M right enter shot:settings_edges_hidden enter shot:settings_edges_shown esc esc esc"
check "every setting at its other end: the longest values fit their tiles" \
    "shot settings_all_changed Settings:0;shot more_all_changed More:0;result RESUME;settings 20,0,4,1,1,1;" \
    "${GAME[@]}" --set 20,0,4,1,1,1 menu "$S shot:settings_all_changed down down enter shot:more_all_changed esc esc esc"
check "ABOUT (on MORE): the page; esc or menu back to its tile" \
    "shot more_about_tile More:4;shot about About:0;at About:0;at More:4;result RESUME;$D" \
    "${GAME[@]}" menu "$M left shot:more_about_tile enter shot:about enter ? menu ? esc esc esc"
check "RESET GAME (on MORE) asks; keep playing (picked first) goes back to the tile" \
    "shot more_reset_tile More:3;shot question_reset dialog:0;at More:3;result RESUME;$D" \
    "${GAME[@]}" menu "$M right right right shot:more_reset_tile enter shot:question_reset enter ? esc esc esc"
check "RESET GAME; reset" "shot question_reset_picked dialog:1;result RESET;$D" \
    "${GAME[@]}" menu "$M right right right enter right shot:question_reset_picked enter"
check "FAST FORWARD (on MORE): Toggle; enter: Hold, kept" \
    "shot more_ff_toggle More:2;host changed 14,2,0,0,0,0;shot more_ff_hold More:2;result RESUME;${D}fast forward hold;" \
    "${GAME[@]}" menu "$M right right shot:more_ff_toggle enter shot:more_ff_hold esc esc esc"

# ---- KEYS: a line each thing a key does (17), then RESET KEYS. Enter, then a key: that key is the line's only one;
# tab, then a key: one more; del: none; esc while a key is waited for: nothing changes. A key another line has is
# asked about ("Keep" picked first). The menu keeps a key. With a controller in, left / right: its buttons.
# What a case prints after the settings: the lines whose keys aren't NesNspire's ("keys A=K1,K2 pad A=B1,B2").
K="$S down right enter"   # KEYS, its first line (Up)
check "KEYS: the page; up and down along the list, going round; esc back to its tile" \
    "shot settings_keys_tile Settings:4;shot keys_up keys:0;shot keys_down keys:1;shot keys_right keys:3;shot keys_a keys:4;shot keys_b keys:5;shot keys_start keys:6;shot keys_select keys:7;shot keys_menu keys:10;shot keys_reset keys:17;at keys:0;at keys:17;at Settings:4;result RESUME;$D" \
    "${GAME[@]}" menu "$S down right shot:settings_keys_tile enter shot:keys_up down shot:keys_down down down shot:keys_right down shot:keys_a down shot:keys_b down shot:keys_start down shot:keys_select down down down shot:keys_menu down down down down down down down shot:keys_reset down ? up ? esc ? esc esc"
check "KEYS: enter, then a key: A's only key; tab, then a key: a second; del on B: none" \
    "shot keys_press_a keys_set:4;host changed 14,2,0,0,0,0;host changed 14,2,0,0,0,0;shot keys_a_two keys:4;host changed 14,2,0,0,0,0;shot keys_b_none keys:5;result RESUME;${D}keys 4=50,51 pad 4=6,8;keys 5=0,0 pad 5=5,7;" \
    "${GAME[@]}" menu "$K down down down down enter shot:keys_press_a key:50 tab key:51 shot:keys_a_two down del shot:keys_b_none esc esc esc"
check "KEYS: esc while a key is waited for: nothing changes" "at keys_set:4;at keys:4;result RESUME;$D" \
    "${GAME[@]}" menu "$K down down down down enter ? esc ? esc esc esc"
check "KEYS: another line's key is asked about; Keep changes nothing, Use moves it" \
    "shot question_key dialog:0;at keys:4;host changed 14,2,0,0,0,0;result RESUME;${D}keys 4=23,0 pad 4=6,8;keys 12=0,0 pad 12=10,0;" \
    "${GAME[@]}" menu "$K down down down down enter key:23 shot:question_key enter ? enter key:23 right enter esc esc esc"
check "KEYS: the menu keeps a key: not cleared, not taken by another line" \
    "shot keys_menu_kept keys:10;at keys:4;result RESUME;$D" \
    "${GAME[@]}" menu "$K up up up up up up up up del shot:keys_menu_kept down down down down down down down down down down down down enter key:102 ? esc esc esc"
check "KEYS: RESET KEYS asks; Reset puts every key back" \
    "host changed 14,2,0,0,0,0;shot question_reset_keys dialog:1;host changed 14,2,0,0,0,0;shot keys_reset_done keys:17;result RESUME;$D" \
    "${GAME[@]}" menu "$K down down down down del up up up up up enter right shot:question_reset_keys enter shot:keys_reset_done esc esc esc"
check "KEYS with a controller in: right shows its buttons; enter, then a button; a key is no button" \
    "shot keys_controller keys:0;shot keys_wait_button keys_set:4;host changed 14,2,0,0,0,0;shot keys_controller_a keys:4;at keys:4;result RESUME;${D}keys 4=122,0 pad 4=16,0;" \
    "${GAME[@]}" --pad "Xbox 360 Controller" menu "$K right shot:keys_controller down down down down enter key:50 shot:keys_wait_button pad:16 shot:keys_controller_a left ? esc esc esc"

# ---- CONTROLLER: the controllers that are in, a line each; with none, what to do
check "CONTROLLER: none" "shot controller_none Controller:0;at Settings:5;result RESUME;$D" \
    "${GAME[@]}" menu "$S down right right enter shot:controller_none esc ? esc esc"
check "CONTROLLER: two in, USB and Bluetooth" "shot controller_two Controller:0;at Controller:1;result RESUME;$D" \
    "${GAME[@]}" --pad "Xbox 360 Controller" --btpad "DualSense Wireless Controller" menu "$S down right right enter shot:controller_two down ? esc esc esc"

# ---- BLUETOOTH (a host with it): the tile after CONTROLLER; the page: its switch and SEARCH, the devices under
# them (PAIRED, FOUND). Enter on a found one pairs it, on a connected one disconnects; the switch is kept.
check "BLUETOOTH: the tile, the page; down into the list; disconnect, pair; the switch off and kept" \
    "shot settings_bt_tile Settings:6;shot bluetooth Bluetooth:0;at Bluetooth:3;host disconnect A0:5A:5D:11:22:33;at Bluetooth:5;host pair 98:B6:E9:44:55:66;shot bluetooth_paired Bluetooth:4;at Bluetooth:0;host bluetooth off;host changed 14,2,0,0,0,0;shot bluetooth_off Bluetooth:0;at Settings:6;result RESUME;${D}bluetooth off;" \
    "${GAME[@]}" --bt menu "$S down down shot:settings_bt_tile enter shot:bluetooth down ? enter down ? enter shot:bluetooth_paired up up ? enter shot:bluetooth_off esc ? esc esc"
check "BLUETOOTH: del on a paired one asks first; Forget" \
    "shot question_forget dialog:0;host forget A0:5A:5D:11:22:33;result RESUME;$D" \
    "${GAME[@]}" --bt menu "$S down down enter down del shot:question_forget right enter esc esc esc"
check "BLUETOOTH: on SEARCH, right and left between the tiles; up from them goes round to the list's last" \
    "at Bluetooth:1;at Bluetooth:0;at Bluetooth:8;result RESUME;$D" \
    "${GAME[@]}" --bt menu "$S down down enter right ? left ? up ? esc esc esc"
# ---- a Disk System game: DISK is the first tile (the side in the drive); enter puts the next side in, after the
# last none, then the first again. The other tiles are one place on.
check "DISK: side A, enter: side B, enter: no disk, enter: side A again" \
    "shot settings_disk Settings:0;host disk 1;shot settings_disk_b Settings:0;host disk -1;shot settings_disk_out Settings:0;host disk 0;at Settings:0;result RESUME;$D" \
    "${GAME[@]}" --disk 2:0 menu "$S shot:settings_disk enter shot:settings_disk_b enter shot:settings_disk_out enter ? esc esc"
check "DISK on four sides (two disks): disk 2 side A after disk 1 side B" \
    "host disk 2;shot settings_disk_2a Settings:0;host disk 3;host disk -1;result RESUME;$D" \
    "${GAME[@]}" --disk 4:1 menu "$S enter shot:settings_disk_2a enter enter esc esc"
check "DISK on one side; VOLUME is the second tile, MORE the eighth" \
    "host disk -1;at Settings:1;host changed 15,2,0,0,0,0;at Settings:7;at More:0;result RESUME;settings 15,2,0,0,0,0;" \
    "${GAME[@]}" --disk 1:0 menu "$S enter right ? enter right enter left left ? enter ? esc esc esc"

# ---- names that don't fit
check "a game's name too long for the band is cut" "shot saves_long_title saves:0;result RESUME;$D" \
    "${GAME[@]}" --title "Kirby's Adventure and a Subtitle Much Too Long for One Line of the Band" menu "shot:saves_long_title esc"

# ---- over the game: the fps and the message
check "the fps readout and the message, and the message's clock" "osd clock ok;" --picture $SRC/smb-700.ppm osd

# ---- the settings inside the program file, on a copy of a file
cp build/host/nes-host build/menu/program-copy.tns
check "the settings' round trip through the program file" "settings round trip ok;" settings build/menu/program-copy.tns
cases=$((cases + 1))
if cmp -s -n "$(stat -c %s build/host/nes-host)" build/host/nes-host build/menu/program-copy.tns; then
    echo "ok   the program's own bytes are as they were"
else
    echo "FAIL the program's own bytes changed"; fails=$((fails + 1))
fi
rm -f build/menu/program-copy.tns "$err"

# ---- the shots as PNG, twice the size (as gpSP's reference shots are)
python3 -I - "$OUT" <<'PY' || exit 1
import glob, os, sys
from PIL import Image
n = 0
for p in sorted(glob.glob(os.path.join(sys.argv[1], '*.ppm'))):
    im = Image.open(p)
    im.resize((640, 480), Image.NEAREST).save(p[:-4] + '.png')
    os.remove(p)
    n += 1
print('%d screens in %s' % (n, sys.argv[1]))
PY

# ---- the calculator's compiler (--arm): that it compiles there, how big it is, what it needs from outside
if [ "${1:-}" = --arm ]; then
    . "$HOME/nspire/build/env.sh"
    mkdir -p build/menu/arm
    for c in $SOURCES; do
        nspire-gcc -std=gnu99 -Wall -Wno-format-truncation -O2 -marm -march=armv5te -mtune=arm926ej-s -ffunction-sections \
            -fdata-sections -c $c -o build/menu/arm/$(basename $c .c).o || exit 1
    done
    echo "the calculator's build (nspire-gcc -O2 -marm -march=armv5te -mtune=arm926ej-s):"
    arm-none-eabi-size -t build/menu/arm/*.o
    echo "what it takes from outside itself:"
    arm-none-eabi-nm -u build/menu/arm/*.o | grep ' U ' | awk '{ print $2 }' | sort -u | \
        grep -v -x -f <(arm-none-eabi-nm --defined-only build/menu/arm/*.o | awk 'NF == 3 { print $3 }' | sort -u) | tr '\n' ' '
    echo
fi

if [ $fails -ne 0 ]; then echo "menu: $fails of $cases checks FAILED"; exit 1; fi
echo "menu: all $cases checks pass"
