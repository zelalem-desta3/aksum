# Ge'ez / Ethiopic Font Support for AKSUM

AKSUM source files (`.ኣክ`), standard error diagnostics, CLI prompts, and GUI examples use Unicode UTF-8 Ge'ez (`U+1200..U+137F`, Ethiopic Supplement `U+1380..U+139F`, Ethiopic Extended `U+2D80..U+2DDF`).

## Bundled Fonts (when built on systems with Noto Ethiopic)

When built on Ubuntu/Debian systems providing `fonts-noto-core`, AKSUM's distribution `fonts/` folder bundles:

- `NotoSansEthiopic-Regular.ttf`
- `NotoSansEthiopic-Bold.ttf`
- `NotoSansEthiopic-LICENSE.txt` (SIL Open Font License 1.1 / `OFL-1.1`)

## Checking Fonts Locally

```sh
./fonts/check_fonts.sh
# or via AKSUM CLI:
aksum doctor
```

## Installing Ethiopic Fonts Manually

- **Ubuntu / Debian**:
  ```sh
  sudo apt-get update && sudo apt-get install -y fonts-noto-core fonts-sil-abyssinica
  fc-cache -fv
  ```
- **Fedora / RHEL**:
  ```sh
  sudo dnf install -y google-noto-sans-ethiopic-fonts sil-abyssinica-fonts
  fc-cache -fv
  ```
- **Windows**:
  - Windows 10/11 includes **Nyala** and **Ebrima** for Ethiopic rendering.
  - The AKSUM Windows Installer (`AKSUM-Setup-x64.exe`) also checks `%WINDIR%\Fonts` for `NotoSansEthiopic-Regular.ttf`, `ebrima.ttf`, and `nyala.ttf`, and installs `NotoSansEthiopic-*.ttf` when missing.
- **macOS**:
  - macOS includes **Kefa** natively.
  - You can also install Noto Sans Ethiopic into `~/Library/Fonts` or via `brew install --cask font-noto-sans-ethiopic`.
