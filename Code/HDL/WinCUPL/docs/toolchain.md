# WinCUPL toolchain

The supported build entry points and configuration are documented in the
[project README](../README.md). All entry points use
`validation/build.py` to compile, simulate and verify outputs before
publishing JEDEC files.

The installed compiler identifies itself as CUPL(WM) 5.0a with device library
DLIB-h-40-1. Compilation targets `g22v10` and generates 5,892-fuse JEDEC maps.
The integrated `-s` simulator is used. Source headers must include the full
metadata fields: this installed compiler fails internally with the shortened
headers. Keep Name, PartNo, Location, Device, Date, Revision, Designer, Company
and Assembly declarations when editing a source.

Source filenames and their Name declarations differ. The build stages each
source under its declared design name so the compiler, simulation vectors
and generated artifacts use consistent basenames.
