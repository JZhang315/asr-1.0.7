# Two minutes of football on Windows

**Belmont Marauders vs Cambridge Falcons** · 1280 × 720 · 30 fps · 3,600 frames · 8-bit YUV 4:2:0 · HEVC

**Xin265 preset 1 was fastest at 44.23 fps.** At B=0, it and KS265 Fast both exceeded 30 fps. At B=3, KS265 Fast led in speed and KS265 Medium had the highest combined PSNR among outputs within 0.2% of 2,000 kbps. KS265 Medium and x265 Medium with PSNR tuning were effectively tied on luma, differing by 0.003 dB.

## Results near 2,000 kbps

The bitrate column uses the complete stream size. FPS is end-to-end command-line throughput for the full clip. PSNR-Y measures luma. PSNR-YUV includes chroma. The B column gives the requested setting.

| Encoder | Preset | B | Tune | Target kbps | Actual kbps | FPS | PSNR-Y dB | PSNR-YUV dB |
|---|---|---:|---|---:|---:|---:|---:|---:|
| Xin265 | 1 | 0 | default | 2051 | 1998.6 | 44.23 | 40.784 | 41.803 |
| KS265 | fast | 0 | default | 1982 | 2001.9 | 32.51 | 40.694 | 41.713 |
| x265 | fast | 0 | default | 2000 | 2022.5 | 14.15 | 41.154 | 42.069 |
| x265 | fast | 0 | psnr | 2000 | 2030.9 | 15.16 | 41.350 | 42.241 |
| Xin265 | 3 | 3 | default | 2026 | 2001.7 | 29.07 | 41.947 | 42.991 |
| KS265 | fast | 3 | default | 2019 | 2002.2 | 29.06 | 41.532 | 42.586 |
| KS265 | medium | 3 | default | 2019 | 2001.0 | 23.55 | 41.815 | 42.836 |
| x265 | fast | 3 | default | 2000 | 2032.3 | 14.15 | 41.581 | 42.532 |
| x265 | fast | 3 | psnr | 1961 | 2000.2 | 15.26 | 41.768 | 42.703 |
| x265 | medium | 3 | psnr | 1963 | 2000.5 | 13.92 | 41.818 | 42.789 |

- At **B=0**, Xin265 preset 1 was 36.1% faster than KS265 Fast and had 0.090 dB higher YUV PSNR. Both exceeded the 30 fps playback rate.
- At **B=3**, KS265 Fast ran 7.4% faster than Xin265 preset 3. Xin265 scored 0.105 dB higher on combined YUV, with a bitrate difference under 0.5 kbps. Neither sustained 30 fps on one core.
- **The closest comparison changed with bitrate.** With PSNR tuning, x265 Medium initially produced 2,037.4 kbps and beat KS265 Medium by 0.024 dB on YUV. At 2,000.5 and 2,001.0 kbps respectively, KS265 Medium led by 0.046 dB and encoded 1.69 times as many frames per second. These PSNR differences are small. x265 retained a 0.003 dB advantage on luma at the closer bitrate.
- **The remaining bitrate differences matter.** The Xin265 and KS265 outputs were within 2.3 kbps of 2,000. Both adjusted x265 outputs were within 0.5 kbps. The x265 Fast B=0 entries and x265 Fast B=3 with default tuning used 1.1–1.6% more than 2,000 kbps. The extra bits can raise PSNR.

### Additional x265 runs at a requested 2,000 kbps

The two PSNR-tuned B=3 runs below used more bits than the adjusted runs above. Both are included to show the sensitivity of the comparison to file size.

| Encoder | Preset | B | Tune | Target kbps | Actual kbps | FPS | PSNR-Y dB | PSNR-YUV dB |
|---|---|---:|---|---:|---:|---:|---:|---:|
| x265 | fast | 3 | psnr | 2000 | 2039.4 | 14.98 | 41.842 | 42.774 |
| x265 | medium | 3 | psnr | 2000 | 2037.4 | 13.54 | 41.891 | 42.859 |


## Source and input

Belmont Media Center filmed the [September 11, 2025 game](https://videoplayer.telvue.com/player/uClcIN88BHKHJoveFoaVN_8_5Tg72P0o/playlists/6559/media/974748) at Harris Field. I used the original 1080p30 transport stream from the [Internet Archive item](https://archive.org/details/snafuinfinitysoccer-boys_091125-vs-cambridge). The item lists CC0. The sample covers source timestamps from 15:00 through the frame immediately before 17:00. It is a continuous passage of play with the broadcast score graphic intact.

The transport stream contained exactly 3,600 distinct presentation timestamps in this range, each separated by 3,000 ticks on its 90 kHz clock. FFmpeg 6.1.1 decoded the video, dropped the audio and scaled each frame to 1280 × 720 with Lanczos. There was no frame-rate conversion or looping. The raw comparison reference has 4,976,640,000 bytes. It represents the decoded broadcast, which was already compressed when published.

## Measurement method

- All executables ran natively on Windows 10, AMD Ryzen 9 5950X. The Xin265 executable came from the Windows build files and AVX2. KS265 was the [Kingsoft Cloud Windows x64 encoder](https://github.com/ksvc/ks265codec/blob/cd09626e643aed214ed3f52e30429a8b5d8262e2/win/Appencoder) version 2.6.1.3, using offline latency. x265 was the stock 8-bit 4.4 build with assembly enabled. Rows marked PSNR use x265's explicit PSNR tune.
- Each encoder used single-pass ABR. After a preliminary test at 2,000 kbps, I adjusted the Xin265 and KS265 arguments in proportion to the observed output size to bring them closer to 2,000 kbps. I initially used a 2,000 kbps target for x265. The two highest YUV scores were close, so I repeated both PSNR-tuned B=3 settings with reduced targets. All adjustments used the formula 2,000 × 2,000 ÷ initial actual kbps, rounded to the nearest kbps. The tables include both x265 measurements and the calibration CSV includes the initial Xin265 and KS265 results.
- I requested a 250-frame intra period. x265 Fast and Medium default to 250, and the KS265 and Xin265 command lines set it explicitly. Actual picture counts can differ because of scene cuts and GOP alignment. B=0 uses display order. Xin265 can label low-delay inter pictures as B slices even at this setting. B=3 allows reordering. See results.csv for the decoded picture types.
- Each encoder requested one thread. All helper threads shared that process's logical CPU. Two tests at most ran simultaneously, pinned to logical CPUs 6 and 12 on different physical cores and separate processor chiplets. Speed is 3,600 divided by the wall seconds of one uninterrupted full-clip run per configuration. It includes process startup, cached input, frame processing, output and draining. Each output was decoded and scored after its timed run. When one core finished its scheduled encodes, it began checking the completed streams while the second core finished encoding.
- The initial high-concurrency test caused substantial clock changes. Those speed measurements and all interrupted encodes were excluded. One-second CPU clock samples averaged 3.88 to 3.99 GHz across the final runs. Differences in workload, clip duration and concurrency limit comparisons with the earlier synthetic test. One run per setting cannot resolve small timing differences reliably.
- Bitrate is bytes × 8 ÷ 120 ÷ 1,000. Strict FFmpeg decoding verified each output had 3,600 frames at the expected resolution and pixel format. I compared frames in presentation order. PSNR uses a peak of 255 and pooled squared error before taking the logarithm. This gives sample weights of 4, 1 and 1 for Y, U and V in the combined result. An independent integer sum of squared errors agreed with FFmpeg's PSNR filter to within 0.000002 dB on each channel and combined.
- This is a measurement of one match segment and specific presets. Similar preset names do not guarantee equivalent complexity. PSNR quantifies sample fidelity and may rank encoders differently from perceived quality.

## Reading the files

The interactive comparison works offline and lets you switch B settings, select luma or combined PSNR, and inspect any second of the match. The stills show the input halfway through that second. The table covers the complete clip. The one-second figures use the 30 frames in that second, with encoded packet bytes grouped by display time.

The results archive includes the summary, each encoder log and command, per-second bitrate and quality, per-frame error data, input and output hashes, timing diagnostics and scripts for repeating the experiment. See reproduce/README.md for instructions.
