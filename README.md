Netplay tool for Melty Blood Actress Again Current Code

    Public domain, no license, no warranty. Here be dragons.

    Needs MingW to compile, see Makefile for all build targets.

    scripts/server.py is the UDP tunnelling relay server.
    (The server IPs are currently hardcoded in SmartSocket.cpp)


Install and using:

    Make sure to copy EVERYTHING into the MBAACC folder, including the cccaster folder.

    The GRP folder is the fix for the missing stage select graphics, credits to Erkz.

    Run Add_Handler_Protocol.bat once as admin to launch directly from http://seemeinmelty.meteor.com/

    If you use an analog controller, make sure to adjust the deadzone, else you might get weird inputs.


Hotkeys:

    F4 opens/closes the overlay menu for setting and changing controllers.

    Ctrl + Number changes the delay.

    Alt + Number changes the rollback.

    Spacebar toggles fast-forward when spectating.

    Left/Right + FN2 resets to the respective corners in training mode.

    Holding FN2 after a reset swaps the P1 and P2 positions.

    Down + FN2 resets but swaps P1 and P2 positions.


How to host without port forward:

    Host on any port normally (you can use port 0 to pick any available port).

    Then the client connects to the same provided IP-address:port.

    Relaying is automatically performed, however it is not guaranteed to work for all networks.

    Some routers may be too restrictive, in which case you must open a port to netplay.


Running under Wine:

    First you need to create a 32 bit wine prefix:

        rm -rf ~/.wine

        WINEARCH=win32 WINEPREFIX=~/.wine winecfg

    Also you need install native D3DX9 dlls using winetricks:

        wget http://kegel.com/wine/winetricks

        sh winetricks d3dx9

    Caveats:

        No in-game button config unless someone can figure out how to hook DirectX9 under Wine.

        Can't save replays because MBAA.exe crashes when saving replays under Wine.


### Frame pacing selection

Experimental Options -> Frame pacing selects one option for the next game launch:

1. Current Caster (default)
2. Original game
3. Deadline + high-resolution timer (experimental)
4. Deadline + Sleep (experimental)

The existing `frameLimiter` configuration stores 0, 1, 2 or 3 respectively.
Old values 0/1 retain their meaning. Use the updated executable and hook.dll
together. The original-game choice leaves game timing/FPS patches disabled;
startup initialization no longer independently overrides the setting.

The deadline modes use the same absolute scheduler with different wait backends.
Current Caster also uses an HRT, but advances from actual releases rather than
fixed targets. After a netplay frame that waited for the opponent's input, the
deadline modes restart their schedule from that frame, so they follow the
opponent instead of hurrying back to their own timeline.
The new backends reuse timer resources and log the backend in use.
Selection is startup-only; restart the game after changing it. Current Caster
keeps its existing original-game fallback on Wine. The deadline alternatives are
experimental on Wine and Windows; they do not imply a performance or netplay win.

### Version check in logging builds

Debug and logging builds only connect to the same build. In logging builds, set
`strictVersion=0` in `cccaster/config.ini` to turn that off, for example to play a
release build online. Release builds are unchanged.

### Release-timed pacing (experimental)

Four pacing modes time each frame's input from the moment the limiter releases the frame.
The release happens either at the top of the game's main loop, before input is read
("at frame start"), or right before `Present`, so the next frame's input is read straight
after it ("at Present"). In the frame-start modes the game then updates, draws and presents
straight away; in the Present modes the drawn frame waits for the next release.

- **+ input wait:** the opponent's input can still make the frame for 5 ms (W) after the
  release. Input keeps being read until that window closes, so the update starts at the
  same point in every frame.
- **no input wait:** the input that has already arrived is read (every waiting packet, then
  the frame goes on). Only when the opponent is too far behind does the frame wait, and
  that wait ends as soon as a packet arrives.

Offline there is nothing to wait for: with the input wait the poll lasts 1 ms, without it
the frame does not wait at all. These replace Caster's fixed 10 ms input poll in those
modes only.

The original deadline modes behave like "Deadline at frame start + input wait" when
`CCCASTER_INPUT_WINDOW` is on: by default in logging builds; set it to 0 to turn it off
(other builds need it set to 1).

### Meter gauge under Wine

Wine's Vulkan renderer cannot translate the D3D9 `lrp` shader instruction and drops
every draw that uses it, which leaves the meter gauge empty. Under Wine, `hook.dll`
rewrites each `lrp` in the game's pixel shaders as an equivalent `add` and `mad`
before Wine sees them. Set `CCCASTER_WINE_LRP_FIX=0` to turn it off.

### Netplay pacing trace

Pacing tracing records one row per frame of character select and of each game (netplay, offline and broadcast; the
`state` column tells them apart). It runs by default in logging and release builds. Set `CCCASTER_PACING_TRACE=0`
to disable it. It records input-wait time, when the opponent's input for
that frame arrived, rollback depth, rollback save time, game-frame time, how long the real
`Present` call took and the limiter wait. A `Present` that regularly blocks for
close to a refresh period means vsync is being enforced somewhere (a game,
driver or compositor setting), even if the game asked for immediate presents. Rows are appended to `cccaster/pacing_trace.csv` at the end of each
round, after character select and on exit (about 36 minutes per launch at most). Summarize with:

    python3 scripts/analyze_pacing_trace.py cccaster/pacing_trace.csv

The "Original game" option does not run Caster's limiter, so its limiter columns
stay empty. Offline games have no opponent input to wait for, so their arrival
column stays empty; frame, `Present` and limiter times are still recorded.

To test netplay on one machine with added latency, run two game folders (an APFS
clone with `cp -c -R` costs no space) and put `scripts/delay_relay.py` between them.
Start the host, then the relay on a LAN address with the host's port, then point the
client at that address:

    cccaster.v3.1.exe -n 46318                               # host, game folder 1
    python3 scripts/delay_relay.py 192.168.1.5 46318 --delay 20 --jitter 5
    cccaster.v3.1.exe -n 192.168.1.5:46318                   # client, game folder 2

`--delay` is one way, so 20 gives about 40 ms round trip (Caster shows about 21 ms ping,
half the round trip). Each folder writes its own `cccaster/pacing_trace.csv`.
