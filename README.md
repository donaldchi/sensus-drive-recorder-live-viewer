# Dashcam for the Sensus

Shows a Wi-Fi dashcam on a Volvo Sensus head unit: the live picture, and the recordings on its card. For cameras that are made for the app Viidure or one of its sister apps, such as GoCam!.

**0.1.1-beta.** It opens in a car, but has not shown a camera there yet. Its code for the camera was tried on a PC with a real Philips 106S: the list, live and recordings. The rest was tested against a pretended camera, and in an emulator of the unit's processor.

| Recordings | A recording | Live |
|---|---|---|
| ![](docs/recordings.png) | ![](docs/recording.png) | ![](docs/live.png) |

> [!CAUTION]
> Installing unofficial software can permanently damage your car's head unit. You use this entirely at your own risk. Do not watch recordings while driving: in many places it is against the law.

## Will it work with my camera?

Connect a computer to the dashcam's Wi-Fi and run

```sh
python3 tools/probe.py
```

It needs only Python, changes no setting, and writes `dashcam-report.txt`. What the app needs:

* **Commands of the kind `/app/getproductinfo`, or numbered ones, `/?custom=1&cmd=3012`** (Novatek; the Philips 106S has these). Some cameras for the same phone apps speak another language, for example on port 8081. Those do not work.
* **H.264**, live and in the recordings. The car has no decoder for H.265. Many cameras have a setting for it.
* Recordings as `.ts` or `.mp4`.
* **Wi-Fi on 2.4 GHz.** The one XC40 that this was tried in does not list 5 GHz networks, although Volvo's manual says 2.4 or 5 GHz. The Philips 106S has 5 GHz only, with no setting for it, so that car cannot connect to it. `tools/wifi-test.sh` shows what your car lists: it broadcasts test networks from a Linux laptop, one after another.

## Using it

1. Turn on the dashcam's Wi-Fi, and connect the car to it in the car's own Wi-Fi settings. The car has no internet over Wi-Fi meanwhile.
2. Open **Dashcam**. It tries the addresses that such cameras usually have. If yours has another one, tap *Type its address*.
3. *Live*, or tap a recording. *Locked*, *Parking* and *Events* are the camera's other folders; not every camera has them.

A camera with numbered commands has *Events* and *Photos* instead of *Locked* and *Events*. Such a camera **stops recording when it is asked for its list**. The app asks once, when it finds the camera, and again when you tap the folder that is already open, and tells it at once to go on: about three to six seconds are not recorded each time.

There is no sound. Nothing on the camera is changed or deleted, and apart from that it goes on recording; with two lenses on one live picture, *Rear* switches the lens that it sends live.

## Not known yet

* Whether the car lets an app reach the dashcam at all. Apps are not on the Wi-Fi themselves: the car's modem is between them.
* Whether the car stays on a Wi-Fi that has no internet.
* How well large recordings play. Pictures wider than 1100 dots are taken over at half their size, wider than 2800 at a quarter. The largest size that the car's decoder takes is not known. The Philips 106S records in 3840 x 2160 only, which may be too much; its live picture has 640 x 360.

The log says how all of this went: make an empty folder `Dashcam-logs` on a USB stick, and leave the stick in for a minute with the app open. `[find]` lines have the number of the error for each address: 10013 is the unit's firewall, 10060 no answer.

## Building and testing

IHU 3.2 only, as the program is built for its processor.

```sh
pip install ziglang==0.17.1 pillow "unicorn>=2" PySide6-Essentials
python build.py                    # build/pkg
python build.py usb FN 32218469    # build/usb: the VBF for a stick. Letters higher than any before; the car's own part number
python tests/test_host.py          # the camera's protocol and the player; needs ffmpeg and clang
python tests/test_unit.py          # the program for the car in an ARM emulator
python tests/test_page.py          # the page; writes docs/*.png
```

`python tests/fakecam.py build/clips --live build/clips/live.h264` is the pretended camera by itself.

| Folder | What |
|---|---|
| `core/cam.c` | finds the camera, lists, decides what is done |
| `core/http.c`, `rtsp.c`, `clip.c`, `es.c`, `json.c` | the web server, the live picture, the player, H.264, the answers |
| `core/video.c`, `screen.c`, `log.c`, `pl_ihu.c` | the unit: its decoder, drawing, the log, sockets and firewall |
| `view/`, `qml/` | the window and the page |

## Thanks

What these cameras understand is known from [GKUview](https://github.com/pukikiko/GKUview), [CabCam](https://github.com/reach-abay/Dashcam-App), [ha-dashcam-sync](https://github.com/adamstoffel/ha-dashcam-sync), [DashGo Desktop](https://github.com/VinnyMo/dashgo-desktop) and [EasyDashcam](https://github.com/juanmespina/EasyDashcam). None of their code is in here.

GPL 2.0, see [NOTICE.txt](NOTICE.txt). The build tools in `ihu/` are under their [own licence](ihu/LICENSE.md): noncommercial use only.
