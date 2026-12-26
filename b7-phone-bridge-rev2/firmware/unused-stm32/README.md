# Not used

First Rev 2 attempt: STM32H523CEU6 + TI CC2564C + BTstack. Stopped on 2026-12-25: the STM32 is too expensive.
Nothing here is finished or tested on hardware. The STM32 part (clock, DMA, converters, start-up) was never written.
- `src/bt.c`, `src/app.c` - gateway for 7 watches on BTstack; compiled on a PC, never run
- `patches/btstack-hfp-ag-multi.patch` - own call state per headset in BTstack's `hfp_ag`; compiled, never run
- `src/audio.c`, `tests/audio.c` - 64 kHz converter path with clock correction; its 14 PC tests passed
- `pc/`, `btstack_sources.cmake`, `setup.sh`, `dev-env/` - PC simulation and downloads
