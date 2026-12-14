# Orpheus TTS in portable C89

A reimplementation of the Dolphin Orpheus 1.06 text-to-speech engine as a portable C89 library, with an NVDA synthesizer add-on. It produces the same samples and index marks as the original `a3s.dll`.

- Eleven languages
- Every engine parameter adjustable
- Command-line tool
- NVDA add-on for 32-bit and 64-bit NVDA

## Download

Compiled packages are under [Releases](https://github.com/joshknnd1982/orpheus-c89/releases). To install the NVDA add-on, open the `.nvda-addon` file while NVDA is running.

## Build

```sh
make
```

The add-on is built on Windows with `NVDA\build_addon.bat` and both MinGW-w64 toolchains.

## Original files needed

The Orpheus language (`LANGUAGE/*.TTS`) and sound effect (`SFX/`) files are needed to run the engine and to build the add-on. They are in `data/`. To build the add-on, run `set ORPHEUS_DIR=..\data` in the `NVDA` folder first.

## Documentation

- [Full technical README](https://github.com/joshknnd1982/orpheus-c89/blob/main/README.md)
- [NVDA add-on notes](https://github.com/joshknnd1982/orpheus-c89/blob/main/NVDA/README.md)

## Rights

Orpheus and its language data belong to Dolphin and its licensors. This repository has no licence file.
