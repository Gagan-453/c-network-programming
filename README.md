# C Network Programming: tempest & mastermind

Two command-line programs in C, built directly on POSIX sockets (no networking libraries):

| Program | What it is | Concepts |
|---|---|---|
| **tempest** | A weather client that fetches a forecast over raw HTTP/1.1 | TCP, DNS, writing HTTP by hand, partial reads and writes, timeouts with `poll()` |
| **mastermind** | A peer-to-peer, two-player Mastermind game for your local network | UDP broadcast discovery, a custom binary protocol over TCP, **reliable transfer built on UDP**, `select()` event loop, disconnect detection |

Neither program uses threads. Everything runs in a single event loop.

---

## Build

You need `gcc` (C23, or C2x on older compilers) and `make`. Tested on Linux and macOS.

```bash
make all      # builds tempest/tempest and mastermind/mastermind
make clean
```

---

## tempest: a weather client over raw HTTP

### Usage

```bash
./tempest/tempest London
./tempest/tempest "New York"        # quote names that contain spaces
./tempest/tempest Paris --raw       # show the raw HTTP request and response
```

| Situation | Output | Exit code |
|---|---|---|
| Success | Forecast text from [wttr.is](https://wttr.is) | 0 |
| Unknown city (HTTP 404) | `tempest: invalid location` | 1 |
| No argument | `tempest: missing arguments` | 1 |
| Extra arguments | `tempest: too many arguments` | 1 |

### How it works

1. It resolves `wttr.is` and opens a TCP connection to port 80.
2. It sends a hand-written request:
   ```http
   GET /<city>?0T HTTP/1.1
   Host: wttr.is
   User-Agent: ...
   Connection: close
   ```
3. Because of `Connection: close`, the server closes the socket when it is done. tempest reads until `recv()` returns 0.
4. It splits the headers from the body at the first `\r\n\r\n` and prints only the body. `--raw` prints everything: request lines start with `> ` and response header lines with `< `.

**Robust I/O:** `send_all()` and `recv_all()` loop until every byte is sent or the peer closes the connection, so short reads and writes are handled.

**Timeout:** the request has a 10-second budget that starts just before `connect()`. Before each `recv()`, `poll()` waits only for the time that is left, so a slow server can't stretch the request past 10 seconds. DNS lookup is not counted.

### Code layout

```
tempest/
├── tempest_main.c   argument parsing, connect, send request, print result
├── send_recv.c/h    send_all / recv_all with the poll()-based deadline
└── helper.c/h       URL encoding and --raw formatting
```

---

## mastermind: a LAN multiplayer game

Run it on two or more machines on the same network (or in two terminals on one machine). Players find each other automatically and one challenges another.

### Usage

```bash
./mastermind/mastermind                   # normal mode: TCP for the game
./mastermind/mastermind --cost-cutting    # game traffic goes over UDP, made reliable by hand
./mastermind/mastermind --log             # also write an event log to log.txt next to the binary
```

### Gameplay

1. Enter a player name. A live list of other players on the network appears and refreshes every second.
2. Type `challenge <ID>` to challenge someone, or `exit` to quit.
3. The other player answers `yes` or `no`. If they are already in a game, they answer "busy" automatically.
4. The **challenger is the mastermind**. They enter a secret **5-digit sequence** (digits 0–9, repeats allowed).
5. The **codebreaker** has **12 attempts** to guess it. After each guess, the mastermind types the feedback:
   - `x`: right digit in the right place
   - `o`: right digit in the wrong place
   - `-`: no match

   Feedback is written sorted: all `x`, then all `o`, then `-`. For example, `xxo--`.
6. The game ends on `xxxxx` or after 12 attempts. The secret is then revealed.

### Architecture

```
mastermind/
├── src/main.c           select() loop over stdin and all sockets; the game state machine
├── src/network.c        UDP broadcast discovery, player list, TCP listen/connect
├── src/reliable_udp.c   reliable, in-order transfer over UDP (--cost-cutting)
├── src/game.c           validating sequences and feedback, scoring, drawing the board
├── src/logger.c         --log support
└── include/protocol.h   message format shared by both players
```

Game states: `IDLE → WAITING_FOR_ACCEPT / CHALLENGE_RECEIVED → PLAYING_MASTER / PLAYING_BREAKER → GAME_OVER`.

The prompt and the live player list share one terminal. The list is redrawn above the prompt, so whatever you are typing is not erased.

#### 1. Peer discovery (UDP broadcast)

Every player broadcasts a 38-byte announcement to UDP port **9000** every **2 s**:

| Field | Size | Notes |
|---|---|---|
| Magic | 4 B | `0x47414D45` ("GAME"), or `0x47414D55` ("GAMU") in `--cost-cutting` mode, so players in different modes don't see each other |
| Port | 2 B | network byte order. The game port is picked by the OS (`bind` to port 0) |
| Name | 32 B | player name |

- The sender's IP comes from the packet's source address, not from the payload.
- A player's own broadcasts are ignored. A player not seen for **5 s** is removed from the list.
- Broadcasting pauses while a game is in progress.

#### 2. Game protocol

Every message is a 3-byte header followed by its payload: `opcode` (1 B) and `payload length` (2 B, network order).

| Opcode | Name | Payload | Sent by |
|---|---|---|---|
| 1 | `CHALLENGE_REQ` | challenger's name | challenger, right after connecting |
| 2 | `CHALLENGE_RES` | `Y` accept / `N` reject / `B` busy | challenged player |
| 3 | `GAME_START` | none | mastermind, after setting the secret |
| 4 | `GUESS` | 5 digits | codebreaker |
| 5 | `FEEDBACK` | 5 chars of `x`/`o`/`-` | mastermind |
| 6 | `GAME_OVER` | the secret sequence | mastermind |
| 7 | `DISCONNECT` | none | either player |

#### 3. Reliable transfer over UDP (`--cost-cutting`)

In this mode there is no TCP at all. TCP's job is done by hand on top of a single UDP socket per player:

- **The game code doesn't change.** It talks to one end of a `socketpair()` exactly as it would talk to a TCP socket. `reliable_udp.c` sits on the other end, moving bytes between the socketpair and UDP.
- **Chunking:** each message is split into 4-byte chunks. Each chunk carries a magic number, type, session ID, message ID, sequence number, total chunk count, data length and data. The fields are written into the buffer one at a time rather than sending a raw struct, so struct padding and byte order can't break the format.
- **Acknowledgements:** the receiver ACKs every chunk (message ID + sequence number).
- **Retransmission:** all chunks of a message go out at once. Any chunk not ACKed within **100 ms** is sent again.
- **Reassembly and ordering:** the receiver uses sequence numbers to put chunks back in order. The next message isn't sent until every chunk of the current one is ACKed, so messages arrive in order.
- **Teardown:** a FIN chunk (total chunks = 0) closes the session.

#### 4. Disconnect detection

- **TCP mode:** if the other program exits or crashes, `recv()` returns 0. TCP keepalive is turned on, so if the other machine disappears (for example, Wi-Fi drops), it is noticed in about 5 s.
- **UDP mode:** both sides send a heartbeat every second. If nothing arrives for 5 s, or a chunk stays un-ACKed for 5 s, the other player is treated as gone.

### Assumptions and limits

- Both players must run in the same mode (both with `--cost-cutting`, or both without).
- The mastermind's typed feedback is checked for format only. The game trusts the mastermind to score each guess honestly.
- Names are at most 31 characters. Up to 10 players are listed.
- tempest URL-encodes only spaces. Other special characters in a city name are sent as they are.
