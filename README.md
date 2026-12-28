# ChameleonDither

**Mastering dither — Benford Wide and TPDF Wide**

ChameleonDither is a 16/24-bit dither plugin built with JUCE and APC UI assets. It is an independent project extracted from the ChameleonProcessor standalone layout.

## Modes

- **Benford Wide** (default): Benford histogram rounding + error feedback, no added TPDF noise, decorrelated channels
- **TPDF Wide:** classic TPDF dither at full 1.0× LSB amount, optional noise shaping

## Controls

- **Target Bits:** 16 / 24 (default 24)
- **Noise Shaping:** off by default (TPDF Wide only)
- **Mode:** Benford Wide / TPDF Wide (default Benford Wide)
- **Bypass:** off

## Build

Windows: double-click `build-install.bat`.

Formats: VST3, AU (macOS), CLAP, Standalone.
