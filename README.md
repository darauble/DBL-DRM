# DBL-DRM

A Digital Radio Mondiale (DRM30) receiver as one shared library, `libdbldrm.so.1`, with a small C API (`include/dbldrm.h`): complex baseband in, decoded programme audio and a status snapshot out. It is the decoder of ShellSDR's DRM VFO type, which loads it at run time.

The receiver is [Dream](https://sourceforge.net/projects/drm/) 2.2 with the fixes collected by [sdroxide](https://github.com/dividebysandwich/sdroxide) and a few of DBL-DRM's own; AAC is decoded by the built-in [faad2](https://github.com/knik0/faad2) 2.11.2, xHE-AAC by a `libfdk-aac.so.2` found on the system at run time (if there is one). Everything needed to build it is in this tree: no Qt, FFTW, libsndfile or other library, and no git submodules.

## Building

Needs CMake 3.18+, a C and C++ compiler and pthreads.

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
ctest --test-dir build
```

This gives `build/libdbldrm.so.1`, the `dbldrm-file` tool and the API test. `-DDBLDRM_BUILD_TOOLS=OFF -DDBLDRM_BUILD_TESTS=OFF` builds the library only (what ShellSDR's `tools/dev` does, for x64 and arm64, in its build containers). Only the `dbldrm_*` functions are exported.

## dbldrm-file

Decodes a recording offline and prints the CRC counts of the FAC, SDC and audio frames per interval, then what was found:

```
dbldrm-file IN.wav [--start S] [--dur S] [--shift HZ] [--rate 24000|48000]
            [--mlc N] [--acq-with N] [--acq-without N] [--report S] [--out AUDIO.wav]
```

`IN.wav` is complex baseband (2 channels, I and Q, 16-bit or float) at any rate, e.g. a ShellSDR or SDR++ baseband recording; `--shift` moves the DRM channel's center to 0 Hz. `--out` writes the decoded audio.

## The API in short

`dbldrm_new` starts a receiver with its own thread; `dbldrm_push` queues complex samples (24 or 48 kHz, any level: it is normalised inside); `dbldrm_pull_audio` takes decoded stereo; `dbldrm_get_status` gives sync lights, SNR, robustness mode, bandwidth, QAM, services, label, text message, broadcast time and cumulative CRC counts; `dbldrm_restart` re-acquires after a retune; `dbldrm_select_service` picks a service; `dbldrm_constellation` reads equalised cells. Every function may be called from any thread and no exception leaves the library.

## Defaults that differ from Dream

Measured on a KTWR recording with noise added (mode B, 16-QAM) and on a weak off-air signal:

- **24 kHz input** (`sample_rate`): decodes the same as 48 kHz for a third less CPU.
- **Sticky lock** (`acq_with_frames` 50, `acq_without_symbols` 600; Dream: 10 and 150): a weak, fading signal is held instead of re-acquired every few seconds. Twice the FAC frames on a 3 dB signal, no change on good ones.
- `mlc_iterations` stays 1; 3 gains about 0.3 dB for 15 % more CPU.

What Dream needs: on that recording, 64 % of audio frames decode at 12 dB SNR, 39 % at 10 dB, 11 % at 8 dB, nothing below 6 dB (16-QAM, protection level 1). FAC and SDC (4-QAM) still decode about half the time at 3 dB.

## Licence

GPL-3.0-or-later as a whole (`LICENSE`). Dream and faad2 are GPL-2.0-or-later, the parts from sdroxide GPL-3.0-or-later; the fdk-aac headers are under the FDK licence and no Fraunhofer code is compiled in. See `CREDITS.md` and the `PROVENANCE.md` of each `third_party/` folder.
