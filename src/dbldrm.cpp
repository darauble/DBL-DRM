/* The C API of include/dbldrm.h over Dream's CDRMReceiver.
 *
 * Derived from sdroxide's drm_shim.cpp (crates/sdroxide-drm, GPL-3.0-or-later,
 * https://github.com/dividebysandwich/sdroxide): the ring buffers, the exception
 * guard and the status flattening are theirs. DBL-DRM adds the decoder thread
 * inside the library, float input with level normalisation, the frame counters
 * and the sticky-lock and MLC settings. */

#include "dbldrm.h"
#include "sdrx_sound.h"

#include "DrmReceiver.h"
#include "GlobalDefinitions.h"
#include "Parameter.h"
#include "sourcedecoders/AudioCodec.h"
#include "util/Settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef DBLDRM_VERSION_STRING
# define DBLDRM_VERSION_STRING "0.0.0"
#endif

/* The sound objects Dream news up deep inside CReceiveData/CWriteData find
   their ring through this thread-local (one decoder per thread). */
static thread_local CSdrxRing* tls_ring = nullptr;
CSdrxRing* sdrx_current_ring() { return tls_ring; }
void sdrx_set_current_ring(CSdrxRing* r) { tls_ring = r; }
const char* CSoundInSdrx::SDRX_DEVICE = "dbldrm";

static thread_local std::string tls_error;

/* Run `body`; any exception becomes `false` plus a reason in `err`. */
template <typename F>
static bool guard(std::string& err, const char* what, F&& body)
{
    try
    {
        body();
        return true;
    }
    catch (CGenErr& e) { err = std::string(what) + ": " + e.strError; }
    catch (std::exception& e) { err = std::string(what) + ": " + e.what(); }
    catch (std::string& e) { err = std::string(what) + ": " + e; }
    catch (const char* e) { err = std::string(what) + ": " + e; }
    catch (...) { err = std::string(what) + ": unknown exception"; }
    return false;
}

class CParamLock
{
public:
    explicit CParamLock(CParameter& p) : param(p) { param.Lock(); }
    ~CParamLock() { param.Unlock(); }
    CParamLock(const CParamLock&) = delete;
    CParamLock& operator=(const CParamLock&) = delete;

private:
    CParameter& param;
};

/* Input capacity: 4 s at 48 kHz, as interleaved shorts. */
static const size_t RING_IN = 48000 * 2 * 4;
static const size_t RING_OUT = 48000 * 2 * 4;
/* Target RMS of the samples handed to Dream (fraction of full scale): an OFDM
   signal runs ~10 dB peak to RMS, this leaves ~26 dB of headroom. */
static const float TARGET_RMS = 0.05f;
static const int STATUS_MS = 200;
static const int MAX_POINTS = 1024;

struct dbldrm
{
    dbldrm_config cfg;
    CSdrxRing ring{RING_IN, RING_OUT};
    std::thread thread;
    std::atomic<bool> stop{false};
    std::atomic<bool> restart{false};
    std::atomic<int> select{-1};
    std::atomic<int> want_constellation{-1};
    std::atomic<bool> failed{false};

    /* Caller side: the level normaliser (serialised by push_mutex). */
    std::mutex push_mutex;
    float level = 0.0f;
    float alpha = 0.0f;
    std::vector<short> scratch;

    /* Shared snapshot. */
    std::mutex snap_mutex;
    dbldrm_status status;
    std::vector<float> points;
    int32_t points_channel = -1;
    int32_t points_qam = 0;
    std::string codecs;
    std::string error;
};

static int qam_of(ECodScheme s)
{
    switch (s)
    {
    case CS_1_SM: return 4;
    case CS_2_SM: return 16;
    default: return 64;
    }
}

static void copy_str(char* dst, size_t cap, const std::string& src)
{
    size_t n = std::min(src.size(), cap - 1);
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

static void reset_status(dbldrm_status* s)
{
    std::memset(s, 0, sizeof(*s));
    s->robustness_mode = -1;
    s->spectrum_occupancy = -1;
    s->doppler_hz = -1.0;
    s->audio_codec = -1;
    s->cur_service = -1;
}

/* Fill `out` from the receiver (decoder thread only). */
static void read_status(CDRMReceiver& rx, dbldrm_status* out)
{
    CParameter& p = *rx.GetParameters();
    CParamLock lock(p);

    ETypeRxStatus in_st = p.ReceiveStatus.InterfaceI.GetStatus();
    ETypeRxStatus out_st = p.ReceiveStatus.InterfaceO.GetStatus();
    out->io_status = int32_t(out_st == NOT_PRESENT ||
                             (in_st != NOT_PRESENT && in_st != RX_OK) ? in_st : out_st);
    out->time_sync_status = int32_t(p.ReceiveStatus.TSync.GetStatus());
    out->frame_sync_status = int32_t(p.ReceiveStatus.FSync.GetStatus());
    out->fac_status = int32_t(p.ReceiveStatus.FAC.GetStatus());
    out->sdc_status = int32_t(p.ReceiveStatus.SDC.GetStatus());
    out->audio_status = int32_t(p.ReceiveStatus.SLAudio.GetStatus());
    out->fac_frames = p.ReceiveStatus.FAC.GetCount();
    out->fac_ok = p.ReceiveStatus.FAC.GetOKCount();
    out->sdc_frames = p.ReceiveStatus.SDC.GetCount();
    out->sdc_ok = p.ReceiveStatus.SDC.GetOKCount();
    out->audio_frames = p.ReceiveStatus.SLAudio.GetCount();
    out->audio_ok = p.ReceiveStatus.SLAudio.GetOKCount();

    out->if_level_db = double(p.GetIFSignalLevel());
    out->has_signal = rx.GetAcquiState() == AS_WITH_SIGNAL ? 1 : 0;

    if (out->has_signal)
    {
        out->snr_db = double(p.GetSNR());
        out->wmer_db = double(p.rWMERMSC);
        out->mer_db = double(p.rMER);
        out->dc_frequency_hz = double(p.GetDCFrequency());
        out->sample_offset_hz = double(p.rResampleOffset);
        if (p.rSigmaEstimate >= 0.0)
        {
            out->doppler_hz = double(p.rSigmaEstimate);
            out->delay_ms = double(p.rMinDelay);
        }
        ERobMode rm = p.GetWaveMode();
        if (rm != RM_NO_MODE_DETECTED)
            out->robustness_mode = int32_t(rm);
        out->spectrum_occupancy = int32_t(p.GetSpectrumOccup());
        out->interleaver_long = p.eSymbolInterlMode == CParameter::SI_LONG ? 1 : 0;
        out->sdc_qam = qam_of(p.eSDCCodingScheme);
        out->msc_qam = qam_of(p.eMSCCodingScheme);
        out->prot_level_a = int32_t(p.MSCPrLe.iPartA);
        out->prot_level_b = int32_t(p.MSCPrLe.iPartB);
        out->num_audio_services = int32_t(p.iNumAudioService);
        out->num_data_services = int32_t(p.iNumDataService);
        out->year = int32_t(p.iYear);
        out->month = int32_t(p.iMonth);
        out->day = int32_t(p.iDay);
        out->utc_hour = int32_t(p.iUTCHour);
        out->utc_minute = int32_t(p.iUTCMin);
        for (int i = 0; i < DBLDRM_MAX_SERVICES && i < MAX_NUM_SERVICES; i++)
        {
            const CService& s = p.Service[i];
            if (s.IsActive())
            {
                copy_str(out->service_label[i], sizeof(out->service_label[i]), s.strLabel);
                out->service_is_audio[i] = s.eAudDataFlag == CService::SF_AUDIO ? 1 : 0;
            }
        }
    }

    const int cur = p.GetCurSelAudioService();
    out->cur_service = int32_t(cur);
    if (cur >= 0 && cur < MAX_NUM_SERVICES)
    {
        const CService& service = p.Service[cur];
        if (service.IsActive())
        {
            copy_str(out->label, sizeof(out->label), service.strLabel);
            copy_str(out->country_code, sizeof(out->country_code), service.strCountryCode);
            copy_str(out->language_code, sizeof(out->language_code), service.strLanguageCode);
            copy_str(out->text_message, sizeof(out->text_message),
                     service.AudioParam.strTextMessage);
            out->service_id = int32_t(service.iServiceID);
            out->bitrate_kbps =
                double(p.GetBitRateKbps(cur, service.eAudDataFlag != CService::SF_AUDIO));
            out->audio_codec = int32_t(service.AudioParam.eAudioCoding);
            out->audio_codec_supported =
                rx.GetAudSorceDec()->CanDecode(service.AudioParam.eAudioCoding) ? 1 : 0;
            out->audio_mode = int32_t(service.AudioParam.eAudioMode);
            out->audio_sample_rate = int32_t(service.AudioParam.eAudioSamplRate);
            out->is_stereo = service.AudioParam.eAudioMode == CAudioParam::AM_STEREO ? 1 : 0;
        }
    }
}

/* Copy one channel's cells (decoder thread only). */
static int read_constellation(CDRMReceiver& rx, int channel, std::vector<float>& out, int& qam)
{
    CVector<_COMPLEX> cells;
    CParameter& p = *rx.GetParameters();
    ECodScheme sdc, msc;
    {
        CParamLock lock(p);
        sdc = p.eSDCCodingScheme;
        msc = p.eMSCCodingScheme;
    }
    switch (channel)
    {
    case DBLDRM_CHANNEL_FAC: rx.GetFACMLC()->GetVectorSpace(cells); qam = 4; break;
    case DBLDRM_CHANNEL_SDC: rx.GetSDCMLC()->GetVectorSpace(cells); qam = qam_of(sdc); break;
    default: rx.GetMSCMLC()->GetVectorSpace(cells); qam = qam_of(msc); break;
    }
    const int have = int(cells.Size());
    out.clear();
    if (have <= 0)
        return 0;
    const int want = std::min(have, MAX_POINTS);
    for (int i = 0; i < want; i++)
    {
        const int src = int((int64_t(i) * have) / want);
        out.push_back(float(cells[src].real()));
        out.push_back(float(cells[src].imag()));
    }
    return want;
}

static std::string codec_versions()
{
    std::string all;
    const CAudioParam::EAudCod wanted[] = {CAudioParam::AC_AAC, CAudioParam::AC_xHE_AAC,
                                           CAudioParam::AC_OPUS};
    for (CAudioParam::EAudCod c : wanted)
    {
        CAudioCodec* codec = CAudioCodec::GetDecoder(c, true);
        if (codec == nullptr || !codec->CanDecode(c))
            continue;
        std::string one = codec->DecGetVersion();
        while (!one.empty() && (one.back() == '\n' || one.back() == '\r'))
            one.pop_back();
        if (one.empty())
            continue;
        if (!all.empty())
            all += "; ";
        all += one;
    }
    return all;
}

/* The decoder thread: builds, drives and destroys the receiver. */
static void run(dbldrm* h, std::promise<std::string>* started)
{
    sdrx_set_current_ring(&h->ring);
    std::string err;
    CSettings* settings = nullptr;
    CDRMReceiver* rx = nullptr;
    const bool ok = guard(err, "open", [&] {
        settings = new CSettings();
        rx = new CDRMReceiver(settings);
        CSettings& s = *settings;
        s.Put("Receiver", "sampleratesig", int(h->cfg.sample_rate));
        s.Put("Receiver", "samplerateaud", int(h->cfg.audio_rate));
        s.Put("Receiver", "inchansel", int(CS_IQ_POS_ZERO));
        s.Put("Receiver", "flipspectrum", h->cfg.flip_spectrum != 0);
        s.Put("Receiver", "mlciter", int(h->cfg.mlc_iterations));
        s.Put("Receiver", "acqwith", int(h->cfg.acq_with_frames));
        s.Put("Receiver", "acqwithout", int(h->cfg.acq_without_symbols));
        s.Put("Receiver", "snddevin", std::string());
        s.Put("Receiver", "snddevout", std::string());
        s.Put("Receiver", "datafilesdirectory", std::string("."));
        s.Put("command", "mode", std::string("receive"));
        rx->LoadSettings();
        rx->SetReceiverMode(RM_DRM);
        rx->InitReceiverMode();
        rx->SetInStartMode();
    });
    if (!ok)
    {
        std::string ignored;
        guard(ignored, "open cleanup", [&] { delete rx; delete settings; });
        started->set_value(err.empty() ? std::string("open failed") : err);
        return;
    }
    {
        std::string codecs;
        guard(err, "codecs", [&] { codecs = codec_versions(); });
        std::lock_guard<std::mutex> lock(h->snap_mutex);
        h->codecs = codecs;
    }
    started->set_value(std::string());

    auto next = std::chrono::steady_clock::now();
    while (!h->stop.load())
    {
        if (h->restart.exchange(false))
        {
            guard(err, "restart", [&] {
                rx->InitReceiverMode();
                rx->SetInStartMode();
            });
        }
        const int want = h->select.exchange(-1);
        if (want >= 0 && want < MAX_NUM_SERVICES)
        {
            guard(err, "select", [&] {
                CParameter& p = *rx->GetParameters();
                CParamLock lock(p);
                p.SetCurSelAudioService(want);
            });
        }
        if (!guard(err, "process", [&] {
                rx->updatePosition();
                rx->process();
            }))
        {
            std::lock_guard<std::mutex> lock(h->snap_mutex);
            h->error = err;
            h->status.failed = 1;
            h->failed = true;
            break;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= next)
        {
            next = now + std::chrono::milliseconds(STATUS_MS);
            dbldrm_status st;
            reset_status(&st);
            guard(err, "status", [&] { read_status(*rx, &st); });
            std::vector<float> pts;
            int qam = 0;
            const int ch = h->want_constellation.load();
            if (ch >= 0)
                guard(err, "constellation", [&] { read_constellation(*rx, ch, pts, qam); });
            std::lock_guard<std::mutex> lock(h->snap_mutex);
            h->status = st;
            if (ch >= 0)
            {
                h->points.swap(pts);
                h->points_channel = ch;
                h->points_qam = qam;
            }
        }
    }
    guard(err, "close", [&] { rx->CloseSoundInterfaces(); });
    guard(err, "free", [&] { delete rx; delete settings; });
    sdrx_set_current_ring(nullptr);
}

extern "C" {

uint32_t dbldrm_api_version(void) { return DBLDRM_API_VERSION; }
size_t dbldrm_config_size(void) { return sizeof(dbldrm_config); }
size_t dbldrm_status_size(void) { return sizeof(dbldrm_status); }

const char* dbldrm_version(void)
{
    return "DBL-DRM " DBLDRM_VERSION_STRING " (Dream 2.2, faad2 2.11.2)";
}

void dbldrm_config_default(dbldrm_config* cfg)
{
    if (cfg == nullptr)
        return;
    cfg->sample_rate = 24000;
    cfg->audio_rate = 48000;
    cfg->mlc_iterations = 1;
    cfg->acq_with_frames = 50;
    cfg->acq_without_symbols = 600;
    cfg->flip_spectrum = 0;
}

dbldrm* dbldrm_new(const dbldrm_config* cfg_in)
{
    dbldrm_config cfg;
    dbldrm_config_default(&cfg);
    if (cfg_in != nullptr)
        cfg = *cfg_in;
    if (cfg.sample_rate != 24000 && cfg.sample_rate != 48000)
    {
        tls_error = "sample_rate must be 24000 or 48000";
        return nullptr;
    }
    if (cfg.audio_rate <= 0)
        cfg.audio_rate = 48000;
    cfg.mlc_iterations = std::max(1, std::min(4, int(cfg.mlc_iterations)));
    if (cfg.acq_with_frames <= 0)
        cfg.acq_with_frames = 10;
    if (cfg.acq_without_symbols <= 0)
        cfg.acq_without_symbols = 150;

    dbldrm* h = nullptr;
    std::string err;
    if (!guard(err, "new", [&] { h = new dbldrm(); }))
    {
        tls_error = err;
        return nullptr;
    }
    h->cfg = cfg;
    h->alpha = 1.0f / (0.5f * float(cfg.sample_rate));
    reset_status(&h->status);

    std::promise<std::string> started;
    std::future<std::string> result = started.get_future();
    if (!guard(err, "thread", [&] { h->thread = std::thread(run, h, &started); }))
    {
        tls_error = err;
        delete h;
        return nullptr;
    }
    std::string why = result.get();
    if (!why.empty())
    {
        h->thread.join();
        delete h;
        tls_error = why;
        return nullptr;
    }
    return h;
}

void dbldrm_free(dbldrm* h)
{
    if (h == nullptr)
        return;
    h->stop = true;
    std::string err;
    guard(err, "free", [&] {
        h->ring.in.stop();
        if (h->thread.joinable())
            h->thread.join();
        delete h;
    });
}

size_t dbldrm_push(dbldrm* h, const float* iq, size_t frames)
{
    if (h == nullptr || iq == nullptr || frames == 0)
        return 0;
    size_t dropped = 0;
    std::string err;
    guard(err, "push", [&] {
        std::lock_guard<std::mutex> lock(h->push_mutex);
        h->scratch.resize(frames * 2);
        for (size_t i = 0; i < frames; i++)
        {
            const float re = iq[2 * i], im = iq[2 * i + 1];
            const float p = re * re + im * im;
            if (std::isfinite(p))
                h->level += h->alpha * (p - h->level);
            const float rms = std::sqrt(h->level);
            const float g = rms > 1e-20f ? 32767.0f * TARGET_RMS / rms : 0.0f;
            auto q = [&](float v) {
                const float s = v * g;
                return short(std::isfinite(s) ? std::max(-32767.0f, std::min(32767.0f, s)) : 0.0f);
            };
            h->scratch[2 * i] = q(re);
            h->scratch[2 * i + 1] = q(im);
        }
        dropped = h->ring.in.push(h->scratch.data(), h->scratch.size()) / 2;
    });
    return dropped;
}

size_t dbldrm_pending(dbldrm* h)
{
    if (h == nullptr)
        return 0;
    return h->ring.in.available() / 2;
}

size_t dbldrm_audio_available(dbldrm* h)
{
    if (h == nullptr)
        return 0;
    return h->ring.out.available() / 2;
}

size_t dbldrm_pull_audio(dbldrm* h, float* lr, size_t frames)
{
    if (h == nullptr || lr == nullptr || frames == 0)
        return 0;
    size_t got = 0;
    std::string err;
    guard(err, "pull", [&] {
        std::vector<short> buf(frames * 2);
        got = h->ring.out.pop(buf.data(), buf.size()) / 2;
        for (size_t i = 0; i < got * 2; i++)
            lr[i] = float(buf[i]) / 32768.0f;
    });
    return got;
}

void dbldrm_get_status(dbldrm* h, dbldrm_status* out)
{
    if (out == nullptr)
        return;
    reset_status(out);
    if (h == nullptr)
        return;
    std::lock_guard<std::mutex> lock(h->snap_mutex);
    *out = h->status;
    out->failed = h->failed ? 1 : 0;
}

void dbldrm_restart(dbldrm* h)
{
    if (h == nullptr)
        return;
    h->ring.in.clear();
    h->restart = true;
}

void dbldrm_select_service(dbldrm* h, int32_t service)
{
    if (h == nullptr || service < 0 || service >= DBLDRM_MAX_SERVICES)
        return;
    h->select = int(service);
}

int32_t dbldrm_constellation(dbldrm* h, int32_t channel, float* out, int32_t max_points,
                             int32_t* qam)
{
    if (h == nullptr || out == nullptr || max_points <= 0)
        return 0;
    if (channel < DBLDRM_CHANNEL_FAC || channel > DBLDRM_CHANNEL_MSC)
        channel = DBLDRM_CHANNEL_MSC;
    h->want_constellation = int(channel);
    std::lock_guard<std::mutex> lock(h->snap_mutex);
    if (h->points_channel != channel)
        return 0;
    const int32_t have = int32_t(h->points.size() / 2);
    const int32_t n = std::min(have, max_points);
    for (int32_t i = 0; i < n; i++)
    {
        const int32_t src = int32_t((int64_t(i) * have) / n);
        out[2 * i] = h->points[2 * src];
        out[2 * i + 1] = h->points[2 * src + 1];
    }
    if (qam != nullptr)
        *qam = h->points_qam;
    return n;
}

const char* dbldrm_codecs(dbldrm* h)
{
    if (h == nullptr)
        return "";
    std::lock_guard<std::mutex> lock(h->snap_mutex);
    return h->codecs.c_str();
}

const char* dbldrm_error(dbldrm* h)
{
    if (h == nullptr)
        return "";
    std::lock_guard<std::mutex> lock(h->snap_mutex);
    return h->error.c_str();
}

const char* dbldrm_last_error(void) { return tls_error.c_str(); }

} // extern "C"
