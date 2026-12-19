# Installing AKSUM on Linux

AKSUM natively supports Linux `x86_64` with built-in ELF64 generation and a static Linux syscall runtime—meaning compiled standalone programs require **no C compiler, linker, or external runtime** at deploy time.

## Option 1: Debian / Ubuntu (`.deb` package)

1. Download `aksum_3.0.1-1_amd64.deb` and `aksum_3.0.1-1_amd64.deb.sha256`.
2. Verify checksum integrity:
   ```sh
   sha256sum -c aksum_3.0.1-1_amd64.deb.sha256
   ```
3. Install the package:
   ```sh
   sudo dpkg -i aksum_3.0.1-1_amd64.deb
   sudo apt-get install -f   # only if optional dependencies were missing
   ```
4. Verify:
   ```sh
   aksum --version
   aksum doctor
   ```

Installed FHS paths:
- Binary: `/usr/bin/aksum`
- Toolchain & Stdlib: `/usr/lib/aksum/`
- XDG MIME (`.ኣክ` / `.ak`): `/usr/share/mime/packages/aksum.xml`
- Docs & API Reference: `/usr/share/doc/aksum/`

## Option 2: Portable Tarball (`install.sh`)

```sh
sha256sum -c aksum-3.0.1-linux-x86_64.tar.gz.sha256
tar -xzf aksum-3.0.1-linux-x86_64.tar.gz
cd AKSUM
sha256sum -c SHA256SUMS
./install.sh --prefix "$HOME/.local" --add-path
```

Source your profile (`source ~/.profile`) or open a new shell, then run:

```sh
aksum setup
aksum doctor
```

## Option 3: Fedora / RHEL / Rocky Linux (RPM)

Build or install the RPM package using `packaging/linux/build_rpm.sh` and `packaging/linux/aksum.spec`:

```sh
bash packaging/linux/build_rpm.sh
sudo dnf install -y dist/aksum-3.0.1-1.*.x86_64.rpm
```

## Ge'ez Ethiopic Font Setup

For crisp rendering of `.ኣክ` keywords and Ge'ez terminal output:

```sh
sudo apt-get install -y fonts-noto-core
./fonts/check_fonts.sh
```
