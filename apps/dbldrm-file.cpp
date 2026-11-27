// dbldrm-file: decode a DRM recording (complex baseband WAV) offline and print
// what the receiver makes of it, with CRC counts per interval.
//
//   dbldrm-file IN.wav [--start S] [--dur S] [--shift HZ] [--rate 24000|48000]
//               [--mlc N] [--acq-with N] [--acq-without N] [--report S] [--out AUDIO.wav]
//
// IN.wav: 2 channels (I, Q), 16-bit PCM or 32-bit float, any sample rate (it is
// resampled to the decoder's rate). --shift moves the signal by HZ before decoding
// (to put the DRM channel's center at 0 Hz).

#include "dbldrm.h"

#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Wav {
    std::ifstream f;
    uint32_t rate = 0;
    uint16_t channels = 0, bits = 0, format = 0;
    uint64_t data_start = 0, frames = 0;
};

bool open_wav(const char* path, Wav& w)
{
    w.f.open(path, std::ios::binary);
    if (!w.f)
        return false;
    char hdr[12];
    w.f.read(hdr, 12);
    if (!w.f || std::memcmp(hdr, "RIFF", 4) != 0 || std::memcmp(hdr + 8, "WAVE", 4) != 0)
        return false;
    for (;;) {
        char id[4];
        uint32_t size = 0;
        w.f.read(id, 4);
        w.f.read(reinterpret_cast<char*>(&size), 4);
        if (!w.f)
            return false;
        if (std::memcmp(id, "fmt ", 4) == 0) {
            std::vector<char> b(size);
            w.f.read(b.data(), size);
            std::memcpy(&w.format, &b[0], 2);
            std::memcpy(&w.channels, &b[2], 2);
            std::memcpy(&w.rate, &b[4], 4);
            std::memcpy(&w.bits, &b[14], 2);
            if (w.format == 0xFFFE && size >= 26)
                std::memcpy(&w.format, &b[24], 2);
        } else if (std::memcmp(id, "data", 4) == 0) {
            w.data_start = uint64_t(w.f.tellg());
            w.frames = size / (uint64_t(w.channels) * (w.bits / 8));
            return w.channels == 2 &&
                   ((w.format == 1 && w.bits == 16) || (w.format == 3 && w.bits == 32));
        } else {
            w.f.seekg(size + (size & 1), std::ios::cur);
        }
    }
}

// Read up to n frames as complex floats.
size_t read_frames(Wav& w, std::vector<std::complex<float>>& out, size_t n)
{
    out.clear();
    if (w.bits == 16) {
        std::vector<int16_t> b(n * 2);
        w.f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size() * 2));
        size_t got = size_t(w.f.gcount()) / 4;
        for (size_t i = 0; i < got; i++)
            out.emplace_back(b[2 * i] / 32768.0f, b[2 * i + 1] / 32768.0f);
    } else {
        std::vector<float> b(n * 2);
        w.f.read(reinterpret_cast<char*>(b.data()), std::streamsize(b.size() * 4));
        size_t got = size_t(w.f.gcount()) / 8;
        for (size_t i = 0; i < got; i++)
            out.emplace_back(b[2 * i], b[2 * i + 1]);
    }
    return out.size();
}

// Windowed-sinc (Kaiser) resampler, any ratio.
class Resampler {
public:
    Resampler(double fin, double fout) : step_(fin / fout)
    {
        const double fc = 0.5 * std::min(fin, fout) / fin * 0.94;
        table_.resize((TAPS + 1) * PH);
        auto i0 = [](double x) {
            double s = 1, t = 1;
            for (int k = 1; k < 30; k++) {
                t *= (x / 2) / k;
                s += t * t;
            }
            return s;
        };
        const double beta = 8.0;
        for (size_t j = 0; j < table_.size(); j++) {
            const double x = double(j) / PH - TAPS / 2.0;
            const double r = x / (TAPS / 2.0);
            const double win = std::fabs(r) >= 1 ? 0 : i0(beta * std::sqrt(1 - r * r)) / i0(beta);
            const double sinc = x == 0 ? 2 * fc : std::sin(M_PI * 2 * fc * x) / (M_PI * x);
            table_[j] = float(sinc * win);
        }
        hist_.assign(TAPS, {0, 0});
    }
    void push(const std::vector<std::complex<float>>& in, std::vector<std::complex<float>>& out)
    {
        hist_.insert(hist_.end(), in.begin(), in.end());
        while (pos_ + TAPS < double(hist_.size())) {
            const double base = std::floor(pos_);
            const size_t b = size_t(base);
            const size_t off = size_t((1.0 - (pos_ - base)) * PH);
            std::complex<float> acc{0, 0};
            for (size_t k = 0; k < TAPS; k++)
                acc += hist_[b + k] * table_[std::min(k * PH + off, table_.size() - 1)];
            out.push_back(acc);
            pos_ += step_;
        }
        const size_t drop = std::min(size_t(std::floor(pos_)), hist_.size());
        hist_.erase(hist_.begin(), hist_.begin() + long(drop));
        pos_ -= double(drop);
    }

private:
    static constexpr size_t TAPS = 48, PH = 1024;
    double step_, pos_ = 0;
    std::vector<float> table_;
    std::vector<std::complex<float>> hist_;
};

void write_wav(const std::string& path, const std::vector<float>& lr, uint32_t rate)
{
    std::ofstream o(path, std::ios::binary);
    const uint32_t data = uint32_t(lr.size() * 2);
    auto u32 = [&](uint32_t v) { o.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { o.write(reinterpret_cast<const char*>(&v), 2); };
    o.write("RIFF", 4); u32(36 + data); o.write("WAVEfmt ", 8); u32(16);
    u16(1); u16(2); u32(rate); u32(rate * 4); u16(4); u16(16);
    o.write("data", 4); u32(data);
    for (float s : lr) {
        int v = int(std::lround(s * 32767.0f));
        u16(uint16_t(int16_t(std::max(-32767, std::min(32767, v)))));
    }
}

const char* glyph(int s)
{
    switch (s) {
    case DBLDRM_RX_OK: return "O";
    case DBLDRM_RX_CRC_ERROR: return "x";
    case DBLDRM_RX_DATA_ERROR: return "~";
    default: return ".";
    }
}

const char* mode_name(int m)
{
    static const char* names[] = {"A", "B", "C", "D", "E"};
    return m >= 0 && m < 5 ? names[m] : "?";
}

double occupancy_khz(int so)
{
    static const double k[] = {4.5, 5, 9, 10, 18, 20};
    return so >= 0 && so < 6 ? k[so] : 0;
}

const char* codec_name(int c)
{
    switch (c) {
    case 0: return "AAC";
    case 1: return "Opus";
    case 3: return "xHE-AAC";
    default: return "?";
    }
}

} // namespace

int main(int argc, char** argv)
{
    const char* path = nullptr;
    double start = 0, dur = 1e12, shift = 0, report = 30;
    std::string out;
    dbldrm_config cfg;
    dbldrm_config_default(&cfg);
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s needs a value\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--start") start = std::atof(next());
        else if (a == "--dur") dur = std::atof(next());
        else if (a == "--shift") shift = std::atof(next());
        else if (a == "--rate") cfg.sample_rate = std::atoi(next());
        else if (a == "--mlc") cfg.mlc_iterations = std::atoi(next());
        else if (a == "--acq-with") cfg.acq_with_frames = std::atoi(next());
        else if (a == "--acq-without") cfg.acq_without_symbols = std::atoi(next());
        else if (a == "--report") report = std::atof(next());
        else if (a == "--out") out = next();
        else if (a == "-h" || a == "--help") path = nullptr, argc = 0;
        else path = argv[i];
    }
    if (path == nullptr) {
        std::fprintf(stderr,
                     "usage: dbldrm-file IN.wav [--start S] [--dur S] [--shift HZ] [--rate 24000|48000]\n"
                     "       [--mlc N] [--acq-with N] [--acq-without N] [--report S] [--out AUDIO.wav]\n");
        return 2;
    }
    Wav w;
    if (!open_wav(path, w)) {
        std::fprintf(stderr, "%s: not a 2-channel 16-bit or float WAV\n", path);
        return 1;
    }
    const uint64_t first = std::min<uint64_t>(uint64_t(start * w.rate), w.frames);
    const uint64_t total = std::min<uint64_t>(uint64_t(dur * w.rate), w.frames - first);
    w.f.seekg(std::streamoff(w.data_start + first * w.channels * (w.bits / 8)));
    std::printf("%s: %u Hz, %.1f s from %.1f s; %s\n", path, w.rate, double(total) / w.rate, start,
                dbldrm_version());

    dbldrm* h = dbldrm_new(&cfg);
    if (h == nullptr) {
        std::fprintf(stderr, "cannot start the decoder: %s\n", dbldrm_last_error());
        return 1;
    }
    const double rate = cfg.sample_rate;
    Resampler rs(w.rate, rate);
    const bool resample = std::fabs(double(w.rate) - rate) > 0.5;
    std::vector<std::complex<float>> in, res;
    std::vector<float> iq, audio, chunk(8192 * 2);
    const double dphi = -2 * M_PI * shift / w.rate;
    double phi = 0;
    uint64_t done = 0, fed = 0;
    double next_report = report;
    dbldrm_status st, last;
    std::memset(&last, 0, sizeof(last));
    auto drain = [&]() {
        size_t n;
        while ((n = dbldrm_pull_audio(h, chunk.data(), 8192)) > 0)
            if (!out.empty())
                audio.insert(audio.end(), chunk.begin(), chunk.begin() + long(n * 2));
    };
    auto print = [&](double t) {
        dbldrm_get_status(h, &st);
        std::printf("t=%7.1fs FAC %4lld/%4lld SDC %3lld/%3lld AUD %5lld/%5lld  snr=%5.1f %s mode=%s",
                    start + t, (long long)(st.fac_ok - last.fac_ok),
                    (long long)(st.fac_frames - last.fac_frames), (long long)(st.sdc_ok - last.sdc_ok),
                    (long long)(st.sdc_frames - last.sdc_frames),
                    (long long)(st.audio_ok - last.audio_ok),
                    (long long)(st.audio_frames - last.audio_frames), st.snr_db,
                    st.has_signal ? "lock" : "----", mode_name(st.robustness_mode));
        if (st.label[0])
            std::printf(" '%s' %s", st.label, codec_name(st.audio_codec));
        std::printf("\n");
        last = st;
    };
    const auto t0 = std::chrono::steady_clock::now();
    while (done < total) {
        const size_t n = read_frames(w, in, size_t(std::min<uint64_t>(4096, total - done)));
        if (n == 0)
            break;
        done += n;
        for (auto& z : in) {
            z *= std::complex<float>(float(std::cos(phi)), float(std::sin(phi)));
            phi = std::fmod(phi + dphi, 2 * M_PI);
        }
        res.clear();
        if (resample)
            rs.push(in, res);
        else
            res = in;
        iq.clear();
        for (auto& z : res) {
            iq.push_back(z.real());
            iq.push_back(z.imag());
        }
        fed += res.size();
        dbldrm_push(h, iq.data(), res.size());
        // Flow control: keep about half a second queued.
        while (dbldrm_pending(h) > size_t(rate / 2)) {
            drain();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        drain();
        if (double(fed) / rate >= next_report) {
            next_report += report;
            print(double(fed) / rate);
        }
    }
    while (dbldrm_pending(h) > size_t(rate / 10))
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    drain();
    dbldrm_get_status(h, &st);
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("TOTAL FAC %lld/%lld SDC %lld/%lld AUD %lld/%lld (%.1f%%)  [%.1f s, %.1fx real time]\n",
                (long long)st.fac_ok, (long long)st.fac_frames, (long long)st.sdc_ok,
                (long long)st.sdc_frames, (long long)st.audio_ok, (long long)st.audio_frames,
                st.audio_frames ? 100.0 * double(st.audio_ok) / double(st.audio_frames) : 0.0, wall,
                double(fed) / rate / wall);
    if (st.robustness_mode >= 0)
        std::printf("signal: mode %s, %.1f kHz, %s interleaving, SDC %d-QAM, MSC %d-QAM, "
                    "delay %.2f ms, Doppler %.2f Hz\n",
                    mode_name(st.robustness_mode), occupancy_khz(st.spectrum_occupancy),
                    st.interleaver_long ? "long" : "short", st.sdc_qam, st.msc_qam, st.delay_ms,
                    st.doppler_hz);
    if (st.label[0])
        std::printf("service: '%s' %s %.2f kbps%s [%s/%s]\n", st.label, codec_name(st.audio_codec),
                    st.bitrate_kbps, st.audio_codec_supported ? "" : " (no decoder for this codec)",
                    st.country_code, st.language_code);
    if (st.text_message[0])
        std::printf("text: %s\n", st.text_message);
    std::printf("codecs: %s\n", dbldrm_codecs(h));
    if (st.failed)
        std::printf("decoder failed: %s\n", dbldrm_error(h));
    dbldrm_free(h);
    if (!out.empty()) {
        write_wav(out, audio, uint32_t(cfg.audio_rate));
        std::printf("wrote %.1f s of audio to %s\n", double(audio.size() / 2) / cfg.audio_rate,
                    out.c_str());
    }
    (void)glyph;
    return 0;
}
