# Development setup (Windows)
- PlatformIO core dir must have no spaces: `setx PLATFORMIO_CORE_DIR "C:\PlatformIO"`.
- 64-bit MinGW at `C:\mingw64` (used by `sim/fix_mingw_path.py`).
- Sim: `cd sim; pio run -e sim_round` (240 round) or `-e sim_rect` (172x320). Run `.pio/build/<env>/program.exe [--shot <ms> out.png]`.
- Always build the device env before committing (int32_t differs MinGW vs riscv32).
