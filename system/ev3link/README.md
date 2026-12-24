# ev3link

Uploads, runs and watches programs for a computer. The other side is `tools/ev3`.

## Who can connect

| Way | Trusted |
| :--- | :--- |
| TCP 3018, bound to `br0` (USB cable and Bluetooth network) | yes |
| RFCOMM channel 22, UUID `e5c33017-6b1f-4c0e-9d5a-001653ee3017`, accepted by ev3netd from paired devices and passed through `/run/ev3/link.sock` | yes |
| TCP 3017 (Wi-Fi) | no |

A trusted connection gives an unknown computer a key. Without trust only a computer with a key can connect.
Keys are in `/etc/ev3link.keys`, `ev3link forget` deletes them.

## Greeting

```
brick     EV3LINK 1 <serial> <name> <nonce> <trusted 0|1>
computer  HELLO <id> <name> <nonce> <proof, or - without a key>
brick     OK <proof> | KEY <new key> | DENY
```

`proof` is HMAC-SHA256 with the key of `"computer"` (or `"brick"`), both nonces and, from the computer, its id.
Names are percent encoded, everything else is hexadecimal. A web page cannot send this, because it does not know
the nonce and its first line is an HTTP request.

## Frames

`type (1) stream (2) size (2) data (up to 16384) tag (8)`, numbers are big endian. The tag is the start of an HMAC
of the number of the frame, the head and the data. The keys of both directions come from the key and the nonces, so
frames cannot be changed or repeated. The data is **not encrypted**.

| Type | Meaning |
| :--- | :--- |
| `O` | request: words separated by tabs, percent encoded |
| `D` | data |
| `E` | end of data |
| `X` | cancel |
| `R` | `ok<tab>result` or `error<tab>text`, ends the stream |
| `P` | ping, answered with `P`. After 20 s without any frame the brick closes the connection |

Requests: `info`, `time`, `list`, `sums`, `put`, `get`, `mkdir`, `remove`, `move`, `run`, `start`, `attach`, `stop`, `exec`, `shell`,
`watch`, `screen`, `mirror`, `key`, `connect`, `debug`, `power`, `drive`, `zero`, `turn`, `tone`, `play`, `quiet`, `led`.

| Request | Meaning |
| :--- | :--- |
| `connect <port>` | connection to a port of the brick itself (127.0.0.1). An empty `D` frame means that it is open |
| `debug <port> <path> <arguments>` | like `run`, but the program waits for a debugger on the port: `debugger.py` for Python, JDWP for Java, gdbserver for C++ |
| `start <token> <terminal> <path> <arguments>` | like `run`, but the program does not need the connection, see below. The terminal is empty (input is a pipe), `dumb` or `xterm` |
| `attach <token> <bytes>` | shows the program again from this byte of its output. The first answer is an empty `D` frame. An empty token is the program that runs now |
| `power off` or `power reboot` | |
| `mirror <ms>` | the display (178 × 128, 1 bit, 23 bytes a row) whenever it has changed, looked at every so many milliseconds |
| `drive <ms> [together]` | direct control of the motors, see below |
| `zero <A-D> <value>` | the present position of the motor becomes this value |
| `turn <A-D> <degrees> <speed %>` | |
| `tone <Hz> <ms>`, `play <path>`, `quiet`, `led off\|green\|red\|orange` | sounds play in the background |

A computer sends a ping after every 32 kB of data and waits when more than 4 have no answer. So a slow connection
never collects more than it can send soon.

## Programs without a connection

The computer makes up a random token for `start`. When the connection is lost, the program goes on and the brick keeps the
last 64 kB of its output. The computer connects again and asks with `attach` for the rest. This works also when the
program has ended in the meantime, until another one starts. `X` still stops the program. When the owner takes no output
for 2 s, the program does not wait for it and the output that is lost is counted.

## Driving

`drive` is made for the lowest delay. An empty `D` frame says that it may start. Then the computer sends the state of all
four motors in 18 bytes: a number (2) and for A to D the mode (1), a value (2) and an extra (1).

| Mode | Value | Extra |
| :--- | :--- | :--- |
| 0 coast, 1 brake, 2 hold | | |
| 3 power | ‰ | |
| 4 speed | ‰ of the maximum | ramp in 10 ms |
| 5 position | degrees from zero | speed in % |
| 255 | the motor is left alone | |

A frame has the whole state, so the brick uses only the newest one of those that have arrived. The answer has its number
and at least every 100 ms also the flags (1 connected, 2 stalled), position (4) and speed (2) of the motors. The app keeps
at most two frames without an answer on the way. Without a frame for `ms` milliseconds all motors stop, as they do
when the connection ends. Driving is refused while a program runs, except with `together`.

## The menu

`/run/ev3/program` has the process and the name of the program that has the motors and the display, written by the
menu or by ev3link. The menu gets the output of a program of ev3link from `/run/ev3/program.sock`, at the end a zero
byte and the exit code.

## Test

```
g++ -std=c++20 -fsanitize=address,undefined -I../libev3core/include main.cpp ../libev3core/src/*.cpp -lpthread -lutil -o /tmp/ev3link
python3 ../../tools/test.py /tmp/ev3link ../../output/tools/ev3.pyz
```

Driving is tested with simulated motors (`tools/motors.py`) by `scripts/test_tools.sh`, the app by `scripts/test_android.sh`.
The connection over USB, Wi-Fi and Bluetooth is tested by `system/ev3netd/test/run-qemu.sh`.
