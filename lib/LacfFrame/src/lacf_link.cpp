#include "lacf_link.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

extern "C" {
#include "hb3.h"
}
#include "tocall_dev2.h"

#if defined(ARDUINO_ARCH_ESP32)
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#define LACF_WORKER 1
#endif

namespace LACF {

    namespace {

        // The codec keeps about 10 KB of working buffers on the stack, more than the Arduino loop task has: on the board each call
        // runs in a task of its own with a 16 KB stack, one call at a time.
        typedef void (*Fn)(void*);

        void useList() {
            static bool listed = false;
            if (!listed) listed = hb3_set_list(DEV2_DESTINATIONS, DEV2_COUNT) == DEV2_COUNT;
        }

#ifdef LACF_WORKER
        SemaphoreHandle_t lockM = nullptr, startS = nullptr, doneS = nullptr;
        TaskHandle_t worker = nullptr;
        Fn job = nullptr;
        void* jobArg = nullptr;

        void workerTask(void*) {
            for (;;) {
                xSemaphoreTake(startS, portMAX_DELAY);
                job(jobArg);
                xSemaphoreGive(doneS);
            }
        }

        bool run(Fn fn, void* arg) {
            if (lockM == nullptr) {
                startS = xSemaphoreCreateBinary();
                doneS = xSemaphoreCreateBinary();
                if (!startS || !doneS) return false;
                lockM = xSemaphoreCreateMutex();
                if (!lockM) return false;
            }
            xSemaphoreTake(lockM, portMAX_DELAY);
            if (worker == nullptr && xTaskCreate(workerTask, "lacf", 16384, nullptr, 1, &worker) != pdPASS) {
                worker = nullptr;
                xSemaphoreGive(lockM);
                return false;
            }
            job = fn; jobArg = arg;
            xSemaphoreGive(startS);
            xSemaphoreTake(doneS, portMAX_DELAY);
            xSemaphoreGive(lockM);
            return true;
        }
#else
        bool run(Fn fn, void* arg) { fn(arg); return true; }
#endif
        template <class F> bool onWorker(F f) {
            return run([](void* p) { useList(); (*static_cast<F*>(p))(); }, &f);
        }

        // RXT tuple values 0 to 89. The scales are F4MLV's (moricef/LoRa_APRS_iGate, branch rxt).
        uint8_t idx(float v) { int i = (int)lroundf(v); return (uint8_t)(i < 0 ? 0 : i > 89 ? 89 : i); }
        uint8_t rxtRssi(float dBm) { return idx(dBm + 130.0f); }
        uint8_t rxtSnr(float dB) { return idx(((dB < -24.0f ? -24.0f : dB > 20.0f ? 20.0f : dB) + 24.0f) / 0.5f); }
        uint8_t rxtFo(int hz) {
            float n = (hz < -2500 ? -2500 : hz > 2500 ? 2500 : hz) / 2500.0f;
            return idx((n >= 0 ? 1.0f : -1.0f) * sqrtf(fabsf(n)) * 45.0f + 45.0f);
        }
        uint8_t rxtTth(uint32_t ms, int sf, long bwHz) {
            const float unit = (float)(1UL << sf) / ((float)bwHz / 1000.0f) * 10.0f;     // ten symbol times
            return idx(logf((float)ms / unit + 1.0f) / logf(1.08f));
        }

        struct Heard {
            std::vector<uint8_t> frame;
            float rssi = 0, snr = 0;
            int fo = 0;
            uint32_t doneMs = 0;
        };
        struct Queued { std::string text; Heard heard; };
        constexpr size_t QUEUE = 4;
        Heard last;                       // empty frame: the last reception was not LACF
        std::vector<Queued> queued;
        Queued current;                   // the relay being sent
        int currentTuple = -1;

        bool capSent = false, capPending = false;
        uint32_t capAt = 0;
        constexpr uint32_t CAP_EVERY_MS = 3600UL * 1000UL;

        void forget(const std::string& text) {
            for (size_t i = 0; i < queued.size();) {
                if (queued[i].text == text) queued.erase(queued.begin() + i);
                else i++;
            }
        }

        std::string describe(const uint8_t cap[4]) {
            int f[7];
            hb3_cap_parse(cap, f);
            static const char* const bw[4] = {"62.5", "125", "250", "500"};
            const char* role = f[0] == 0 ? "transmit only" : f[0] == 1 ? "listens" : f[0] == 2 ? "digipeater" : f[0] == 5 ? "iGate and digipeater" : "role ?";
            char power[12] = "?";
            if (f[5] != HB3_POWER_UNKNOWN) snprintf(power, sizeof power, "%d", f[5]);
            char b[120];
            snprintf(b, sizeof b, "%s, model %d, SF%d BW%s CR4/%d, %s dBm, frequency id %d", role, f[1], f[2] + 5, bw[f[3] & 3], f[4] + 5, power, f[6]);
            return b;
        }

        bool capBytes(const Station& s, uint8_t out[4]) {
            const int bwc = s.bwHz < 90000 ? 0 : s.bwHz < 180000 ? 1 : s.bwHz < 370000 ? 2 : 3;
            auto near = [&](long hz) { return s.rxHz > hz - 2000 && s.rxHz < hz + 2000; };
            const int freq = near(433775000) ? 1 : near(439912500) ? 2 : near(434855000) ? 3 : 0;
            const int f[7] = {s.role, 0, s.sf < 5 ? 0 : s.sf > 12 ? 7 : s.sf - 5, bwc, s.cr < 5 || s.cr > 8 ? 0 : s.cr - 5,
                              s.dBm < -63 || s.dBm > 63 ? HB3_POWER_UNKNOWN : s.dBm, freq};
            return hb3_cap_pack(f, out) != 0;
        }

    }

    bool isFrame(const uint8_t* data, size_t size) {
        return size >= 5 && data[0] == 0x3C && data[1] == 0xFF && data[2] == 0x03;
    }

    bool decode(const uint8_t* data, size_t size, std::string& tnc2, std::string* announced, const char** why) {
        std::vector<char> text(700);
        hb3_info_t info = {};
        int n = 0;
        const bool ran = onWorker([&] { n = hb3_decode(data, size, text.data(), text.size(), &info); });
        if (!ran || n <= 0) {
            if (why) *why = ran ? hb3_reason(n) : "no memory for the codec";
            return false;
        }
        tnc2.assign(text.data(), (size_t)n);
        if (announced) {
            announced->clear();
            if (info.has_cap) *announced = describe(info.cap);
        }
        return true;
    }

    bool encodeOwn(const std::string& tnc2, const Station& station, uint32_t nowMs, std::vector<uint8_t>& out) {
        const bool due = !capSent || nowMs - capAt >= CAP_EVERY_MS;
        uint8_t frame[256];
        size_t n = 0;
        capPending = false;
        onWorker([&] {
            uint8_t cap[4];
            if (due && capBytes(station, cap)) {
                n = hb3_encode_cap(tnc2.data(), tnc2.size(), nullptr, cap, frame, 255, nullptr);
                capPending = n != 0;
            }
            if (n == 0) n = hb3_encode(tnc2.data(), tnc2.size(), nullptr, frame, 255, nullptr);
        });
        if (n == 0 || n > 255) return false;
        out.assign(frame, frame + n);
        return true;
    }

    void sent(uint32_t nowMs) {
        if (capPending) { capSent = true; capAt = nowMs; capPending = false; }
    }

    void received(const uint8_t* frame, size_t size, const std::string& tnc2, float rssi, float snr, int freqErrorHz, uint32_t nowMs) {
        (void)tnc2;
        last.frame.assign(frame, frame + size);
        last.rssi = rssi; last.snr = snr; last.fo = freqErrorHz; last.doneMs = nowMs;
    }

    void receivedOther() { last.frame.clear(); }

    void repeatQueued(const std::string& newTnc2) {
        forget(newTnc2);                              // a text packet must not inherit an earlier LACF frame
        if (last.frame.empty()) return;
        if (queued.size() >= QUEUE) queued.erase(queued.begin());
        queued.push_back({newTnc2, last});
    }

    Relay relay(const std::string& newTnc2, const std::string& ownCall, std::vector<uint8_t>& out) {
        currentTuple = -1;
        size_t at = 0;
        while (at < queued.size() && queued[at].text != newTnc2) at++;
        if (at == queued.size()) return NOT_LACF;
        current = queued[at];
        queued.erase(queued.begin() + at);
        const Heard& h = current.heard;
        const uint8_t tuple[4] = {rxtRssi(h.rssi), rxtSnr(h.snr), rxtFo(h.fo), 0};
        uint8_t frame[256];
        size_t n = 0;
        onWorker([&] { n = hb3_relay_to(h.frame.data(), h.frame.size(), newTnc2.data(), newTnc2.size(), ownCall.c_str(), tuple, frame, 255); });
        if (n == 0 || n > 255) return ABSTAIN;
        out.assign(frame, frame + n);
        // the tuple is left out of a frame that would be too long with it; if it is there it is the last one, just before the mask byte
        const std::string mine = ownCall + "*";
        const size_t gt = newTnc2.find('>'), colon = newTnc2.find(':');
        int element = -1, i = 0;
        for (size_t p = newTnc2.find(',', gt); p != std::string::npos && p < colon; p = newTnc2.find(',', p + 1), i++) {
            const size_t end = newTnc2.find_first_of(",:", p + 1);
            if (newTnc2.compare(p + 1, end - p - 1, mine) == 0) { element = i; break; }
        }
        if (element >= 0 && element <= 6 && (out[3] & 0x08) && (out[n - 1] & (1u << element))) currentTuple = (int)n - 5;
        return READY;
    }

    void finishRelay(std::vector<uint8_t>& out, uint32_t nowMs, uint32_t airtimeMs, int sf, long bwHz) {
        if (currentTuple < 0 || (size_t)currentTuple + 4 > out.size()) return;
        out[currentTuple + 3] = rxtTth(nowMs - current.heard.doneMs + airtimeMs, sf, bwHz);
    }

}
