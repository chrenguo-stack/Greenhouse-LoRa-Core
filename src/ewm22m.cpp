#include "greenhouse_lora/ewm22m.hpp"

namespace greenhouse_lora::radio {
namespace {
constexpr std::uint8_t max_channel = 83; // 410.125 + 83 = 493.125 MHz
constexpr std::uint8_t cmd_write_persist = 0xC0;
constexpr std::uint8_t cmd_read = 0xC1;
constexpr std::uint8_t cmd_write_temp = 0xC2;
constexpr std::uint8_t reg_pid_start = 0x80;
constexpr std::uint32_t config_baud = 9600;
} // namespace

bool operator==(const EwmConfig& a, const EwmConfig& b) noexcept {
    return a.address == b.address && a.net_id == b.net_id && a.baud == b.baud &&
           a.air_rate == b.air_rate && a.sub_packet == b.sub_packet && a.power == b.power &&
           a.channel == b.channel && a.fixed_transmission == b.fixed_transmission &&
           a.enable_rssi_byte == b.enable_rssi_byte && a.enable_lbt == b.enable_lbt;
}

bool operator!=(const EwmConfig& a, const EwmConfig& b) noexcept { return !(a == b); }

std::uint32_t baud_value(UartBaud baud) noexcept {
    switch (baud) {
        case UartBaud::b1200: return 1200;
        case UartBaud::b2400: return 2400;
        case UartBaud::b4800: return 4800;
        case UartBaud::b9600: return 9600;
        case UartBaud::b19200: return 19200;
        case UartBaud::b38400: return 38400;
        case UartBaud::b57600: return 57600;
        case UartBaud::b115200: return 115200;
    }
    return 9600;
}

std::size_t sub_packet_limit(SubPacket sp) noexcept {
    switch (sp) {
        case SubPacket::b240: return 240;
        case SubPacket::b128: return 128;
        case SubPacket::b64: return 64;
        case SubPacket::b32: return 32;
    }
    return 240;
}

std::optional<std::array<std::uint8_t, 7>> encode_config(const EwmConfig& cfg) noexcept {
    if (cfg.channel > max_channel) return {};
    const auto baud_bits = static_cast<std::uint8_t>(cfg.baud);
    const auto air_bits = static_cast<std::uint8_t>(cfg.air_rate);
    const auto sub_bits = static_cast<std::uint8_t>(cfg.sub_packet);
    const auto pwr_bits = static_cast<std::uint8_t>(cfg.power);
    if (baud_bits > 7 || air_bits > 7 || sub_bits > 3 || pwr_bits > 3) return {};

    std::array<std::uint8_t, 7> regs{};
    regs[0] = static_cast<std::uint8_t>((cfg.address >> 8u) & 0xFFu); // ADDH
    regs[1] = static_cast<std::uint8_t>(cfg.address & 0xFFu);         // ADDL
    regs[2] = cfg.net_id;                                             // NETID
    regs[3] = static_cast<std::uint8_t>((baud_bits << 5u) | air_bits); // REG0 (8N1 parity = 00)
    regs[4] = static_cast<std::uint8_t>((sub_bits << 6u) | pwr_bits);  // REG1
    regs[5] = cfg.channel;                                            // REG2
    // REG3: bit7=RSSI byte, bit6=Fixed TX, bit5=Repeater (forced 0 in v1), bit4=LBT, bit3..0=0
    regs[6] = static_cast<std::uint8_t>(
        (cfg.enable_rssi_byte ? 0x80u : 0x00u) |
        (cfg.fixed_transmission ? 0x40u : 0x00u) |
        (cfg.enable_lbt ? 0x10u : 0x00u));
    return regs;
}

std::optional<EwmConfig> decode_config(const std::array<std::uint8_t, 7>& regs) noexcept {
    if (regs[5] > max_channel) return {};
    EwmConfig cfg{};
    cfg.address = static_cast<std::uint16_t>((std::uint16_t(regs[0]) << 8u) | regs[1]);
    cfg.net_id = regs[2];
    cfg.baud = static_cast<UartBaud>((regs[3] >> 5u) & 0x07u);
    cfg.air_rate = static_cast<AirRate>(regs[3] & 0x07u);
    cfg.sub_packet = static_cast<SubPacket>((regs[4] >> 6u) & 0x03u);
    cfg.power = static_cast<TxPower>(regs[4] & 0x03u);
    cfg.channel = regs[5];
    cfg.enable_rssi_byte = (regs[6] & 0x80u) != 0;
    cfg.fixed_transmission = (regs[6] & 0x40u) != 0;
    cfg.enable_lbt = (regs[6] & 0x10u) != 0;
    return cfg;
}

Ewm22mDriver::Ewm22mDriver(EwmPort& port, EwmTiming timing) noexcept
    : port_(port), timing_(timing) {
    if (timing_.settle_ms < 2) timing_.settle_ms = 2;
    if (timing_.aux_timeout_ms == 0) timing_.aux_timeout_ms = 1;
}

EwmResult Ewm22mDriver::fail(EwmResult err) noexcept {
    ++stats_.errors;
    return err;
}

EwmResult Ewm22mDriver::wait_aux_high() {
    const std::uint64_t start = port_.now_ms();
    while (!port_.read_aux()) {
        if (port_.now_ms() - start >= timing_.aux_timeout_ms) {
            ++stats_.aux_timeouts;
            return fail(EwmResult::aux_timeout);
        }
        port_.sleep_ms(1);
    }
    port_.sleep_ms(timing_.settle_ms);
    return EwmResult::ok;
}

EwmResult Ewm22mDriver::begin(Mode initial_mode) {
    if (initial_mode == Mode::wor_1) return fail(EwmResult::unsupported_mode);
    // Drive deterministic M0/M1 immediately before waiting for power-on AUX self-check.
    const bool m0 = (static_cast<std::uint8_t>(initial_mode) & 0x01u) != 0;
    const bool m1 = (static_cast<std::uint8_t>(initial_mode) & 0x02u) != 0;
    port_.set_mode_pins(m0, m1);
    const std::uint32_t target_baud = initial_mode == Mode::config_2 ? config_baud : normal_baud_;
    if (!port_.set_baud(target_baud)) return fail(EwmResult::io_error);
    if (auto res = wait_aux_high(); res != EwmResult::ok) return res;
    port_.flush_rx();
    mode_ = initial_mode;
    initialized_ = true;
    ++stats_.mode_switches;
    return EwmResult::ok;
}

EwmResult Ewm22mDriver::set_mode(Mode mode) {
    if (!initialized_) return fail(EwmResult::wrong_mode);
    if (mode == Mode::wor_1) return fail(EwmResult::unsupported_mode);
    if (auto res = wait_aux_high(); res != EwmResult::ok) return res;

    const bool m0 = (static_cast<std::uint8_t>(mode) & 0x01u) != 0;
    const bool m1 = (static_cast<std::uint8_t>(mode) & 0x02u) != 0;
    port_.set_mode_pins(m0, m1);

    const std::uint32_t target_baud = mode == Mode::config_2 ? config_baud : normal_baud_;
    if (!port_.set_baud(target_baud)) return fail(EwmResult::io_error);
    if (auto res = wait_aux_high(); res != EwmResult::ok) return res;

    if (mode == Mode::config_2) port_.flush_rx();
    mode_ = mode;
    ++stats_.mode_switches;
    return EwmResult::ok;
}

EwmResult Ewm22mDriver::read_registers(std::uint8_t start, std::uint8_t len, std::uint8_t* out) {
    if (!initialized_ || mode_ != Mode::config_2) return fail(EwmResult::wrong_mode);
    if (!out || len == 0 || len > 9) return fail(EwmResult::invalid_argument);
    if (auto res = wait_aux_high(); res != EwmResult::ok) return res;

    port_.flush_rx();
    const std::uint8_t req[3]{cmd_read, start, len};
    if (port_.write(req, sizeof(req)) != sizeof(req)) return fail(EwmResult::io_error);

    std::uint8_t resp[12]{};
    const std::size_t expected = 3u + len;
    const std::size_t got = port_.read(resp, expected, timing_.io_timeout_ms);
    if (got != expected) return fail(EwmResult::io_timeout);
    if (resp[0] != cmd_read || resp[1] != start || resp[2] != len)
        return fail(EwmResult::protocol_error);

    for (std::uint8_t i = 0; i < len; ++i) out[i] = resp[3u + i];
    return EwmResult::ok;
}

EwmResult Ewm22mDriver::write_registers(std::uint8_t opcode, std::uint8_t start,
                                        const std::uint8_t* data, std::uint8_t len) {
    if (!initialized_ || mode_ != Mode::config_2) return fail(EwmResult::wrong_mode);
    if (!data || len == 0 || len > 9 || (opcode != cmd_write_persist && opcode != cmd_write_temp))
        return fail(EwmResult::invalid_argument);
    if (auto res = wait_aux_high(); res != EwmResult::ok) return res;

    port_.flush_rx();
    std::uint8_t req[12]{opcode, start, len};
    for (std::uint8_t i = 0; i < len; ++i) req[3u + i] = data[i];
    const std::size_t total = 3u + len;
    if (port_.write(req, total) != total) return fail(EwmResult::io_error);

    std::uint8_t resp[12]{};
    const std::size_t got = port_.read(resp, total, timing_.io_timeout_ms);
    if (got != total) return fail(EwmResult::io_timeout);
    if (resp[0] != cmd_read || resp[1] != start || resp[2] != len)
        return fail(EwmResult::protocol_error);
    for (std::uint8_t i = 0; i < len; ++i) {
        if (resp[3u + i] != data[i]) return fail(EwmResult::protocol_error);
    }
    return EwmResult::ok;
}

EwmResult Ewm22mDriver::read_product_info(std::array<std::uint8_t, 7>& out) {
    return read_registers(reg_pid_start, static_cast<std::uint8_t>(out.size()), out.data());
}

EwmResult Ewm22mDriver::read_config(EwmConfig& out) {
    std::array<std::uint8_t, 7> regs{};
    if (auto res = read_registers(0x00, 7, regs.data()); res != EwmResult::ok) return res;
    auto decoded = decode_config(regs);
    if (!decoded) return fail(EwmResult::protocol_error);
    out = *decoded;
    normal_baud_ = baud_value(out.baud);
    max_payload_ = sub_packet_limit(out.sub_packet);
    return EwmResult::ok;
}

EwmResult Ewm22mDriver::apply_config(const EwmConfig& cfg, bool persist) {
    auto regs = encode_config(cfg);
    if (!regs) return fail(EwmResult::invalid_argument);
    const std::uint8_t opcode = persist ? cmd_write_persist : cmd_write_temp;
    if (auto res = write_registers(opcode, 0x00, regs->data(), 7); res != EwmResult::ok) return res;
    // Explicitly clear write-only CRYPT_H/CRYPT_L (0x07..0x08) so pre-configured
    // and factory-fresh modules always share identical RF framing (M5-04 finding).
    const std::uint8_t zero_crypt[2]{0x00, 0x00};
    if (auto res = write_registers(opcode, 0x07, zero_crypt, 2); res != EwmResult::ok) return res;
    normal_baud_ = baud_value(cfg.baud);
    max_payload_ = sub_packet_limit(cfg.sub_packet);
    if (persist) ++stats_.persistent_writes;
    else ++stats_.temp_writes;
    return EwmResult::ok;
}

EwmResult Ewm22mDriver::send_fixed(std::uint16_t target_addr, std::uint8_t channel,
                                   const std::uint8_t* payload, std::size_t len) {
    if (!initialized_ || mode_ != Mode::normal_0) return fail(EwmResult::wrong_mode);
    if (!payload || len == 0 || channel > max_channel) return fail(EwmResult::invalid_argument);
    if (len > max_payload_) return fail(EwmResult::length);
    if (auto res = wait_aux_high(); res != EwmResult::ok) return res;

    std::uint8_t frame[3 + 240]{};
    frame[0] = static_cast<std::uint8_t>((target_addr >> 8u) & 0xFFu);
    frame[1] = static_cast<std::uint8_t>(target_addr & 0xFFu);
    frame[2] = channel;
    for (std::size_t i = 0; i < len; ++i) frame[3u + i] = payload[i];

    const std::size_t total = 3u + len;
    if (port_.write(frame, total) != total) return fail(EwmResult::io_error);
    if (auto res = wait_aux_high(); res != EwmResult::ok) return res;
    ++stats_.tx_frames;
    return EwmResult::ok;
}

std::size_t Ewm22mDriver::read_bytes(std::uint8_t* out, std::size_t max_len,
                                     std::uint32_t timeout_ms) {
    if (!initialized_ || mode_ != Mode::normal_0 || !out || max_len == 0) return 0;
    return port_.read(out, max_len, timeout_ms);
}

} // namespace greenhouse_lora::radio
