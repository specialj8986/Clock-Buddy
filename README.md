# Clock Buddy

A 3D-printed desk clock with a living face. He tells the time with his clock-hand
nose, smiles, blinks, looks around, and reacts when you tap him. Hold his face for
a menu with timers, alarms, a calm-breathing exercise and a classroom noise meter.

Runs on the **Waveshare ESP32-S3-Touch-AMOLED-1.75** (466×466 round AMOLED with
touch, speaker and microphones built in).

![Clock Buddy](images/makerworld/1-cover.png)

## What he does

| | |
|---|---|
| **Moods** | Mostly smiling, blinking and looking around. About 10% of the time he does something else: writes **HELLO!** in fogged-up glass, gets heart eyes, looks unamused, cries, or gets his nose singed by a candle. |
| **Tap him** | He laughs, winks, gets heart eyes, or rolls his eyes. Three slow taps bring out the candle. |
| **Menu** (hold his face) | 1, 2, 5 and 10-minute timers · Calm · Alarm · Noise meter · Setup |
| **Calm** | A guided minute of deep breaths, with birdsong in the background. |
| **Alarms** | Up to 6, with days of the week and snooze. Grandfather-clock chimes with birds. |
| **Noise meter** | He listens to the room and reacts when it gets loud, and celebrates quiet stretches. |
| **Phone settings** | Tap **Setup**, join the **ClockBuddy-Setup** Wi-Fi (password `Cogsworth`) and open `http://192.168.4.1`. No app needed. |
| **Sleep** | The screen turns off at night on a schedule you choose. |
| **Start-up** | Three grandfather-clock dongs. |

![Moods](images/makerworld/3-moods.png)

## What you need

- Waveshare **ESP32-S3-Touch-AMOLED-1.75** (the plain 1.75, not the 1.75C)
- A USB-C cable with a **90° plug** (the port is on the side of the board) and a 5 V USB power adapter
- PLA: brown (body), gold (trim, pendulum, arms), matte beige (face bezel), grey (speaker grille)

## Printing

Files are in [`3d-print/`](3d-print):

- `clock-buddy-62pct.3mf`: every part, colors assigned, at 62% scale (about 199 mm tall).
  The parts are spread over more than one plate: use **Arrange** in Bambu Studio.
- `face-bezel-v2.3mf` / `.stl`: the updated face bezel. It fits the head more easily,
  has notches for the 90° plug, and holds the screen with two snap clips and grip ribs.
  Print it face-down, no supports. Use this one instead of the bezel in the full set.

Push the screen into the bezel from behind until the two tabs click over its back edge.

## Loading the firmware (Arduino IDE)

1. Install the **esp32** board package by Espressif (3.x).
2. Install these libraries from the Library Manager: **GFX Library for Arduino**
   (moononournation), **XPowersLib** and **SensorLib** (Lewis He).
3. Open `firmware/ClockFaceBuddy175/ClockFaceBuddy175.ino`.
4. Tools menu:
   - Board: **ESP32S3 Dev Module**
   - USB CDC On Boot: **Enabled**
   - Flash Size: **16MB (128Mb)**
   - Partition Scheme: **16M Flash (3MB APP/9.9MB FATFS)**
   - PSRAM: **OPI PSRAM**
   - Port: the board's `usbmodem` port
5. Upload.

If the port doesn't show up, hold **BOOT**, tap **RESET**, let go of BOOT and upload
again, then press RESET.

To start completely fresh (coins, alarms and settings cleared), set
**Erase All Flash Before Sketch Upload** to Enabled for one upload, then set it back.

Optional settings (Wi-Fi, time zone, setup password, display speed) are in
`firmware/ClockFaceBuddy175/config.h`.

## Phone settings page

![Phone settings](images/makerworld/5-phone-settings.png)

## Folder guide

```
firmware/ClockFaceBuddy175/   the Arduino sketch
  face_renderer.h             his face, expressions and animations
  buddy_hw.h                  screen, touch, speaker and microphones
  buddy_ui.h                  the menu ring
  buddy_web.h                 the phone settings page
  buddy_*.h (sounds)          start-up dongs, alarm chimes, forest loop
3d-print/                     print files
images/                       MakerWorld images, moods, photos, app screenshots
docs/Meet your Clock Buddy.pdf  printable tip sheet
```

## License

The firmware is [MIT](LICENSE). The face bezel, images and tip sheet are
[CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/). The clock body and the recorded
sounds stay under their original creators' licenses. Details: [LICENSE-ASSETS.md](LICENSE-ASSETS.md).
