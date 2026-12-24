# Installing NyquistOS on a ZAQE P30

You need no technical knowledge for this. Go through the steps from top to
bottom, and do not skip any.

**Installing erases everything on the P30**: apps, music, files, accounts and
settings. Copy what you want to keep to your computer first.

The installer saves the original software of your P30 on your computer before
it changes anything, so that you can go back.

## Before you start

You need:

- your P30, with the battery at least half full,
- a USB cable that can carry data. If your computer shows the P30's files
  when you connect it, the cable is fine,
- a computer with 12 GB of free space and an internet connection.

Then:

1. Take the microSD card out of the P30, if there is one.
2. If the computer is a laptop, plug it into the mains.
3. Download the file that ends in **`-installer.zip`** from the
   [download page](https://github.com/NyquistOS/android_device_zaqe_p30/releases).
   It is large (1.6 GB).

Now go to the part for your computer:
[Windows](#windows) · [Mac](#mac) · [Linux](#linux)

> **Good to know:** the installer has been tried out on Linux. The steps for
> Windows and Mac should work, but nobody has tried them yet. If you can
> choose, use Linux.

---

## Windows

For Windows 10 and 11 on a normal (Intel or AMD) PC. PCs with a Snapdragon
processor do not work.

### 1. Install Python

1. Open <https://www.python.org/downloads/> and click the big yellow download
   button.
2. Open the file you downloaded and follow it to the end. If it asks
   questions, the suggested answers are fine.

### 2. Install the USB driver

1. Open <https://github.com/daynix/UsbDk/releases/latest>.
2. Under "Assets", click **`UsbDk_1.0.22_x64.msi`**.
3. Open the file you downloaded and click through to the end.
4. **Restart the computer.**

### 3. Unpack the installer

1. Open your Downloads folder.
2. Right-click the `-installer.zip` file and choose **Extract All...**, then
   **Extract**.
3. Open the new folder, and the folder inside it, until you see a file called
   **`install`** or `install.bat`.

### 4. Start it

1. Right-click **`install.bat`** and choose **Run as administrator**. If there
   are two files called "install", take the one of the type "Windows Batch
   File".
2. If a blue window says "Windows protected your PC", click **More info**, then
   **Run anyway**. If Windows asks whether to allow changes, click **Yes**.
3. A black window opens. The first time, it needs a minute to prepare.
4. When it asks, type `yes` and press Enter.

Go on with [Connect the P30](#connect-the-p30).

---

## Mac

For Macs with an Apple or an Intel processor.

### 1. Install Python

1. Open <https://www.python.org/downloads/> and click the big yellow download
   button.
2. Open the file you downloaded and follow it to the end.

### 2. Unpack the installer

Open your Downloads folder. If there is no folder whose name ends in
`-installer`, double-click the `-installer.zip` file to make one.

### 3. Start it

1. Press **Command + Space**, type `terminal` and press Enter. A window opens
   in which you can type.
2. Type `bash` and then a **space**. Do not press Enter yet.
3. Open the `-installer` folder in the Finder, and drag the file
   **`install.sh`** into the Terminal window. Its location appears after the
   word `bash`.
4. Click the Terminal window and press Enter. If the Mac asks whether Terminal
   may use your Downloads folder, click **Allow**.
5. When it asks for your password, type the one you use to log in to the Mac,
   and press Enter. **Nothing shows while you type it**; that is normal.
6. When it asks, type `yes` and press Enter.

Go on with [Connect the P30](#connect-the-p30).

---

## Linux

For a normal (Intel or AMD) PC with Ubuntu, Linux Mint, Fedora or similar.

### 1. Unpack the installer

Open your Downloads folder, right-click the `-installer.zip` file and choose
**Extract Here** (or **Extract**).

### 2. Install what it needs

Open the Terminal app, copy the line for your system into it (paste with
**Ctrl + Shift + V**) and press Enter. It asks for your password; nothing shows
while you type it.

Ubuntu, Linux Mint, Debian:

    sudo apt install python3-venv libusb-1.0-0

Fedora:

    sudo dnf install python3 libusb1

Arch, Manjaro:

    sudo pacman -S --needed python libusb

### 3. Start it

1. In the Terminal, type `bash` and then a **space**. Do not press Enter yet.
2. Open the `-installer` folder, and drag the file **`install.sh`** into the
   Terminal window. Its location appears after the word `bash`.
3. Click the Terminal window and press Enter. Type your password if it asks.
4. When it asks, type `yes` and press Enter.

Go on with [Connect the P30](#connect-the-p30).

---

## Connect the P30

Do this when the window says **"Put the P30 in download mode"**:

1. Unplug the P30 and turn it off.
2. Plug it into the computer, straight and not through a USB hub.

The window should say "Connected" within half a minute. **The P30's screen
stays dark or shows only a logo. That is normal.**

If nothing happens:

1. Unplug the P30 and make sure that it is off.
2. Hold down the **Previous** and **Next** buttons together.
3. Plug the cable in while you hold them.
4. Let go when the window says "Connected".

Now wait, and leave the cable alone. This takes about 15 minutes, on Windows
and Mac maybe longer. Do not let the computer go to sleep.

When the window says **"Done"**, the P30 starts NyquistOS. The first start takes
a few minutes. Once it greets you, you can unplug it and set it up.

**Keep the `backups` folder**, which is now inside the installer's folder. It
is the only copy of your P30's original software and of its own settings. Do
not give it to anybody: it identifies your P30.

---

## If something goes wrong

**Start the installer again, the same way as before.** It knows how far it got
and goes on from there. You cannot ruin a P30 for good by stopping halfway.

To stop the installer yourself, press **Ctrl + C** once and wait.

| What you see | What to do |
|--------------|------------|
| It keeps waiting for the unit | Use the Previous and Next buttons, as above. Then try another USB port and another cable. |
| "does not answer", or the P30 does not react to anything | Hold the P30's power button for 15 seconds, with the cable plugged in. If the installer does not go on by itself, connect the P30 again as above. |
| Windows: the window closes, or it mentions Python or UsbDk | Do steps 1 and 2 for Windows again, and restart the computer. |
| Mac: it says that Python is too old | Do step 1 for Mac again, then start the installer from a new Terminal window. |
| Linux: "no permission to use the USB device" | Unplug the P30 and plug it in again. |
| "damaged in the package" or "incomplete" | Download the file again, and unpack it again. |
| "does not know this unit's memory chip" or "does not trust the key" | This version does not work on your P30. Nothing was changed. Please report it. |
| It stops while flashing Android (Linux) | Leave the P30 as it is and start the installer again. |

Still stuck? Write to us at
<https://github.com/NyquistOS/android_device_zaqe_p30/issues> and add the file
`install.log` from the installer's folder. It contains your P30's serial
number.

## Going back to the original software

This erases everything on the P30 again, and takes about 20 minutes.

- **Windows:** right-click **`restore.bat`** and choose **Run as
  administrator**.
- **Mac and Linux:** start the installer as in step 3, but before you press
  Enter, type a space and the word `restore` at the end of the line.

Then connect the P30 as before.

## Updates

You do not need the installer for updates: on the P30, open Settings, System,
Updater. Using the installer again erases the P30.

---

## For experts

- The installer uses [mtkclient](https://github.com/bkerler/mtkclient) to talk
  to the chip's download mode, which is in the chip itself. Nothing has to be
  unlocked first. On Windows and macOS, mtkclient writes everything. On Linux,
  Android is flashed with fastboot; `--no-fastboot` before the command avoids
  that.
- `install.sh backup` only makes a backup. `--no-super` after `install` or
  `backup` leaves the system partition out, which saves 5 GB and 7 minutes, but
  such a backup cannot be restored.
- `restore <directory>` takes a certain backup instead of the newest.
  `--backups <directory>` keeps the backups somewhere else.
- Checksum of the download: `sha256sum -c nyquistos-*-installer.zip.sha256`.
  The installer checks its own files at every start.
- Licenses: the installer is under the Apache License 2.0, `mtkclient/` under
  the GNU GPL version 3 (unmodified parts of it), and `tools/fastboot` was
  built from the Android sources.
