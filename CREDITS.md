# Credits

DBL-DRM is a thin layer over other people's work. Thank you to all of them.

## Dream (the receiver)

`third_party/dream`: the Dream AM/DRM receiver, version 2.2, begun at Technische Universität Darmstadt. Copyright (C) Volker Fischer, Alexander Kurpiers, Andrea Russo, Julian Cable, Andrew Murphy, Oliver Haffenden, Stéphane Fillod, David Flamand and the other contributors listed in `third_party/dream/AUTHORS`. Licence: GNU GPL version 2 or later (`third_party/dream/COPYING`). Upstream: <https://sourceforge.net/projects/drm/>.

## sdroxide (the fixes and the shim)

The Dream tree here is the one vendored by sdroxide (<https://github.com/dividebysandwich/sdroxide>, by dividebysandwich and contributors, GPL-3.0-or-later), with its eighteen fixes for thread safety, faad2 2.10+, xHE-AAC framing, audio concealment and malformed broadcasts (`third_party/dream/PROVENANCE.md`). The ring-buffer sound shim (`src/shim/sdrx_sound.h`), the FFTW replacement (`src/shim/fftw3.h`, `src/shim/fftw_compat.c`) and the structure of `src/dbldrm.cpp` come from sdroxide's `crates/sdroxide-drm`.

## faad2 (AAC)

`third_party/faad2`: FAAD2 2.11.2, Freeware Advanced Audio (AAC) Decoder including SBR decoding. Copyright (C) 2003-2005 M. Bakker, Nero AG, and the contributors in `third_party/faad2/AUTHORS`; maintained at <https://github.com/knik0/faad2>. Licence: GNU GPL version 2 or later (`third_party/faad2/COPYING`, `README`). Code from FAAD2 is copyright (c) Nero AG, www.nero.com.

## Fraunhofer FDK AAC (headers only)

`third_party/fdk-aac`: five public headers of the Fraunhofer FDK AAC codec library 2.0.3, © Fraunhofer-Gesellschaft zur Förderung der angewandten Forschung e.V., under the Software License for The Fraunhofer FDK AAC Codec Library for Android (`third_party/fdk-aac/NOTICE`). They describe the library's interface; the library itself is not part of DBL-DRM and is only used if installed on the system (`libfdk-aac.so.2`), for xHE-AAC.

## Opus

Dream loads `libopus` at run time when it is installed, for Opus services. Opus is © Xiph.Org Foundation and contributors, BSD licence; it is not part of DBL-DRM.

## DBL-DRM

The C API, the decoder thread, the level normalisation, the frame counters, the sticky-lock settings, the `thread_local` fix in `sync/FreqSyncAcq.cpp`, the build and `dbldrm-file`: GPL-3.0-or-later, written for ShellSDR.
