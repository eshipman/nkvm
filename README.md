# nkvm — Networked KVM

Control the keyboard and mouse of a far-away Linux machine from your own
workstation, over TCP. You watch the remote display; nkvm carries your input there.
It can also record input to a file and play it back later, locally or remotely.

- About 400 lines of C. Needs only libc and kernel headers, so no extra packages.
- Works the same under **X11, Wayland, or a text console**, on RHEL 8+ and Ubuntu 24+.
- Takes host names, IPv4 or IPv6 addresses.

## How it works

nkvm works below the display server, at the kernel input layer:

```
 workstation                                   remote machine
 /dev/input/event*  --evdev-->  nkvm send  ==TCP==>  nkvm serve  --uinput-->  virtual kbd+mouse
                                    |                                        (X11 / Wayland / console
                                    +--> -r file.nkvm                          all see a normal device)
```

Every command connects one **source** to one **sink**:

| command            | source                    | sink                       |
|--------------------|---------------------------|----------------------------|
| `serve`            | network clients           | uinput (inject here)       |
| `send HOST`        | local devices             | network                    |
| `record FILE`      | local devices             | file                       |
| `play FILE [HOST]` | file                      | uinput, or network         |

`-r FILE` adds a tee to any sink. Files and network connections use the same
stream format, so you can pipe them together, through `ssh` for example.

| file      | role |
|-----------|------|
| `nkvm.h`  | event type, sink interface, module APIs |
| `event.c` | held-key tracking, stream encode/decode, tee |
| `input.c` | evdev capture (hotkey, grab, touchpad→relative) and uinput injection |
| `net.c`   | TCP connect/listen via `getaddrinfo` |
| `main.c`  | command line, wiring sources to sinks |

## Build

Needs `gcc`, `make` and `kernel-headers`/`glibc-devel`. All of these are on the
RHEL 8 install DVD (BaseOS/AppStream).

```sh
make                 # or just:  cc -Os -o nkvm *.c
sudo make install    # /usr/local/bin/nkvm and the man page
make check           # optional tests (python3; no hardware needed)
```

A binary built on RHEL 8 (glibc 2.28) also runs on newer systems such as
Ubuntu 24. Build it once on the oldest system and copy it to the others.

**Transcribing by hand?** You only need `nkvm.h`, `event.c`, `input.c`, `net.c`
and `main.c`. Build them with `cc -Os -o nkvm *.c`. The Makefile, man page,
README and `test/` are optional.

## Usage

On the remote machine:

```sh
sudo nkvm serve                 # listens on port 7766, all addresses
```

On your workstation:

```sh
sudo nkvm send lab-pc-7         # then press Scroll Lock to take control
```

Press and release **Scroll Lock** to toggle forwarding. While forwarding is on,
your keyboard and mouse are grabbed: they control only the remote machine.
Press it again to get them back. Any keys still held on the remote are
released automatically. Quit with Ctrl+C while forwarding is off.

```
usage: nkvm [options] command [args]
  serve [ADDR]      accept clients and inject their input on this machine
  send HOST         capture local input and send it to HOST
  record FILE       capture local input into FILE
  play FILE [HOST]  replay FILE on this machine, or on HOST
  list              list the input devices that would be captured
options:
  -p PORT  TCP port (default 7766)
  -k CODE  toggle hotkey, a Linux key code (default 70 = Scroll Lock)
  -d DEV   capture only DEV, e.g. /dev/input/event3 (repeatable)
  -r FILE  also record forwarded events to FILE
  -n       don't grab devices; the local machine still sees input
FILE may be - for stdin/stdout.
```

More examples:

```sh
sudo nkvm -k 119 send 10.0.0.7            # use Pause as the hotkey
sudo nkvm -r session.nkvm send lab-pc-7   # control and record at the same time
sudo nkvm record macro.nkvm               # record only (toggle on/off with hotkey)
nkvm play macro.nkvm lab-pc-7             # replay on the remote machine
sudo nkvm play macro.nkvm                 # replay on this machine
sudo nkvm record - | ssh root@lab-pc-7 nkvm play -   # encrypted, no open port
sudo nkvm serve 192.168.5.20              # listen on one interface only
nkvm list                                 # which devices will be captured
```

Common hotkey codes: 70 Scroll Lock, 119 Pause, 97 Right Ctrl, 100 Right Alt,
126 Right Super, 127 Menu, 88 F12. The full list is in
`/usr/include/linux/input-event-codes.h`.

## Setup notes

**Permissions.** Running with `sudo` is simplest. Without root:

- Capture: add yourself to the `input` group (`sudo usermod -aG input $USER`).
  Be aware this lets you read every keystroke on the machine.
- Inject: allow the `input` group to use uinput, and load the module at boot:

  ```sh
  echo 'KERNEL=="uinput", GROUP="input", MODE="0660"' | sudo tee /etc/udev/rules.d/99-nkvm.rules
  echo uinput | sudo tee /etc/modules-load.d/uinput.conf
  sudo modprobe uinput && sudo udevadm trigger
  ```

**Firewall** (on the server):

```sh
sudo firewall-cmd --permanent --add-port=7766/tcp && sudo firewall-cmd --reload   # RHEL
sudo ufw allow 7766/tcp                                                           # Ubuntu
```

**Run the server at boot**: `/etc/systemd/system/nkvm.service`

```ini
[Unit]
Description=nkvm input server
After=network.target

[Service]
ExecStart=/usr/local/bin/nkvm serve
Restart=always

[Install]
WantedBy=multi-user.target
```

Then `sudo systemctl enable --now nkvm`.

## Stream / file format

```
"NKV1"                                    4-byte magic
repeat:  u32 delay_ms                     big-endian, delay since previous event
         u32 type << 16 | code            as in struct input_event
         i32 value
```

Network connections and `.nkvm` files are the same stream.

## Behaviour details and limits

- **Security:** no authentication or encryption. Anyone who can reach the port
  can type on the server. Bind `serve` to a trusted interface, firewall the
  port, or pipe over `ssh` as shown above.
- **Many clients:** `serve` handles each client in its own process. You can play
  a macro while someone else is controlling the machine.
- **Stuck keys:** keys are released when you toggle forwarding off, when a
  client disconnects or dies, and when a playback ends.
- **Timing:** `play` schedules each event at start time plus the recorded
  delays. Files replay at their original speed, and a live stream piped through
  `play` is not delayed. Time spent with forwarding off is not recorded.
- **Keyboard layout:** physical key codes are sent. The remote machine's layout
  decides which characters they produce. Caps/Num Lock LEDs are not synced.
- **Pointer:** relative motion is sent, and the remote applies its own pointer
  acceleration. Touchpad motion is converted to relative movement and physical
  clicks work, but tap-to-click and gestures do not. Use a mouse for best results.
- **Devices** are found at startup. To pick up a newly plugged-in device, restart `send`.
- No clipboard sharing, and no screen transfer (by design).
