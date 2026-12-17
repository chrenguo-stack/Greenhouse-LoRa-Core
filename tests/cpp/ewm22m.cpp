// M5-03 host contract and fault-injection tests for Ewm22mDriver.
#include <greenhouse_lora/ewm22m.hpp>
#include <cstdint>
#include <cstring>
#include <deque>
#include <stdexcept>
#include <string>
#include <vector>

using namespace greenhouse_lora::radio;

namespace {
void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

struct MockPort final : EwmPort {
    bool m0 = true, m1 = true;
    std::uint32_t baud = 9600;
    std::uint64_t clock_ms = 0;
    std::uint64_t aux_busy_until_ms = 0;
    bool aux_stuck_low = false;
    bool uart_fail_write = false;
    unsigned mode_pin_writes = 0;
    unsigned baud_changes = 0;
    std::vector<std::uint8_t> tx_log;
    std::deque<std::uint8_t> rx_queue;
    std::vector<std::pair<bool, bool>> mode_history;

    // Optional automatic responder for Mode 2 C0/C1/C2 register commands.
    bool auto_respond = false;
    bool corrupt_echo = false;
    bool truncate_echo = false;
    std::uint8_t regs[9]{0x00, 0x00, 0x00, 0x62, 0x00, 0x17, 0x00, 0x00, 0x00};
    std::uint8_t pid[7]{0x22, 0x00, 0x11, 0x01, 0x02, 0x03, 0x04};

    void set_mode_pins(bool new_m0, bool new_m1) override {
        m0 = new_m0;
        m1 = new_m1;
        ++mode_pin_writes;
        mode_history.push_back({m1, m0});
        // Model brief hardware transition busy pulse (5 ms) unless stuck low.
        if (!aux_stuck_low && aux_busy_until_ms < clock_ms + 5) aux_busy_until_ms = clock_ms + 5;
    }

    bool read_aux() override {
        if (aux_stuck_low) return false;
        return clock_ms >= aux_busy_until_ms;
    }

    std::uint64_t now_ms() override { return clock_ms; }

    void sleep_ms(std::uint32_t ms) override { clock_ms += ms; }

    bool set_baud(std::uint32_t new_baud) override {
        if (baud != new_baud) {
            baud = new_baud;
            ++baud_changes;
        }
        return true;
    }

    std::size_t write(const std::uint8_t* data, std::size_t len) override {
        if (uart_fail_write) return 0;
        tx_log.insert(tx_log.end(), data, data + len);
        if (!aux_stuck_low) aux_busy_until_ms = clock_ms + 10;
        if (auto_respond && m1 && !m0 && baud == 9600 && len >= 3) {
            const std::uint8_t cmd = data[0];
            const std::uint8_t addr = data[1];
            const std::uint8_t count = data[2];
            if ((cmd == 0xC0 || cmd == 0xC2) && len == 3u + count && addr + count <= 9) {
                for (std::uint8_t i = 0; i < count; ++i) regs[addr + i] = data[3 + i];
                rx_queue.push_back(corrupt_echo ? 0xFF : 0xC1);
                rx_queue.push_back(addr);
                rx_queue.push_back(count);
                for (std::uint8_t i = 0; i < count; ++i) rx_queue.push_back(regs[addr + i]);
                if (truncate_echo && !rx_queue.empty()) rx_queue.pop_back();
            } else if (cmd == 0xC1 && len == 3) {
                rx_queue.push_back(corrupt_echo ? 0xFE : 0xC1);
                rx_queue.push_back(addr);
                rx_queue.push_back(count);
                if (addr == 0x80 && count == 7) {
                    for (std::uint8_t b : pid) rx_queue.push_back(b);
                } else if (addr + count <= 9) {
                    for (std::uint8_t i = 0; i < count; ++i) rx_queue.push_back(regs[addr + i]);
                }
                if (truncate_echo && !rx_queue.empty()) rx_queue.pop_back();
            }
        }
        return len;
    }

    std::size_t read(std::uint8_t* out, std::size_t max_len, std::uint32_t timeout_ms) override {
        std::size_t got = 0;
        while (got < max_len && !rx_queue.empty()) {
            out[got++] = rx_queue.front();
            rx_queue.pop_front();
        }
        if (got < max_len) clock_ms += timeout_ms;
        return got;
    }

    void flush_rx() override { rx_queue.clear(); }
};

void test_register_encoding() {
    // Verify datasheet reference vector: 9600 8N1 + 1.2 kbps = 0x61.
    EwmConfig ref{};
    ref.address = 0x1234;
    ref.net_id = 0x00;
    ref.baud = UartBaud::b9600;
    ref.air_rate = AirRate::r1200;
    ref.sub_packet = SubPacket::b240;
    ref.power = TxPower::dbm22;
    ref.channel = 0x17; // 433.125 MHz
    ref.fixed_transmission = false;
    ref.enable_rssi_byte = false;
    ref.enable_lbt = false;
    auto bytes = encode_config(ref);
    check(bytes.has_value(), "encode ref");
    check((*bytes)[0] == 0x12 && (*bytes)[1] == 0x34 && (*bytes)[2] == 0x00, "addr/netid");
    check((*bytes)[3] == 0x61, "REG0 9600 8N1 1.2k must be 0x61");
    check((*bytes)[4] == 0x00, "REG1 240B 22dBm");
    check((*bytes)[5] == 0x17, "REG2 433.125MHz");
    check((*bytes)[6] == 0x00, "REG3 transparent");

    // Verify Q-V1.2 bench vector: 38400 8N1 + 2.4 kbps = 0xA2, 240B, 10 dBm, ch 60 (470.125 MHz), fixed + RSSI + LBT.
    EwmConfig qv12{};
    qv12.address = 0x0102;
    qv12.net_id = 0x05;
    qv12.baud = UartBaud::b38400;
    qv12.air_rate = AirRate::r2400;
    qv12.sub_packet = SubPacket::b240;
    qv12.power = TxPower::dbm10;
    qv12.channel = 60;
    qv12.fixed_transmission = true;
    qv12.enable_rssi_byte = true;
    qv12.enable_lbt = true;
    auto qbytes = encode_config(qv12);
    check(qbytes.has_value(), "encode qv12");
    check((*qbytes)[3] == 0xA2, "REG0 38400 8N1 2.4k must be 0xA2");
    check((*qbytes)[4] == 0x03, "REG1 240B 10dBm");
    check((*qbytes)[5] == 60, "REG2 ch60");
    check((*qbytes)[6] == 0xD0, "REG3 RSSI(0x80)|Fixed(0x40)|LBT(0x10), repeater(0x20)=0");
    check(((*qbytes)[6] & 0x20u) == 0, "repeater bit must remain 0");

    auto decoded = decode_config(*qbytes);
    check(decoded.has_value() && *decoded == qv12, "decode roundtrip");

    // Reject out-of-range channel (> 83 -> > 493.125 MHz).
    EwmConfig bad_ch = qv12;
    bad_ch.channel = 84;
    check(!encode_config(bad_ch).has_value(), "channel > 83 must be rejected");
}

void test_boot_modes_and_config() {
    MockPort port;
    port.auto_respond = true;
    port.aux_busy_until_ms = 50; // Simulate 50 ms power-on self-check.

    EwmTiming timing{};
    timing.aux_timeout_ms = 500;
    timing.settle_ms = 2;
    Ewm22mDriver drv(port, timing);

    // Boot into safe sleep (Mode 3) after AUX self-check settles.
    check(drv.begin(Mode::sleep_3) == EwmResult::ok, "begin sleep_3");
    check(port.m1 && port.m0, "M1=1 M0=1 for sleep_3");
    check(port.clock_ms >= 52, "waited for AUX self-check + 2ms settle");

    // Q-V1.2 explicitly disallows WOR Mode 1 in v1.
    check(drv.set_mode(Mode::wor_1) == EwmResult::unsupported_mode, "WOR must be disallowed");

    // Sending in Mode 3 must fail cleanly without touching UART.
    const std::uint8_t msg[] = {0xAA, 0xBB, 0xCC};
    check(drv.send_fixed(0x0001, 23, msg, sizeof(msg)) == EwmResult::wrong_mode, "no TX in sleep");
    check(port.tx_log.empty(), "no UART write on rejected TX");

    // Enter Mode 2 -> forces 9600 baud, read PID and registers, write temporary config (C2), verify readback.
    check(drv.set_mode(Mode::config_2) == EwmResult::ok, "enter config_2");
    check(port.m1 && !port.m0 && port.baud == 9600, "Mode 2 pins and 9600 baud");

    std::array<std::uint8_t, 7> pid{};
    check(drv.read_product_info(pid) == EwmResult::ok, "read PID");
    check(pid[0] == 0x22 && pid[2] == 0x11, "PID values");

    EwmConfig cfg{};
    cfg.address = 0x000A;
    cfg.net_id = 0x07;
    cfg.baud = UartBaud::b38400;
    cfg.air_rate = AirRate::r2400;
    cfg.sub_packet = SubPacket::b240;
    cfg.power = TxPower::dbm10;
    cfg.channel = 23;
    cfg.fixed_transmission = true;
    cfg.enable_rssi_byte = false;
    cfg.enable_lbt = true;
    port.regs[7] = 0xAB; // Simulate pre-configured non-zero CRYPT_H/CRYPT_L
    port.regs[8] = 0xCD;
    check(drv.apply_config(cfg, false) == EwmResult::ok, "temporary C2 apply");
    check(port.regs[7] == 0x00 && port.regs[8] == 0x00, "CRYPT_H/L must be cleared to 0x0000");
    check(drv.stats().persistent_writes == 0 && drv.stats().temp_writes == 1, "temp write count");

    EwmConfig readback{};
    check(drv.read_config(readback) == EwmResult::ok && readback == cfg, "readback matches");

    // Switch to Mode 0 -> switches UART to configured 38400 baud and sends fixed-point frame.
    port.tx_log.clear();
    check(drv.set_mode(Mode::normal_0) == EwmResult::ok, "enter normal_0");
    check(!port.m1 && !port.m0 && port.baud == 38400, "Mode 0 pins and 38400 baud");

    check(drv.send_fixed(0x0102, 23, msg, sizeof(msg)) == EwmResult::ok, "send_fixed ok");
    check(port.tx_log.size() == 6, "3-byte header + 3-byte payload");
    check(port.tx_log[0] == 0x01 && port.tx_log[1] == 0x02 && port.tx_log[2] == 23, "fixed header");
    check(port.tx_log[3] == 0xAA && port.tx_log[4] == 0xBB && port.tx_log[5] == 0xCC, "payload");
    check(drv.stats().tx_frames == 1, "tx_frames count");

    // Reject empty or oversized (> 240 B) payload or invalid channel (> 83).
    std::vector<std::uint8_t> big(241, 0x55);
    check(drv.send_fixed(0x0102, 23, nullptr, 0) == EwmResult::invalid_argument, "empty reject");
    check(drv.send_fixed(0x0102, 23, big.data(), big.size()) == EwmResult::length, ">240B reject");
    check(drv.send_fixed(0x0102, 84, msg, sizeof(msg)) == EwmResult::invalid_argument, "bad ch reject");
}

void test_fault_injection() {
    // 1. Stuck-AUX low must fail within bounded timeout, never hang.
    {
        MockPort port;
        port.aux_stuck_low = true;
        Ewm22mDriver drv(port, EwmTiming{100, 2, 100});
        check(drv.begin(Mode::normal_0) == EwmResult::aux_timeout, "stuck AUX on boot");
        check(port.clock_ms >= 100 && port.clock_ms < 250, "bounded timeout");
        check(drv.stats().aux_timeouts == 1, "aux timeout counter");
    }

    // 2. Corrupt echo and truncated echo in Mode 2 must be rejected cleanly.
    {
        MockPort port;
        port.auto_respond = true;
        Ewm22mDriver drv(port);
        check(drv.begin(Mode::config_2) == EwmResult::ok, "boot config_2");
        EwmConfig cfg{};
        port.corrupt_echo = true;
        check(drv.read_config(cfg) == EwmResult::protocol_error, "corrupt C1 header rejected");
        port.corrupt_echo = false;
        port.truncate_echo = true;
        check(drv.read_config(cfg) == EwmResult::io_timeout, "truncated C1 response rejected");
    }

    // 3. UART write failure during send_fixed must report io_error.
    {
        MockPort port;
        Ewm22mDriver drv(port);
        check(drv.begin(Mode::normal_0) == EwmResult::ok, "boot normal_0");
        port.uart_fail_write = true;
        const std::uint8_t p[] = {1, 2};
        check(drv.send_fixed(1, 23, p, sizeof(p)) == EwmResult::io_error, "write failure");
    }
}
} // namespace

int main() {
    test_register_encoding();
    test_boot_modes_and_config();
    test_fault_injection();
}
