# RSCI Viewer

Shows the status of a Digital Radio Mondiale receiver. It listens on UDP for DCP
packets that carry RSCI, and draws the measurements with Qt 6 Charts. The MSC is
neither demultiplexed nor decoded: only the sizes of its streams are shown.

## Build

Needs CMake 3.19, a C++17 compiler, and Qt 6.2 or later with the Charts module. The tests
also need Python 3.9, because the simulator generates their packets during the build.

    sudo apt install cmake g++ qt6-base-dev qt6-charts-dev      # Debian, Ubuntu 24.04
    sudo apt install cmake g++ qt6-base-dev libqt6charts6-dev libqt6opengl6-dev libgl-dev      # Ubuntu 22.04
    cmake -S . -B build
    cmake --build build
    ctest --test-dir build

## AppImage

GitHub Actions builds an AppImage for x86-64 Linux (`.github/workflows/appimage.yml`). Every
push to `main` leaves one under *Actions*; pushing a tag such as `v1.0.0` also puts it in a
release. It needs a system with glibc 2.35 or later (Ubuntu 22.04, Debian 12, Fedora 36).

    chmod +x rsci-viewer-*-x86_64.AppImage
    ./rsci-viewer-*-x86_64.AppImage --port 50000

## Use

    build/rsci-viewer --port 50000
    build/rsci-viewer --port 50000 --group 239.1.2.3 --interface 192.168.1.10

ETSI defines no standard port, so 50000 is only the default here. Send the receiver's RSCI
output to this computer and port. If two receivers send to the same port, choose one under
*Sender*. F5 freezes the display while reception goes on.

| Tab | Shows |
|---|---|
| Signal | Spectrum (`rpsd`), impulse response (`rpir`), pilots and channel response (`rpil`) |
| History | WMER, MER, SNR, level, delay windows, Doppler, audio errors; 2 min to 1 h |
| Multiplex | Services, streams and all SDC data entities |
| Tags | Every tag of the last packet with its description, decoded and as bytes, and a message log |
| Control | Commands to the receiver (RX_CTRL) |

Commands go by UDP to the address that the shown packets come from, to the port that you set
in the *Control* tab, and from the port that the viewer listens on. RSCI has no
acknowledgement, so the tab shows next to each command what the receiver reports.

What a receiver sends depends on its RSCI profile. Spectrum and impulse response need
profile A, D or G; pilots need profile D.

A break in a history line means that the receiver sent no value, for example without
synchronisation, or that no packets arrived.

## Try it without a receiver

    python3 tools/rsci_sim.py                              # mode B, profile D, simulated
    python3 tools/rsci_sim.py --pft --fec 3 --loss 5       # fragments, FEC, 5 % loss
    python3 tools/rsci_sim.py --control-port 50001         # obeys the Control tab
    python3 tools/rsci_sim.py --mode E                     # DRM+

## Specifications

| Layer | Document | Code |
|---|---|---|
| AF, PFT, Reed-Solomon | ETSI TS 102 821 | `src/dcp` |
| RSCI tags | ETSI TS 102 349 V4.2.1 | `src/rsci/RsciDecoder.cpp` |
| FAC, SDC | ETSI ES 201 980 V4.1.1 | `src/rsci/DrmChannels.cpp` |

`src/dcp` and `src/rsci` need only QtCore and can be used without the GUI.

### RSCI versions

The tags follow ETSI TS 102 349 only; other vendors' variants are not supported. All
published versions are. The receiver announces its revision
in `*ptr`, and the tags are read accordingly:

| `*ptr` | ETSI TS 102 349 | Differences that matter here |
|---|---|---|
| 3.0 | V1.1.1 (2005) | `rgps`: minutes are subtracted from negative degrees; a second `*ptr` for the MDI |
| 3.1 | V1.2.1 (2005) | `rgps` as in 3.0 |
| 3.2 | V1.3.1 (2009) | `rgps`: minutes always add; adds `rpir`, `rnic`, `rnip`, `ralc`, statistics, `cpro` |
| 4.0 | V3.1.1 (2010) | adds mode E and `rsnr`; `rafs` with up to 40 units (CELP, HVXC) |
| 5.0 | V4.1.1, V4.1.2, V4.2.1 (2015-2016) | `rafs`: 17 added if some xHE-AAC units are unknown |

`tools/rsci_sim.py --revision 3.0` sends packets of another revision. The tests decode one
of each, from a receiver with negative latitude and longitude.

Known limits and interpretations:

- Statistics tags (`xmer`, `xpsd`, ...) appear only as text under *Tags*. Their header is N, then
  NFRAMES as in the figures of the standard; the order that its text suggests is accepted too.
  `rsst` is read as four 16-bit counters, although its figure gives a length of 32 bits.
- The text of ETSI TS 102 349 that was used does not say which tags must accompany a command.
  The viewer sends `*ptr` and the command. `ralc` (allowed commands) is
  shown under *Tags* but does not disable any command.
