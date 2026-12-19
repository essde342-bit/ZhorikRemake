# ZhorikRemake

Windows x64 external read-only overlay prototype for Counter-Strike 2.

Controls:
- Right Shift: show or hide menu.
- Click the ESP row: enable or disable boxes.
- END: close the loader.

GitHub Actions builds ZhorikESP.dll and ZhorikLoader.exe. Download the artifact from the latest successful workflow run.

Compatibility warning: offsets embedded in src/esp.cpp were copied from the public a2x/cs2-dumper output at project setup. CS2 updates can invalidate them. This version estimates box height using a 72-unit vertical offset. It has not yet been verified against the current game binary or in a live match. Successful compilation alone does not prove in-game correctness.

Run with CS2 already open. Keep the DLL beside the loader EXE. This overlay reads game memory without writing to the game, injecting into CS2, patching it, or bypassing anti-cheat. Use only where third-party overlays are permitted.
