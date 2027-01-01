# Experimental LAN play in v1.0.7

The first target is one Switch hosting a private battle and one Windows PC
seeing the room in The Shoal. The user has confirmed discovery, joining and
playable LAN gameplay with a v5.5.2 Switch. The white region during the stage
introduction was traced to missing alpha rejection. The user confirmed the local
`NX_ALPHA_TEST=1` candidate fixed it. Longer sessions, more players, PC
hosting and disconnect recovery still need testing. The released v1.0.6 stays offline.

In local run 14 the user also confirmed Salmon Run visuals and gameplay were
working, with occasional stutters. The live log identifies costly creation of
new native graphics pipelines during several hitches. This is one local-mode
test, not a claim of complete multiplayer or performance coverage.

## Testing with one Switch

1. Use a trusted home network. Connect the docked Switch by Ethernet and put
   the PC on the same router and subnet. Check that both games use v5.5.2.
2. On the Switch, open The Shoal. Hold L and R, then click and hold the left
   stick until LAN Play appears. Create a private battle room. See
   [Nintendo's LAN instructions](https://en-americas-support.nintendo.com/app/answers/detail/a_id/27035/).
3. For a prepared development build, pass `--lan-peer=<Switch IPv4 address>`
   to the helper with `--play`. Direct runtime tests use `NX_LAN_PEER`.
   Omit the option to keep the normal offline behavior. No port forwarding,
   account credentials or third-party server are required for this test.
4. On PC use the same combination in The Shoal. Bind left-stick click if using
   a keyboard. Look for the Switch room and record whether it appears.
5. Check `recompdata/logs/game.log` for `lan:` entries. Distinguish local mode,
   UDP bind, discovery, first outgoing packet and first incoming packet.
   Neither a successful send nor a reply alone proves the room can be joined.

## Limits

The Windows backend registers v5.5.2 socket and NIFM hooks only when given a
valid peer. It waits for the game's local-network request. UDP sockets bind to
the selected interface. Directed and limited broadcasts go only to that peer.
Packets from other addresses are discarded before copying data to the game.
IP filtering provides no peer authentication. Use a trusted LAN only.

On Windows, an excluded dynamic UDP port can make a bind fail with 10013.
For the verified v5.5.2 bind wrapper, the runtime then requests an available OS
port and updates the source address and the socket object's cached address.
Fixed discovery ports keep their original behavior. Switch interoperability
with the selected dynamic port still needs gameplay testing.

The LAN experiment supplies a silent audio input with 48 kHz PCM16 metadata
and paced buffer completion. It does not access a PC microphone. This covers
the capture initialization path reached when joining a room. Voice capture and
transmission are unimplemented, and the join path still needs gameplay testing.

This experiment does not implement local wireless (LDN), public matchmaking,
cross-subnet play, or general internet access. It assumes the game can switch
to LAN mode and use its original session logic. Confirm both on hardware.

## Regression test

Build from `v552` using LLVM-MinGW and run the resulting test on Windows.

```sh
x86_64-w64-mingw32-clang++ -std=c++20 -O1 -D_WIN32_WINNT=0x0A00 -DNX_LAN_TEST \
  -Iruntime/include -Iruntime/src tools/tests/windows/lan-test.cpp \
  runtime/src/lan.cpp runtime/src/lan_audio_input.cpp runtime/src/hle_net.cpp \
  -static -lws2_32 -liphlpapi -lbcrypt -luser32 -o lan-test.exe
```

The test uses loopback sockets, a synthetic guest memory region and the actual
HLE entry points. It needs no game data and sends no traffic to a console.

The raw socket imports in this v5.5.2 build use C errno values. In particular,
an empty nonblocking receive must report 11. The generated game receive wrapper
at main+15fcf5c treats 35 as failure and 11 as retry.
Developers with their own generated v5.5.2 sources can run
`python3 experiments/lan/test-guest-receive.py` under WSL, then run
`v552/build/lan/lan-test.exe` on Windows. That extracts the private wrapper
locally and checks both branches against the real backend. Generated game code
stays outside version control.
