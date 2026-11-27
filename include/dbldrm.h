/* DBL-DRM: a Digital Radio Mondiale receiver library (libdbldrm.so.1).
 *
 * Complex baseband in, decoded programme audio and a status snapshot out.
 * The receiver is Dream 2.2 (with the fixes listed in
 * third_party/dream/PROVENANCE.md), AAC is decoded by the built-in faad2,
 * xHE-AAC by a libfdk-aac.so.2 found at run time (if any).
 *
 * Threading: each handle runs its own decoder thread. Every function here may
 * be called from any thread; one handle's calls are serialised internally.
 * No C++ exception ever leaves this library.
 *
 * Licence: GPL-3.0-or-later (see LICENSE and CREDITS.md). */
#ifndef DBLDRM_H
#define DBLDRM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__)
# define DBLDRM_API __attribute__((visibility("default")))
#else
# define DBLDRM_API
#endif

/* Bumped when a struct or a function below changes incompatibly. */
#define DBLDRM_API_VERSION 1

typedef struct dbldrm dbldrm;

typedef struct {
    /* Rate of the complex samples pushed in: 24000 or 48000 Hz. 24000 decodes
       the same for a third less CPU. */
    int32_t sample_rate;
    /* Rate of the decoded audio pulled out (48000 is usual). */
    int32_t audio_rate;
    /* MSC decoder iterations, 1..4 (1 is Dream's default; 3 gains ~0.3 dB
       for ~15 % more CPU). */
    int32_t mlc_iterations;
    /* FAC frames in a row without a CRC before a found signal is given up and
       acquisition restarts (Dream: 10, DBL-DRM default: 50 = "sticky"). */
    int32_t acq_with_frames;
    /* OFDM symbols without a FAC before a search restarts (Dream: 150,
       DBL-DRM default: 600). */
    int32_t acq_without_symbols;
    /* 1 = the spectrum is mirrored (an LSB-like input). */
    int32_t flip_spectrum;
} dbldrm_config;

/* Per-stage receive status (dbldrm_status.*_status). */
#define DBLDRM_RX_NONE      0   /* not present / not yet */
#define DBLDRM_RX_CRC_ERROR 1
#define DBLDRM_RX_DATA_ERROR 2
#define DBLDRM_RX_OK        3

#define DBLDRM_MAX_SERVICES 4

typedef struct {
    int32_t io_status;
    int32_t time_sync_status;
    int32_t frame_sync_status;
    int32_t fac_status;
    int32_t sdc_status;
    int32_t audio_status;

    int32_t has_signal;          /* acquired: two FACs in a row decoded */
    double  if_level_db;
    double  snr_db;
    double  wmer_db;
    double  mer_db;
    double  dc_frequency_hz;     /* where the signal sits in Dream's band */
    double  sample_offset_hz;
    double  doppler_hz;          /* < 0 when not estimated */
    double  delay_ms;

    int32_t robustness_mode;     /* 0=A 1=B 2=C 3=D 4=E, -1 unknown */
    int32_t spectrum_occupancy;  /* 0..5 = 4.5/5/9/10/18/20 kHz, -1 unknown */
    int32_t interleaver_long;    /* 1 = 2 s, 0 = 400 ms */
    int32_t sdc_qam;             /* 4 or 16 (0 unknown) */
    int32_t msc_qam;             /* 4, 16 or 64 (0 unknown) */
    int32_t prot_level_a;
    int32_t prot_level_b;

    int32_t num_audio_services;
    int32_t num_data_services;
    int32_t cur_service;
    double  bitrate_kbps;
    int32_t audio_codec;         /* 0 AAC, 1 Opus, 2 reserved, 3 xHE-AAC, -1 none */
    int32_t audio_codec_supported;
    int32_t audio_mode;          /* 0 mono, 1 parametric stereo, 2 stereo */
    int32_t audio_sample_rate;   /* Dream's EAudSamRat */
    int32_t is_stereo;

    /* UTF-8, NUL-terminated: the selected service. */
    char    label[65];
    char    text_message[257];
    char    country_code[8];
    char    language_code[8];
    int32_t service_id;

    /* Every service of the multiplex: label ("" if inactive), 1 = audio. */
    char    service_label[DBLDRM_MAX_SERVICES][65];
    int32_t service_is_audio[DBLDRM_MAX_SERVICES];

    /* Broadcast time, all zero when none is carried. */
    int32_t year, month, day, utc_hour, utc_minute;

    /* Cumulative counts since dbldrm_new (frames seen / with a good CRC). */
    int64_t fac_frames, fac_ok;
    int64_t sdc_frames, sdc_ok;
    int64_t audio_frames, audio_ok;

    /* 1 when the decoder thread stopped on an error (dbldrm_error says why). */
    int32_t failed;
} dbldrm_status;

#define DBLDRM_CHANNEL_FAC 0
#define DBLDRM_CHANNEL_SDC 1
#define DBLDRM_CHANNEL_MSC 2

DBLDRM_API uint32_t dbldrm_api_version(void);
/* sizeof the two structs as this library was built (a binding checks them). */
DBLDRM_API size_t dbldrm_config_size(void);
DBLDRM_API size_t dbldrm_status_size(void);
/* "DBL-DRM 1.0.0 (Dream 2.2, faad2 2.11.2)". */
DBLDRM_API const char* dbldrm_version(void);
DBLDRM_API void dbldrm_config_default(dbldrm_config* cfg);

/* Start a receiver; NULL on failure (dbldrm_last_error says why). */
DBLDRM_API dbldrm* dbldrm_new(const dbldrm_config* cfg);
/* Stop its thread and free it. */
DBLDRM_API void dbldrm_free(dbldrm* h);

/* Queue `frames` complex samples, interleaved I,Q, at any scale (the level is
   normalised inside). Never blocks; returns the frames dropped because the
   decoder fell more than 4 s behind. */
DBLDRM_API size_t dbldrm_push(dbldrm* h, const float* iq, size_t frames);
/* Input frames queued and not yet taken by the decoder. */
DBLDRM_API size_t dbldrm_pending(dbldrm* h);
/* Decoded stereo frames waiting. */
DBLDRM_API size_t dbldrm_audio_available(dbldrm* h);
/* Take up to `frames` stereo frames (interleaved L,R, -1..1); returns how many. */
DBLDRM_API size_t dbldrm_pull_audio(dbldrm* h, float* lr, size_t frames);

/* The latest snapshot (refreshed by the decoder about 5 times a second). */
DBLDRM_API void dbldrm_get_status(dbldrm* h, dbldrm_status* out);
/* Re-acquire from scratch (after a retune) and drop queued input. */
DBLDRM_API void dbldrm_restart(dbldrm* h);
/* Decode another service of the multiplex (0..3). */
DBLDRM_API void dbldrm_select_service(dbldrm* h, int32_t service);

/* Equalised cells of one logical channel as interleaved re,im (at most
   `max_points`, an even stride over the frame). Asking starts the copying;
   the first call may return 0. `qam` receives 4, 16 or 64. */
DBLDRM_API int32_t dbldrm_constellation(dbldrm* h, int32_t channel, float* out,
                                        int32_t max_points, int32_t* qam);

/* The audio codecs this build can decode, e.g. "faad2 2.11.2; FDK ..." ("" before
   the first decoder has started). */
DBLDRM_API const char* dbldrm_codecs(dbldrm* h);
/* Why the decoder thread failed ("" if it did not). Valid until dbldrm_free. */
DBLDRM_API const char* dbldrm_error(dbldrm* h);
/* Why the last dbldrm_new on this thread failed. */
DBLDRM_API const char* dbldrm_last_error(void);

#ifdef __cplusplus
}
#endif

#endif
