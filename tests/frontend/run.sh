#!/bin/bash
# NesNspire's calculator frontend on the PC: src/ndless/InfoNES_System_Ndless.cpp, the menu, the pacer and the
# core as the calculator gets them, with tests/frontend/fake_platform.cpp for the hardware (a scripted keypad, a
# clock, the LCD's two layouts) and the sanitizers on. Not a test of the hardware layer (src/ndless/
# nes_platform.cpp), which only a calculator runs, nor of the USB device layer (src/ndless/dev): tests/frontend/
# fake_devices.c stands in for it (a scripted sound adapter that takes what the frontend mixes, and a check of the
# order of the frontend's calls into the layer).
#   tests/frontend/run.sh       builds, runs the cases, writes build/frontend-shots/*.png; exits 1 on a failure
set -u
cd "$(dirname "$0")/../.."
ROMS=${NES_ROMS:-$HOME/nspire/build/nes-testroms}
B=build/frontend
OUT=build/frontend-shots
mkdir -p $B $OUT
rm -f $OUT/*.png $OUT/*.ppm
SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
M=src/ndless/menu
set -e
for c in $M/nes_menu.c $M/nes_menu_screens.c $M/nspire_ui.c $M/nes_settings.c $M/nes_osd.c src/ndless/pacer.c \
         src/ndless/nes_sound.c src/ndless/rom_source.c tests/frontend/fake_devices.c; do
    gcc -std=gnu99 -O1 -g $SAN $([ "${c#src/ndless/menu}" = "$c" ] && echo -Wall || echo -w) -c $c -o $B/$(basename $c .c).o
done
# (the USB drive's rows and paths in the list: src/ndless/drive_list.h)
gcc -std=gnu99 -O1 -g $SAN -Wall -c src/ndless/drive_list.c -o $B/drive_list.o
# games in zip files: the zip reader, with the PC's zlib
gcc -std=gnu99 -O1 -g $SAN -Wall -c src/ndless/rom_zip.c -o $B/rom_zip.o
# the mapper's variables are read and written as one block by NES_State: neither is instrumented
g++ -O1 -g -w -Isrc -fno-toplevel-reorder -c src/InfoNES_Mapper.cpp -o $B/mapper.o
tools/check_mapper_state.sh nm $B/mapper.o > /dev/null
g++ -O1 -g -w -Isrc -c src/NES_State.cpp -o $B/state.o
g++ -O1 -g $SAN -w -Isrc -Itests/frontend/fake -Dmain=frontend_main -c src/ndless/InfoNES_System_Ndless.cpp -o $B/frontend.o
g++ -O1 -g $SAN -w -Isrc -o $B/frontend-test tests/frontend/fake_platform.cpp $B/frontend.o \
    src/InfoNES.cpp src/K6502.cpp src/InfoNES_pAPU.cpp src/NES_Video.cpp $B/mapper.o $B/state.o \
    $B/nes_menu.o $B/nes_menu_screens.o $B/nspire_ui.o $B/nes_settings.o $B/nes_osd.o $B/pacer.o $B/drive_list.o \
    $B/nes_sound.o $B/rom_source.o $B/fake_devices.o $B/rom_zip.o -lz
set +e

bad=0
# run NAME LAYOUT COST SCRIPT [expected exit]: a fresh calculator folder with two games
run() {
    local name=$1 layout=$2 cost=$3 script=$4 want=${5:-0}
    local d=$B/calc-$name
    if [ -z "${KEEP:-}" ]; then
        rm -rf "$d"; mkdir -p "$d"
        cp "$ROMS/smb.nes" "$d/Mario.nes.tns"; cp "$ROMS/smb3.nes" "$d/Mario3.nes.tns"
        head -c 300000 /dev/urandom > "$d/NesNspire.tns"
    fi
    ASAN_OPTIONS=detect_leaks=0 $B/frontend-test "$d/NesNspire.tns" $layout $cost $OUT "$script" > $B/$name.out 2>&1
    local rc=$?
    if [ $rc != $want ]; then echo "frontend: $name FAILED (exit $rc)"; tail -15 $B/$name.out; bad=1
    else echo "frontend: $name ok: $(tail -1 $B/$name.out)"; fi
    # every case: the frontend called the device layer in the order it requires (fake_devices.c)
    if ! grep -q "devices: contract ok" $B/$name.out; then
        echo "frontend: $name: the device calls"; grep "devices:" $B/$name.out; bad=1
    fi
}
expect() {   # expect NAME WORDS: a line of the case's output or its log
    if ! grep -q -- "$2" $B/$1.out $B/calc-$1/InfoNES.log 2>/dev/null; then echo "frontend: $1: no '$2'"; bad=1; fi
}

# The list, a game, its menu, a save, play on, the state back from the menu, quit from the menu.
# Mario: start at 3 s, run right; menu at 9 s: enter on RESUME's neighbour SAVE (right, enter) saves; play on;
# menu again at 13 s, down to the state's tile... (SAVES opens on RESUME: right = SAVE, right again = the state)
GAME="500:ENTER,600:-,3500:ENTER,3600:-,5000:RIGHT,6000:RIGHT+CTRL,6400:RIGHT"
run play-l landscape 300 "200:=l-list,$GAME,8000:=l-game,9000:MENU,9100:-,9600:=l-menu,9700:RIGHT,9800:-,10000:=l-menu-save,10100:ENTER,10200:-,11000:=l-saved,12500:RIGHT,13000:MENU,13100:-,13500:RIGHT,13600:-,13800:RIGHT,13900:-,14200:=l-menu-state,14300:ENTER,14400:-,15000:=l-loaded,16000:HOME"
expect play-l "ROM loaded"
run play-p portrait 300 "200:=p-list,$GAME,8000:=p-game,9000:MENU,9100:-,9600:=p-menu,9700:RIGHT,9800:-,10100:ENTER,10200:-,11000:=p-saved,13000:MENU,13100:-,13500:RIGHT,13600:-,13800:RIGHT,13900:-,14300:ENTER,14400:-,15000:=p-loaded,16000:HOME"

# The keys outside the menu: S saves, L loads, P changes the palette, tab fast forwards; then the menu's
# settings (left of SAVES in the top row: up, left, down, ...) are left alone; GAMES goes back to the list and
# the other game starts; On leaves.
run keys landscape 300 "500:ENTER,600:-,3500:ENTER,3600:-,5000:RIGHT,7000:RIGHT+S,7100:RIGHT,7500:=k-saved,9000:L,9100:-,9500:=k-loaded,10000:P,10100:-,10500:=k-ntsc,11000:TAB,13000:-,13500:=k-after-ff,14000:HOME"
expect keys "Shutdown rc=0"

# A calculator too slow for 60 pictures (a drawn frame costs 1.4 frames' time): the pacer leaves pictures out and
# the game keeps its speed; with the fps counter on (SETTINGS) the readout is on the picture.
run slow portrait 760 "500:ENTER,600:-,3500:ENTER,3600:-,5000:RIGHT,9000:=s-game,12000:HOME"

# The menu's settings. SETTINGS' tiles: VOLUME, SCREEN SIZE, FRAMESKIP / FPS COUNTER, PALETTE, EDGES / KEYS,
# RESET GAME, ABOUT. From the open menu: up (the top row), left (SETTINGS), down (VOLUME).
# SCREEN SIZE to ORIGINAL, FPS COUNTER on, EDGES hidden; back in the game the picture is 256 wide between black
# borders with the readout over the left one; S's message goes over the border too and both leave it black
# again; then FIT.
TO_SETTINGS="9000:MENU,9100:-,9500:UP,9600:-,9800:LEFT,9900:-,10100:DOWN,10200:-"
SET="$TO_SETTINGS,10400:RIGHT,10500:-,10700:ENTER,10800:-,11000:DOWN,11100:-,11300:LEFT,11400:-,11600:ENTER,11700:-,11900:RIGHT,12000:-,12200:RIGHT,12300:-,12500:ENTER,12600:-,12800:=X-settings,13000:ESC,13100:-,13300:ESC,13400:-"
REST="15000:=X-original,15500:S,15600:-,16000:=X-original-saved,21000:=X-original-after,22000:MENU,22100:-,22500:UP,22600:-,22800:LEFT,22900:-,23100:DOWN,23200:-,23400:RIGHT,23500:-,23700:ENTER,23800:-,24000:ESC,24100:-,24300:ESC,24400:-,25500:=X-fit,26000:HOME"
START="500:ENTER,600:-,3500:ENTER,3600:-,5000:RIGHT"
run sizes-l landscape 300 "$START,${SET//X/zl},${REST//X/zl}"
run sizes-p portrait 300 "$START,${SET//X/zp},${REST//X/zp}"
# the settings were kept in the program's file: a second start of the same folder has them (FIT, counter on)
KEEP=1 run sizes-p portrait 300 "$START,9000:=zp-again,9500:HOME"

# KEYS and ABOUT (down twice from VOLUME: KEYS; right twice: ABOUT), RESET GAME (asks; any arrow picks RESET)
run pages landscape 300 "$START,$TO_SETTINGS,10400:DOWN,10500:-,10700:DOWN,10800:-,11000:ENTER,11100:-,11400:=m-keys,11500:ESC,11600:-,11800:RIGHT,11900:-,12100:RIGHT,12200:-,12400:ENTER,12500:-,12800:=m-about,12900:ESC,13000:-,13200:LEFT,13300:-,13500:ENTER,13600:-,13900:=m-reset-ask,14000:RIGHT,14100:-,14300:ENTER,14400:-,16500:=m-after-reset,17000:HOME"

# GAMES: back to the list (enter still down as it opens must not start a game), the other game, QUIT leaves.
run games landscape 300 "$START,9000:MENU,9100:-,9500:UP,9600:-,9800:RIGHT,9900:-,10100:ENTER,10600:-,11000:=g-list,11200:DOWN,11300:-,11500:ENTER,11600:-,16000:ENTER,16100:-,19000:=g-mario3,20000:MENU,20100:-,20500:UP,20600:-,20800:RIGHT,20900:-,21100:RIGHT,21200:-,21400:=g-quit,21500:ENTER,21600:-"
expect games "ROM selected: .*Mario3.nes.tns"

# A slow calculator with the counter on (the settings of sizes-p's folder are not this one's: set here)
run slow-fps portrait 760 "$START,$TO_SETTINGS,10400:DOWN,10500:-,10700:ENTER,10800:-,11000:ESC,11100:-,11300:ESC,11400:-,16000:=s-fps,17000:HOME"

# USB sound (fake_devices.c's pretend adapter). Mario with the adapter plugged in at 4 s: the chip's samples are
# made from then on (735 a frame), not in the menu (9 to 10 s), on through fast forward (tab, 11 to 12.5 s), not
# while the adapter is out (13 to 14 s), again after. The same keys with no adapter give the same pictures (the
# sound chip switched on and off between frames changes nothing the game sees): compared 3 s after each message.
SOUND="$START,8000:=X-play,9000:MENU,9100:-,9500:=X-menu,10000:ESC,10100:-,11000:RIGHT+TAB,12500:RIGHT,13500:-,17500:=X-end,18000:HOME"
FAKE_DEVICES="4000:audio,13000:noaudio,14000:audio" FAKE_SOUND_OUT=$B/sound.s16 run sound landscape 300 "${SOUND//X/u}"
run sound-none landscape 300 "${SOUND//X/v}"
expect sound "devices: audio at 40[0-9][0-9] ms"
expect sound "samples [1-9][0-9]* (a frame: 735..735), peak [1-9]"
expect sound "(fast forward [1-9]"
expect sound "clipped 0, left!=right 0"
expect sound "sound switched [5-9] times, pushed while muted 0"
expect sound-none "with sound 0 (fast forward 0), samples 0 "
for shot in play end; do
    cmp -s $OUT/u-$shot.ppm $OUT/v-$shot.ppm || { echo "frontend: sound: the picture at '$shot' differs from the run without sound"; bad=1; }
done
# what the adapter got is sound, not a constant: its spectrum has the music's notes (a rough look: many distinct values)
python3 - $B/sound.s16 <<'PY' || bad=1
import sys, array
a = array.array('h'); a.frombytes(open(sys.argv[1], 'rb').read())
left = a[0::2]
if len(left) < 100000 or len(set(left)) < 200:
    print('frontend: sound: %d samples, %d distinct values: not a game\'s sound' % (len(left), len(set(left)))); sys.exit(1)
print('frontend: sound: %d samples taken, %d distinct values, mean %d' % (len(left), len(set(left)), sum(left) // len(left)))
PY

# The fast screen (fake_platform.cpp's "fast": an older CX's 8-bit frames through the LCD's palette). The same
# keys as sound-none give the same pictures, in the game and in the menu over it; no frame changes its colours
# while it may still be seen (the fake platform's own check). Then SETTINGS has an eleventh... a tenth tile,
# SCREEN MODE (down three times from VOLUME): enter makes it 16-bit, the game goes on as on any landscape
# screen, enter again and the frames are 8-bit again.
run fast fast 300 "${SOUND//X/f}"
for shot in play menu end; do
    cmp -s $OUT/f-$shot.ppm $OUT/v-$shot.ppm || { echo "frontend: fast: the picture at '$shot' differs from the 16-bit screen's"; bad=1; }
done
expect fast "fast screen: 8-bit frames"
TO_MODE="$TO_SETTINGS,10400:DOWN,10500:-,10700:DOWN,10800:-,11000:DOWN,11100:-"
run fast-mode fast 300 "$START,$TO_MODE,11300:=fm-tile,11400:ENTER,11500:-,11800:=fm-16,12000:ESC,12100:-,12300:ESC,12400:-,14000:=fm-game-16,15000:MENU,15100:-,15500:UP,15600:-,15800:LEFT,15900:-,16100:DOWN,16200:-,16400:DOWN,16500:-,16700:DOWN,16800:-,17000:DOWN,17100:-,17400:ENTER,17500:-,17800:=fm-fast,18000:ESC,18100:-,18300:ESC,18400:-,20000:=fm-game-fast,20500:HOME"

# USB controllers (fake_devices.c's pretend pads). Player 1's controller does what the keypad does: the game
# started from the title with its Start, run right, jump with the right face button; the picture at 8 s is the
# keypad's of the same script (sound-none's v-play). Home opens the menu (the game pauses; the bottom face button
# goes back), R1 saves, L1 loads. Player 2's controller reaches the game as the NES's second pad, button by
# button: up 10, down 20, left 40, right 80, Start 08, Select 04, bottom and left 02 (B), right and top 01 (A),
# left with right nothing.
PAD="3500:p1=START,3600:p1=,5000:p1=RIGHT,9000:p1=HOME,9100:p1=,10000:p1=SOUTH,10100:p1=,10500:p1=R1,10600:p1=,13500:p1=L1,13600:p1="
P2="15000:p2=UP,15100:p2=DOWN,15200:p2=LEFT,15300:p2=RIGHT,15400:p2=START,15500:p2=SELECT,15600:p2=SOUTH,15700:p2=,15800:p2=WEST,15900:p2=EAST,16000:p2=,16100:p2=NORTH,16200:p2=LEFT+RIGHT+UP,16300:p2="
FAKE_DEVICES="$PAD,$P2" run pad landscape 300 "500:ENTER,600:-,8000:=w-play,9500:=w-menu,11000:=w-saved,14000:=w-loaded,17000:HOME"
# (player 1: the list's enter still down as the game starts, then the controller's Start, right, and Home, which
# the game doesn't see; the two write brackets are R1's save and L1's load)
expect pad "player 1's pad as the game got it: 08 00 08 00 80 00$"
expect pad "player 2's pad as the game got it: 10 20 40 80 08 04 02 00 02 01 00 01 10 00$"
expect pad "pauses 2; write brackets 2;"
cmp -s $OUT/w-play.ppm $OUT/v-play.ppm || { echo "frontend: pad: the picture at 8 s differs from the keypad's"; bad=1; }

# Bluetooth (fake_devices.c's made-up devices; the page and its tile are the menu's own code). Off at first: the
# tile says so, the page is its switch alone. Enter turns it on: the list. Down to the Pro Controller (Search, the
# connected DualSense, the controller without a name, then it), enter pairs it: it is under PAIRED and still the
# picked line; enter again disconnects it; del asks, and the second answer forgets it. Esc: the tile says what is
# connected. The switch is a setting: the next run starts with Bluetooth on.
TO_BT="$TO_SETTINGS,10400:DOWN,10500:-,10700:DOWN,10800:-,11000:DOWN,11100:-,11300:=b-tile,11400:ENTER,11500:-,11800:=b-off"
BT_ON="12000:ENTER,12100:-,12600:=b-on,12700:DOWN,12800:-,13000:DOWN,13100:-,13300:DOWN,13400:-,13600:DOWN,13700:-,13900:=b-picked"
BT_PAIR="14000:ENTER,14100:-,14500:=b-paired,14700:ENTER,14800:-,15100:DEL,15200:-,15500:=b-ask,15600:RIGHT,15700:-,15900:ENTER,16000:-,16400:=b-forgot"
FAKE_BT=1 run bluetooth landscape 300 "$START,$TO_BT,$BT_ON,$BT_PAIR,16600:ESC,16700:-,17000:=b-tile-on,17200:ESC,17300:-,17500:ESC,17600:-,18500:HOME"
expect bluetooth "devices: bt off at the start"
expect bluetooth "devices: bt switch on"
expect bluetooth "devices: bt pair Pro Controller"
expect bluetooth "devices: bt disconnect Pro Controller"
expect bluetooth "devices: bt forget Pro Controller"
expect bluetooth "devices: bt on at the end"
KEEP=1 FAKE_BT=1 run bluetooth landscape 300 "$START,9000:HOME"
expect bluetooth "devices: bt on at the start"

# The USB flash drive (fake_devices.c's pretend drive: a folder on the PC, plugged in and pulled out by the
# script; the calculator's side is gpSP's nspire_drive.c, which tests/drive.sh runs on FAT images).
# A drive's folder: NES/ with three games (one named as on a PC, one as on the calculator, one with letters
# outside ASCII), an empty folder, and at the top a game with a battery and a file that is no game.
drive_make() {
    local f=$B/drive-$1
    rm -rf "$f"; mkdir -p "$f/NES" "$f/Other"
    cp "$ROMS/smb.nes" "$f/NES/Mario.nes"; cp "$ROMS/smb3.nes" "$f/NES/Mario3.nes.tns"
    cp "$ROMS/smb.nes" "$f/NES/Crème brûlée.nes"; cp "$ROMS/zelda.nes" "$f/Zelda (USA).nes"
    echo "not a game" > "$f/notes.txt"
    ( cd "$f" && find . | sort && find . -type f | sort | xargs -d '\n' sha256sum ) > $B/drive-$1.sums
}
drive_same() {   # nothing on the drive was written, added or removed
    ( cd "$B/drive-$1" && find . | sort && find . -type f | sort | xargs -d '\n' sha256sum ) | cmp -s - $B/drive-$1.sums ||
        { echo "frontend: $1: the drive's files are not as they were"; bad=1; }
}
have() {   # have NAME FILE-PATTERN: a file of the case's calculator folder
    compgen -G "$B/calc-$1/$2" > /dev/null || { echo "frontend: $1: no file $2 on the calculator's side"; ls $B/calc-$1; bad=1; }
}
# The reference: Mario from the calculator, started at 4.5 s (no drive driver: the list as it always was).
PLAY="4500:ENTER,4600:-,7500:ENTER,7600:-,9000:RIGHT"
run drive-ref landscape 300 "$PLAY,12000:=c-play,15000:=c-later,15500:HOME"
# The list has the drive's row above the games and starts on the first game. Up, enter: the drive's top (its two
# folders, then its game; notes.txt is not listed). Enter on NES/: its three games; down to Mario, whose details
# are read from the drive when it has stayed picked. Enter at 4.5 s: the game is read from the drive and plays as
# the calculator's copy does (the same picture 7.5 s later). S saves a state: beside the program, under the name
# the calculator's copy has. Nothing asks the drive anything while the game runs, and nothing is written to it.
TO_NES="300:UP,400:-,600:=X-row,700:ENTER,800:-,1000:=X-top,1100:ENTER,1200:-,1500:=X-nes"
drive_make drive
FAKE_DRIVE=$B/drive-drive run drive landscape 300 "200:=d-list,${TO_NES//X/d},1600:DOWN,1700:-,2200:=d-mario,$PLAY,12000:=d-play,12500:RIGHT+S,12600:RIGHT,13500:=d-saved,14000:HOME"
expect drive "ROM selected: usb:/NES/Mario.nes$"
expect drive "SRAM path: $B/calc-drive/Mario.nes.srm"
expect drive "ROM loaded"
expect drive "drive asked [0-9]* times (0 inside a game): 2 folders listed, 3 files opened"
have drive Mario.nes.st1.tns
drive_same drive
cmp -s $OUT/d-play.ppm $OUT/c-play.ppm || { echo "frontend: drive: the game from the drive is not the picture of the calculator's copy"; bad=1; }
# A game with a battery from the drive's top (down twice: after the two folders): its battery save and its state
# are files on the calculator; the next run finds them (the list's SRAM and STA, "SRAM loaded").
drive_make drive-save
ZELDA="300:UP,400:-,700:ENTER,800:-,1100:DOWN,1200:-,1400:DOWN,1500:-,1900:=X-zelda,2000:ENTER,2100:-,6000:=X-play,6500:S,6600:-,7500:HOME"
FAKE_DRIVE=$B/drive-drive-save run drive-save landscape 300 "${ZELDA//X/e}"
expect drive-save "ROM selected: usb:/Zelda (USA).nes$"
expect drive-save "SRAM saved"
have drive-save "Zelda (USA).nes.srm"
have drive-save "Zelda (USA).nes.st1.tns"
KEEP=1 FAKE_DRIVE=$B/drive-drive-save run drive-save landscape 300 "${ZELDA//X/e2}"
expect drive-save "SRAM loaded"
drive_same drive-save
# A name the calculator may not hold as it is (letters outside ASCII): the game is listed (its letters as ?),
# loads, and its state is a file under a name in ASCII with a sum of the real name.
drive_make drive-name
FAKE_DRIVE=$B/drive-drive-name run drive-name landscape 300 "${TO_NES//X/n},2000:ENTER,2100:-,6000:S,6100:-,7000:HOME"
expect drive-name "ROM selected: usb:/NES/Crème brûlée.nes$"
expect drive-name "ROM loaded"
have drive-name "Cr_me br_l_e.nes-[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f].st1.tns"
drive_same drive-name
# The drive pulled out while its game runs (10 s): the game goes on, said once on the message line; 5 s later
# the picture is the calculator's copy's again. GAMES from the menu: the drive's list is back with the drive's
# line where its rows were. The drive plugged in again (19 s): opened and listed from its top; Mario3 (named with
# .tns) starts from it.
drive_make drive-out
FAKE_DRIVE=$B/drive-drive-out FAKE_DEVICES="10000:nodrive,19000:drive" run drive-out landscape 300 "${TO_NES//X/o},1600:DOWN,1700:-,$PLAY,10500:=o-removed,15000:=o-later,16000:MENU,16100:-,16500:UP,16600:-,16800:RIGHT,16900:-,17100:ENTER,17600:-,18500:=o-gone,19500:=o-back,19700:ENTER,19800:-,20100:DOWN,20200:-,20400:DOWN,20500:-,20900:=o-mario3,21000:ENTER,21100:-,26000:=o-play3,27000:HOME"
expect drive-out 'devices: said "USB drive removed; game is in memory" at 100[0-9][0-9] ms'
expect drive-out "ROM selected: usb:/NES/Mario3.nes.tns$"
expect drive-out "(0 inside a game)"
expect drive-out "out 1 times"
expect drive-out "Shutdown rc=0"
cmp -s $OUT/o-later.ppm $OUT/c-later.ppm || { echo "frontend: drive-out: the game after its drive went is not the calculator's copy's picture"; bad=1; }
cmp -s $OUT/o-removed.ppm $OUT/o-later.ppm && { echo "frontend: drive-out: no message on the picture"; bad=1; }
drive_same drive-out
# The drive pulled out while its list is up (2 s): the drive's line, no rows. Esc: the calculator's list, on the
# drive's row; down, and Mario from the calculator plays as ever (the reference's picture).
drive_make drive-list
FAKE_DRIVE=$B/drive-drive-list FAKE_DEVICES="2000:nodrive" run drive-list landscape 300 "${TO_NES//X/l},2500:=l-gone,3000:ESC,3100:-,3400:=l-calc,3500:DOWN,3600:-,$PLAY,12000:=l-play,12500:HOME"
expect drive-list "ROM selected: $B/calc-drive-list/Mario.nes.tns"
cmp -s $OUT/l-play.ppm $OUT/c-play.ppm || { echo "frontend: drive-list: the calculator's game after the drive went is not the reference's picture"; bad=1; }
# The drive pulled out in the middle of a game's load (after 20000 of Mario's 40976 bytes): the drive's reason in
# a box, then the drive's list again (no drive); esc twice leaves the program in order.
drive_make drive-load
FAKE_DRIVE=$B/drive-drive-load FAKE_DRIVE_PULL=20000 run drive-load landscape 300 "${TO_NES//X/q},1600:DOWN,1700:-,4500:ENTER,4600:-,5500:=q-after,6000:ESC,6100:-,6500:=q-calc,7000:ESC,7100:-"
expect drive-load "MSGBOX NesNspire: The USB drive was removed while the game was loading. Replug it and try again."
expect drive-load "ROM load failed"
expect drive-load "Shutdown rc=0"
# A drive that can't be opened (a card reader without its card): its line; enter tries again and it is listed.
# No drive at the start and one plugged in later: the row's line, then the drive's list by itself.
drive_make drive-bad
FAKE_DRIVE=$B/drive-drive-bad FAKE_DRIVE_BAD=1 run drive-bad landscape 300 "300:UP,400:-,700:ENTER,800:-,1200:=r-bad,1500:ENTER,1600:-,2000:=r-retried,2500:ESC,2600:-,3000:ESC,3100:-"
drive_make drive-late
FAKE_DRIVE=$B/drive-drive-late FAKE_DRIVE_OUT=1 FAKE_DEVICES="2500:drive" run drive-late landscape 300 "300:UP,400:-,600:=t-row,700:ENTER,800:-,1200:=t-none,3000:=t-in,3500:ESC,3600:-,4000:ESC,4100:-"
expect drive-late "devices: drive in at 25[0-9][0-9] ms"
expect drive-late "1 folders listed"
# No game on the calculator: the list is the drive's row alone (not "No ROM Files found"), and a game starts
# from the drive.
drive_make drive-only
rm -rf $B/calc-drive-only; mkdir -p $B/calc-drive-only; head -c 300000 /dev/urandom > $B/calc-drive-only/NesNspire.tns
KEEP=1 FAKE_DRIVE=$B/drive-drive-only run drive-only landscape 300 "300:=y-list,700:ENTER,800:-,1100:ENTER,1200:-,1500:DOWN,1600:-,2000:ENTER,2100:-,6000:=y-play,6500:HOME"
expect drive-only "ROM selected: usb:/NES/Mario.nes$"
expect drive-only "ROM loaded"
# A zip on the drive, under the name it was downloaded with (no .tns): the drive's one row; it is read through
# the drive and unpacked, and plays as the calculator's plain copy does (the reference's picture). Its state is
# a file on the calculator, named after the zip.
if ls "$ROMS"/zips/Super\ Mario\ Bros.\ \(World\).zip > /dev/null 2>&1; then
    rm -rf $B/drive-drive-zip; mkdir -p $B/drive-drive-zip
    cp "$ROMS/zips/Super Mario Bros. (World).zip" $B/drive-drive-zip/
    FAKE_DRIVE=$B/drive-drive-zip run drive-zip landscape 300 "300:UP,400:-,700:ENTER,800:-,1500:=z-top,$PLAY,12000:=z-play,12500:RIGHT+S,12600:RIGHT,13500:HOME"
    expect drive-zip "ROM selected: usb:/Super Mario Bros. (World).zip$"
    expect drive-zip "ROM loaded"
    have drive-zip "Super Mario Bros. (World).zip.st1.tns"
    cmp -s $OUT/z-play.ppm $OUT/c-play.ppm || { echo "frontend: drive-zip: the zipped game from the drive is not the picture of the calculator's copy"; bad=1; }
else
    echo "frontend: drive-zip: left out (no downloaded zips under $ROMS/zips)"
fi
# Games in zip files (src/ndless/rom_zip.c). The folder's Mario is a zip, Mario.zip.tns: the downloaded one as it
# is (deflated, a text file beside the game), then one that stores the game. play-l's keys: the list shows the
# zip as it shows the plain file, the game comes to the same pictures, the state saved from the menu is the
# zip's own file (Mario.zip.st1.tns), the very bytes the plain game's state has, and loads.
ZIPPLAY="200:=X-list,$GAME,8000:=X-game,9000:MENU,9100:-,9600:=X-menu,9700:RIGHT,9800:-,10000:=X-menu-save,10100:ENTER,10200:-,11000:=X-saved,12500:RIGHT,13000:MENU,13100:-,13500:RIGHT,13600:-,13800:RIGHT,13900:-,14200:=X-menu-state,14300:ENTER,14400:-,15000:=X-loaded,16000:HOME"
zip_folder() {   # zip_folder NAME ZIP: a fresh calculator folder whose Mario is that zip
    local d=$B/calc-$1
    rm -rf "$d"; mkdir -p "$d"
    cp "$2" "$d/Mario.zip.tns"; cp "$ROMS/smb3.nes" "$d/Mario3.nes.tns"
    head -c 300000 /dev/urandom > "$d/NesNspire.tns"
}
python3 - "$ROMS" $B <<'PY' || { echo "frontend: zip: the test zips were not made"; bad=1; }
import sys, zipfile
roms, out = sys.argv[1:3]
with zipfile.ZipFile(out + '/stored.zip', 'w', zipfile.ZIP_STORED) as z:
    z.writestr('Super Mario Bros. (World).nes', open(roms + '/smb.nes', 'rb').read())
with zipfile.ZipFile(out + '/zelda.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    z.writestr('Legend of Zelda, The (USA).nes', open(roms + '/zelda.nes', 'rb').read())
whole = open(out + '/stored.zip', 'rb').read()
open(out + '/cut.zip', 'wb').write(whole[:len(whole) - 30])
PY
zip_folder zip-d "$ROMS/zips/Super Mario Bros. (World).zip"
KEEP=1 run zip-d landscape 300 "${ZIPPLAY//X/zd}"
zip_folder zip-s $B/stored.zip
KEEP=1 run zip-s landscape 300 "${ZIPPLAY//X/zs}"
for z in zd zs; do
    for shot in list game menu menu-save saved menu-state loaded; do
        cmp -s $OUT/$z-$shot.ppm $OUT/l-$shot.ppm || { echo "frontend: zip: the picture $z-$shot differs from the plain game's l-$shot"; bad=1; }
    done
done
for z in zip-d zip-s; do
    expect $z "ROM selected: .*Mario.zip.tns"
    expect $z "Loading details: title=Mario region=NTSC mapper=0 prg=32KB chr=8KB"
    expect $z "ROM loaded"
    cmp -s $B/calc-$z/Mario.zip.st1.tns $B/calc-play-l/Mario.nes.st1.tns || { echo "frontend: $z: Mario.zip.st1.tns is not the plain game's state"; bad=1; }
done
# The program started again on the zip's folder and on a copy of play-l's: the list says both games have a state,
# and L, at the game's title, loads the one made from the zip in the run before as it loads the plain game's.
rm -rf $B/calc-zip-plain; cp -r $B/calc-play-l $B/calc-zip-plain
AGAIN="200:=X-list,500:ENTER,600:-,2800:=X-title,3000:L,3100:-,4500:=X-loaded,5000:HOME"
KEEP=1 run zip-d landscape 300 "${AGAIN//X/zda}"
KEEP=1 run zip-plain landscape 300 "${AGAIN//X/zpa}"
for shot in list loaded; do
    cmp -s $OUT/zda-$shot.ppm $OUT/zpa-$shot.ppm || { echo "frontend: zip: started again, the picture zda-$shot differs from the plain game's zpa-$shot"; bad=1; }
done
cmp -s $OUT/zda-list.ppm $OUT/zd-list.ppm && { echo "frontend: zip: the list does not say the zip has a state"; bad=1; }
cmp -s $OUT/zda-loaded.ppm $OUT/zda-title.ppm && { echo "frontend: zip: started again, L changed nothing: the state did not load"; bad=1; }
# A game with a battery in a zip: its save is the zip's own file (Zelda.zip.srm), written at the exit and read
# at the next start.
rm -rf $B/calc-zip-save; mkdir -p $B/calc-zip-save
cp $B/zelda.zip $B/calc-zip-save/Zelda.zip.tns; head -c 300000 /dev/urandom > $B/calc-zip-save/NesNspire.tns
KEEP=1 run zip-save landscape 300 "200:=zv-list,500:ENTER,600:-,4000:=zv-game,4500:HOME"
expect zip-save "Loading details: title=Zelda region=Unknown mapper=1 prg=128KB chr=0KB"
expect zip-save "SRAM path: .*Zelda.zip.srm"
expect zip-save "No SRAM file present"
expect zip-save "SRAM saved"
[ "$(stat -c %s $B/calc-zip-save/Zelda.zip.srm 2>/dev/null)" = 8192 ] || { echo "frontend: zip-save: no Zelda.zip.srm of 8192 bytes"; bad=1; }
KEEP=1 run zip-save landscape 300 "200:=zv-list-again,500:ENTER,600:-,4500:HOME"
expect zip-save "SRAM loaded"
cmp -s $OUT/zv-list.ppm $OUT/zv-list-again.ppm && { echo "frontend: zip-save: the list does not say the zip has a save"; bad=1; }
# A zip that is cut short: in the list with nothing known about it; started, it ends in the reader's message
# (the log) and the box, and the program leaves with 1.
rm -rf $B/calc-zip-cut; mkdir -p $B/calc-zip-cut
cp $B/cut.zip $B/calc-zip-cut/Cut.zip.tns; head -c 300000 /dev/urandom > $B/calc-zip-cut/NesNspire.tns
KEEP=1 run zip-cut landscape 300 "200:=zc-list,500:ENTER,600:-,3000:HOME" 1
expect zip-cut "The zip file is damaged: .*Cut.zip.tns"
expect zip-cut "MSGBOX NesNspire: Failed to load ROM"
expect zip-cut "The zip file is damaged"
expect zip-cut "Loading details: title=Cut region=Unknown mapper=-1 prg=0KB chr=0KB"

# Disk System games (tests/fds/mkdisk.py's test disk: it counts its runs in a file it writes on side A, asks for
# side B, which goes in by itself, then stands still with what each step gave on the screen). Demo.fds.tns is
# the list's first game. What the game wrote to its disk is written at the exit to Demo.fds.srm (the .fds file
# itself is never written) and read at the next start: the run count on the screen is one more.
python3 tests/fds/mkdisk.py $B/fds > /dev/null || { echo "frontend: fds: the test disks were not made"; bad=1; }
fds_folder() {   # fds_folder NAME FILE NAME-IN-FOLDER: a fresh calculator folder with Mario and that disk
    local d=$B/calc-$1
    rm -rf "$d"; mkdir -p "$d"
    cp "$2" "$d/$3"; cp "$ROMS/smb.nes" "$d/Mario.nes.tns"
    head -c 300000 /dev/urandom > "$d/NesNspire.tns"
}
FDSPLAY="200:=X-list,500:ENTER,600:-,7000:=X-game,7500:HOME"
fds_folder fds $B/fds/demo.fds Demo.fds.tns
KEEP=1 run fds landscape 300 "${FDSPLAY//X/fa}"
expect fds "ROM selected: .*Demo.fds.tns"
expect fds "Loading details: title=Demo region=Unknown mapper=20"
expect fds "No disk save taken"
expect fds "Disk save written"
[ -s $B/calc-fds/Demo.fds.srm ] || { echo "frontend: fds: no Demo.fds.srm after the run"; bad=1; }
cmp -s $B/calc-fds/Demo.fds.tns $B/fds/demo.fds || { echo "frontend: fds: the .fds file was written"; bad=1; }
cp $B/fds.out $B/fds-first.out
KEEP=1 run fds landscape 300 "${FDSPLAY//X/fb}"
expect fds "Disk save loaded"
cmp -s $OUT/fa-game.ppm $OUT/fb-game.ppm && { echo "frontend: fds: the second run shows the first run's count: the disk's save was not taken"; bad=1; }
cmp -s $OUT/fa-list.ppm $OUT/fb-list.ppm && { echo "frontend: fds: the list does not say the disk has a save"; bad=1; }
# The same disk zipped (Demo.zip.tns with demo.fds in it): the same pictures as the plain one's first run, its
# save Demo.zip.srm
python3 -c "
import sys, zipfile
with zipfile.ZipFile(sys.argv[2], 'w', zipfile.ZIP_DEFLATED) as z: z.write(sys.argv[1], 'Demo (Japan).fds')" $B/fds/demo.fds $B/demo-fds.zip
fds_folder fds-zip $B/demo-fds.zip Demo.zip.tns
KEEP=1 run fds-zip landscape 300 "${FDSPLAY//X/fz}"
expect fds-zip "Loading details: title=Demo region=Unknown mapper=20"
have fds-zip Demo.zip.srm
cmp -s $OUT/fz-game.ppm $OUT/fa-game.ppm || { echo "frontend: fds-zip: the zipped disk is not the picture of the plain one"; bad=1; }
# On the USB drive, named as on a PC: its save is beside the program, under the name its copy there would have
rm -rf $B/drive-fds; mkdir -p $B/drive-fds; cp $B/fds/demo.fds $B/drive-fds/Demo.fds
( cd $B/drive-fds && find . | sort && find . -type f | sort | xargs -d '\n' sha256sum ) > $B/drive-fds.sums
FAKE_DRIVE=$B/drive-fds run fds-drive landscape 300 "300:UP,400:-,700:ENTER,800:-,1200:=fd-top,1300:ENTER,1400:-,7800:=fd-game,8300:HOME"
expect fds-drive "ROM selected: usb:/Demo.fds$"
expect fds-drive "SRAM path: $B/calc-fds-drive/Demo.fds.srm"
expect fds-drive "Disk save written"
have fds-drive Demo.fds.srm
drive_same fds
cmp -s $OUT/fd-game.ppm $OUT/fa-game.ppm || { echo "frontend: fds-drive: the disk from the drive is not the picture of the calculator's copy"; bad=1; }
# The menu's Disk tile (SETTINGS' first for a disk game): side B is in (the game asked for it); enter takes the
# disk out, enter puts side A in; the game goes on.
TO_DISK="8000:MENU,8100:-,8500:UP,8600:-,8800:LEFT,8900:-,9100:DOWN,9200:-"
fds_folder fds-menu $B/fds/demo.fds Demo.fds.tns
KEEP=1 run fds-menu landscape 300 "500:ENTER,600:-,$TO_DISK,9400:=dm-disk-b,9500:ENTER,9600:-,9800:=dm-disk-out,10000:ENTER,10100:-,10300:=dm-disk-a,10500:ESC,10600:-,10800:ESC,10900:-,12000:=dm-after,12500:HOME"
expect fds-menu "Disk save written"
# A disk whose first file's block is damaged: the game does not start, the message line says the BIOS' error
# (a real BIOS shows "DISK TROUBLE ERR.24" for this disk)
python3 -c "
import sys
b = bytearray(open(sys.argv[1], 'rb').read()); b[16 + 58] = 0
open(sys.argv[2], 'wb').write(b)" $B/fds/demo.fds $B/bad.fds
fds_folder fds-bad $B/bad.fds Bad.fds.tns
KEEP=1 run fds-bad landscape 300 "500:ENTER,600:-,2500:=fx-error,3500:HOME"
expect fds-bad "Disk error 24: try another side"

for f in $OUT/*.ppm; do [ -e "$f" ] && python3 -c "
import sys
from PIL import Image
Image.open(sys.argv[1]).save(sys.argv[1][:-4] + '.png')" "$f" && rm -f "$f"; done
[ $bad = 0 ] && echo "frontend: all cases ran" || { echo "frontend: FAILED"; exit 1; }
