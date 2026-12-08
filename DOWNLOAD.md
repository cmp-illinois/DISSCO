# Download DISSCO

Go to the [latest DISSCO release](https://github.com/cmp-illinois/DISSCO/releases/latest) page and scroll down to the assets section for the downloads. Below are detailed the specific install instructions for each operating system.

DISSCO includes three components:

- **CMOD**: the composition module.
- **LASS**: the sound synthesis library used by CMOD. It is built into the application and needs no separate download or installation.
- **LASSIE**: the graphical editor for creating and running DISSCO projects.

Download a `DISSCO-*` asset for the complete application. The optional `CMOD-*` assets provide CMOD with LASS for command-line use, without LASSIE.

AppImage is a Linux format. The standalone CMOD download for Windows is a `.zip` archive.

Released binaries are available for Windows x64, Linux x86_64, and macOS on Apple Silicon (arm64) and Intel (x86_64). Choose the package matching your Mac’s processor. If there is no asset for your CPU architecture, use the [source-build guides](#building-from-source) instead of running a mismatched binary.

## Windows 10 or 11 (x64)

### Complete DISSCO application

1. Download `DISSCO-<version>-Windows.exe`.
2. Run the installer and follow its prompts. Windows may request administrator approval because the installer registers `.dissco` files for all users.
3. Start LASSIE from the Start menu or by opening a `.dissco` file.

The installer includes all three DISSCO components, Qt, and CMOD's audio libraries.

### Standalone CMOD

1. Download `CMOD-<version>-Windows-x64.zip`.
2. Extract the entire ZIP. Do not run `cmod.exe` from inside the ZIP or copy it away from the included DLL files.
3. Open a terminal in the extracted folder and run:

   ```powershell
   .\Run-CMOD.bat --help
   .\Run-CMOD.bat C:\path\to\project.dissco
   ```

The archive includes the Microsoft Visual C++ runtime and CMOD's audio libraries. It does not require administrator access.

## macOS (Apple Silicon)

Prebuilt macOS packages are available for Apple Silicon Macs (M-series chips). These packages are signed with the University of Illinois Developer ID certificate and notarized by Apple.

### Complete DISSCO application

1. Download `DISSCO-<version>-macOS-arm64.zip`.
2. Double-click the ZIP to extract `lassie.app`.
3. Drag `lassie.app` into your Applications folder.
4. Open LASSIE from Applications. If macOS asks you to confirm opening an application downloaded from the internet, click **Open**.

The app includes LASSIE, CMOD, LASS, Qt, and the required audio libraries. Homebrew and a separate Qt installation are not required.

### Standalone CMOD

For command-line use without LASSIE, choose either of these packages:

- **DMG (recommended):** `CMOD-<version>-Darwin-arm64-signed-notarized.dmg`. The disk image includes a stapled notarization ticket.
- **Archive:** `CMOD-<version>-Darwin-arm64-signed-notarized.tar.gz`. This contains the same signed and notarized binaries, but macOS may need internet access to retrieve their notarization ticket.

“Darwin” in the filenames refers to macOS.

For the DMG, double-click it and copy all its contents into a folder on your Mac. For the archive, extract it. Keep the `bin` and `lib` directories together; do not move `cmod` out of `bin`.

Open Terminal, change into the folder containing `bin` and `lib`, then run:

```bash
./bin/cmod --help
./bin/cmod /path/to/project.dissco
```

CMOD is a command-line tool and does not open a graphical application window.

## macOS (Intel)

This package supports Intel Macs (x86_64) running macOS 14 or later.

### Complete DISSCO application

1. Download `DISSCO-2.2.2-macOS-x86_64-signed-notarized.zip` from the release assets.
2. Double-click the ZIP to extract `lassie.app`.
3. Drag `lassie.app` into your Applications folder.
4. Open LASSIE from Applications. If macOS asks you to confirm opening an application downloaded from the internet, click **Open**.

The application is signed with the University of Illinois Developer ID certificate and notarized by Apple. It includes LASSIE, CMOD, LASS, Qt, and the required audio libraries. Homebrew and a separate Qt installation are not required.

Choose the `x86_64` package for Intel Macs and the `arm64` package for Apple Silicon Macs.

## Linux

Choose the asset whose architecture matches `uname -m`. The current automated release uses `x86_64`.

### Complete DISSCO application

Download `DISSCO-<version>-Linux-<architecture>.AppImage`, then make it executable and run it:

```bash
chmod +x DISSCO-<version>-Linux-<architecture>.AppImage
./DISSCO-<version>-Linux-<architecture>.AppImage
```

### Standalone CMOD

Download `CMOD-<version>-Linux-<architecture>.AppImage`, then make it executable and run it:

```bash
chmod +x CMOD-<version>-Linux-<architecture>.AppImage
./CMOD-<version>-Linux-<architecture>.AppImage --help
./CMOD-<version>-Linux-<architecture>.AppImage /path/to/project.dissco
```

See the [AppImage quickstart](https://docs.appimage.org/introduction/quickstart.html) for graphical instructions and troubleshooting.

## Score and PDF output

All release packages include the libraries needed for audio synthesis. They do not include LilyPond. Install [LilyPond](https://lilypond.org/download.html) separately and make its executable available on `PATH` when you need score or PDF output from either DISSCO or standalone CMOD.

## Verify the download

Download `SHA256SUMS` from the same release. Compare the checksum for the asset you downloaded before running it.

On Linux:

```bash
sha256sum DISSCO-<version>-Linux-<architecture>.AppImage
```

On Windows PowerShell:

```powershell
Get-FileHash .\DISSCO-<version>-Windows.exe -Algorithm SHA256
```

The printed hash must match the corresponding line in `SHA256SUMS`.

## Building from source

These are download instructions for released binaries. Developers who need to build from source should use [BUILDING_LINUX.md](BUILDING_LINUX.md), [BUILDING_MACOS.md](BUILDING_MACOS.md), or [BUILDING_WINDOWS.md](BUILDING_WINDOWS.md).
