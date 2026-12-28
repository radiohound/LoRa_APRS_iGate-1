// LACF 3.0.0-dev.2 for a LoRa APRS firmware that works with TNC2 text: a received 3C FF 03 frame becomes text, the station's own
// packets can be sent as LACF, and a digipeater's repeat of a LACF frame is sent as LACF. No Arduino types, so it can be tested on a PC.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace LACF {

    // What this station announces about itself (spec 12, capability bytes).
    struct Station {
        int role = 1;                 // 0 transmit only, 1 listens, 2 digipeater, 5 iGate and digipeater
        int sf = 12;                  // receive spreading factor, 5 to 12
        long bwHz = 125000;
        int cr = 5;                   // the 5 of 4/5
        int dBm = 20;                 // configured transmit power
        long rxHz = 433775000;
    };

    bool isFrame(const uint8_t* data, size_t size);

    // A 3C FF 03 frame to "SRC>DST,PATH:INFO". False: the receiver rules drop it (*why, if given, says why).
    // announced, if given, gets a description of the sender's capability bytes, or is left empty.
    bool decode(const uint8_t* data, size_t size, std::string& tnc2, std::string* announced = nullptr, const char** why = nullptr);

    // This station's own packet as a LACF frame. The capability bytes go with it at start-up and then once an hour.
    // False: it cannot be sent as LACF, send it as text. Call sent() after a successful transmission of the frame.
    bool encodeOwn(const std::string& tnc2, const Station& station, uint32_t nowMs, std::vector<uint8_t>& out);
    void sent(uint32_t nowMs);

    // The digipeater. After every reception call one of received() (a LACF frame and the text it decoded to) or receivedOther().
    void received(const uint8_t* frame, size_t size, const std::string& tnc2, float rssi, float snr, int freqErrorHz, uint32_t nowMs);
    void receivedOther();
    // The digipeater queued newTnc2 as its repeat of the packet just received.
    void repeatQueued(const std::string& newTnc2);
    // At transmission time. NOT_LACF: send newTnc2 as text, as before. READY: out is the frame to send, after finishRelay() has put the
    // time to hop in. ABSTAIN: it was received as LACF and cannot be relayed as LACF; a relay keeps the format, so send nothing.
    enum Relay { NOT_LACF, READY, ABSTAIN };
    Relay relay(const std::string& newTnc2, const std::string& ownCall, std::vector<uint8_t>& out);
    void finishRelay(std::vector<uint8_t>& out, uint32_t nowMs, uint32_t airtimeMs, int sf, long bwHz);

}
