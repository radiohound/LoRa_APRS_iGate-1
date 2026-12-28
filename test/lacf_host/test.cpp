// Host test of lib/LacfFrame's link layer:  sh test/lacf_host/run.sh <path to the dev.2 vectors_hb3_v2.txt>
#include "lacf_link.h"
#include <cstdio>
#include <string>
#include <vector>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static std::vector<uint8_t> bytes(const std::string& h) { std::vector<uint8_t> v; for (size_t i = 0; i + 1 < h.size(); i += 2) v.push_back((uint8_t)strtoul(h.substr(i, 2).c_str(), nullptr, 16)); return v; }

int main(int argc, char** argv) {
    if (argc > 1) {                                        // "<frame hex or -> <packet hex>" lines
        FILE* f = fopen(argv[1], "r"); CHECK(f != nullptr); static char line[3000]; int same = 0, total = 0;
        while (f && fgets(line, sizeof line, f)) {
            char a[1200], b[1200]; if (line[0] == '#' || sscanf(line, "%1199s %1199s", a, b) != 2 || a[0] == '-') continue;
            const auto frame = bytes(a), want = bytes(b); std::string text;
            total++;
            if (LACF::decode(frame.data(), frame.size(), text) && text == std::string(want.begin(), want.end())) same++;
        }
        printf("%d of %d reference vectors decoded\n", same, total); CHECK(total > 0 && same == total);
    }
    LACF::Station st; st.role = 2;
    std::vector<uint8_t> first, second, again;
    const std::string mine = "N0CALL-7>APLRG1,WIDE1-1:!4903.50N/07201.75W-Test";
    CHECK(LACF::encodeOwn(mine, st, 1000, first));
    LACF::sent(1000);
    CHECK(LACF::encodeOwn(mine, st, 2000, second));
    CHECK(first.size() == second.size() + 4);              // capability bytes only the first time
    CHECK(LACF::encodeOwn(mine, st, 1000 + 3600000, again) && again.size() == first.size());
    std::string text, announced;
    CHECK(LACF::decode(first.data(), first.size(), text, &announced) && text == mine);
    CHECK(announced.find("digipeater") == 0);

    // digipeater: the repeat of a LACF frame is a LACF frame with a signal report and time to hop
    std::vector<uint8_t> out;
    const std::string repeat = "N0CALL-7>APLRG1,N0CALL-1*:!4903.50N/07201.75W-Test";
    LACF::received(second.data(), second.size(), mine, -90, 5, 100, 5000);
    LACF::repeatQueued(repeat);
    CHECK(LACF::relay(repeat, "N0CALL-1", out) == LACF::READY);
    const std::vector<uint8_t> before = out;
    LACF::finishRelay(out, 8000, 1500, 12, 125000);
    CHECK(out.size() == second.size() + 4 + 5 || out.size() > second.size());
    CHECK(out != before);                                  // time to hop written
    CHECK(LACF::decode(out.data(), out.size(), text) && text == repeat);
    CHECK(LACF::relay(repeat, "N0CALL-1", out) == LACF::NOT_LACF);      // once only

    // a text packet's repeat stays text
    LACF::receivedOther();
    LACF::repeatQueued(repeat);
    CHECK(LACF::relay(repeat, "N0CALL-1", out) == LACF::NOT_LACF);

    // a repeat that changes more than the path is refused, not sent as text
    LACF::received(second.data(), second.size(), mine, -90, 5, 100, 5000);
    LACF::repeatQueued("N0CALL-7>APLRG1,N0CALL-1*:changed");
    CHECK(LACF::relay("N0CALL-7>APLRG1,N0CALL-1*:changed", "N0CALL-1", out) == LACF::ABSTAIN);

    if (!fails) printf("lacf_link: all ok\n");
    return fails ? 1 : 0;
}
