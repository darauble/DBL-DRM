// Tests of the C API that need no recording: life cycle, threading, noise.
#include "dbldrm.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>

static int failures = 0;
#define CHECK(c)                                                                 \
    do {                                                                         \
        if (!(c)) {                                                              \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            failures++;                                                          \
        }                                                                        \
    } while (0)

static void feed_noise(dbldrm* h, int rate, double seconds, unsigned seed)
{
    std::mt19937 rng(seed);
    std::normal_distribution<float> n(0.0f, 0.01f);
    std::vector<float> iq(4800 * 2);
    for (double t = 0; t < seconds; t += 0.1) {
        const size_t frames = size_t(rate / 10);
        iq.resize(frames * 2);
        for (auto& v : iq)
            v = n(rng);
        dbldrm_push(h, iq.data(), frames);
        while (dbldrm_pending(h) > size_t(rate / 2))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void test_defaults_and_version()
{
    CHECK(dbldrm_api_version() == DBLDRM_API_VERSION);
    CHECK(dbldrm_config_size() == sizeof(dbldrm_config));
    CHECK(dbldrm_status_size() == sizeof(dbldrm_status));
    CHECK(std::strstr(dbldrm_version(), "DBL-DRM") != nullptr);
    dbldrm_config c;
    dbldrm_config_default(&c);
    CHECK(c.sample_rate == 24000);
    CHECK(c.audio_rate == 48000);
    CHECK(c.acq_with_frames == 50);
}

static void test_a_bad_rate_is_refused_with_a_reason()
{
    dbldrm_config c;
    dbldrm_config_default(&c);
    c.sample_rate = 44100;
    CHECK(dbldrm_new(&c) == nullptr);
    CHECK(std::strstr(dbldrm_last_error(), "sample_rate") != nullptr);
}

static void test_noise_finds_nothing_and_fails_nothing(int rate)
{
    dbldrm_config c;
    dbldrm_config_default(&c);
    c.sample_rate = rate;
    dbldrm* h = dbldrm_new(&c);
    CHECK(h != nullptr);
    if (!h)
        return;
    feed_noise(h, rate, 3.0, 1);
    dbldrm_restart(h);
    dbldrm_select_service(h, 1);
    dbldrm_select_service(h, 99);  // ignored
    feed_noise(h, rate, 1.0, 2);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    dbldrm_status st;
    dbldrm_get_status(h, &st);
    CHECK(st.failed == 0);
    CHECK(st.has_signal == 0);
    CHECK(st.audio_ok == 0);
    CHECK(st.label[0] == '\0');
    float pts[64];
    int32_t qam = 0;
    CHECK(dbldrm_constellation(h, DBLDRM_CHANNEL_MSC, pts, 32, &qam) >= 0);
    std::vector<float> lr(4096);
    dbldrm_pull_audio(h, lr.data(), 2048);
    CHECK(std::string(dbldrm_error(h)).empty());
    dbldrm_free(h);
}

static void test_a_decoder_waiting_for_input_can_be_freed()
{
    dbldrm* h = dbldrm_new(nullptr);
    CHECK(h != nullptr);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    dbldrm_free(h);  // must not hang
}

static void test_two_decoders_run_side_by_side()
{
    dbldrm* a = dbldrm_new(nullptr);
    dbldrm* b = dbldrm_new(nullptr);
    CHECK(a && b);
    std::thread ta([&] { feed_noise(a, 24000, 2.0, 3); });
    std::thread tb([&] { feed_noise(b, 24000, 2.0, 4); });
    ta.join();
    tb.join();
    dbldrm_free(a);
    dbldrm_free(b);
}

int main()
{
    test_defaults_and_version();
    test_a_bad_rate_is_refused_with_a_reason();
    test_noise_finds_nothing_and_fails_nothing(24000);
    test_noise_finds_nothing_and_fails_nothing(48000);
    test_a_decoder_waiting_for_input_can_be_freed();
    test_two_decoders_run_side_by_side();
    dbldrm_free(nullptr);
    if (failures == 0)
        std::printf("api tests passed\n");
    return failures == 0 ? 0 : 1;
}
