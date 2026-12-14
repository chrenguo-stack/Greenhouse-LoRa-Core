#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace greenhouse_lora::radio {

enum class Mode : std::uint8_t {
    normal_0 = 0, // M1=0, M0=0: continuous RX/TX (mains control/mixed nodes & gateways)
    wor_1 = 1,    // M1=0, M0=1: WOR (disallowed in Q-V1.2 v1)
    config_2 = 2, // M1=1, M0=0: register access @ 9600 8N1
    sleep_3 = 3,  // M1=1, M0=1: deep sleep (~3 uA, battery monitoring idle)
};

enum class EwmResult : std::uint8_t {
    ok = 0,
    invalid_argument,
    unsupported_mode,
    wrong_mode,
    length,
    aux_timeout,
    io_error,
    io_timeout,
    protocol_error,
};

enum class UartBaud : std::uint8_t {
    b1200 = 0,
    b2400 = 1,
    b4800 = 2,
    b9600 = 3,
    b19200 = 4,
    b38400 = 5,
    b57600 = 6,
    b115200 = 7,
};

enum class AirRate : std::uint8_t {
    r300 = 0,
    r1200 = 1,
    r2400 = 2,
    r4800 = 3,
    r9600 = 4,
    r19200 = 5,
    r38400 = 6,
    r62500 = 7,
};

enum class SubPacket : std::uint8_t {
    b240 = 0,
    b128 = 1,
    b64 = 2,
    b32 = 3,
};

enum class TxPower : std::uint8_t {
    dbm22 = 0,
    dbm17 = 1,
    dbm13 = 2,
    dbm10 = 3,
};

struct EwmConfig {
    std::uint16_t address = 0x0000;
    std::uint8_t net_id = 0x00;
    UartBaud baud = UartBaud::b38400;
    AirRate air_rate = AirRate::r2400;
    SubPacket sub_packet = SubPacket::b240;
    TxPower power = TxPower::dbm10;
    std::uint8_t channel = 23; // 410.125 + channel MHz (0..83, default 433.125 MHz)
    bool fixed_transmission = true;
    bool enable_rssi_byte = false;
    bool enable_lbt = true;
};

bool operator==(const EwmConfig& a, const EwmConfig& b) noexcept;
bool operator!=(const EwmConfig& a, const EwmConfig& b) noexcept;

[[nodiscard]] std::uint32_t baud_value(UartBaud baud) noexcept;
[[nodiscard]] std::size_t sub_packet_limit(SubPacket sp) noexcept;
[[nodiscard]] std::optional<std::array<std::uint8_t, 7>> encode_config(const EwmConfig& cfg) noexcept;
[[nodiscard]] std::optional<EwmConfig> decode_config(const std::array<std::uint8_t, 7>& regs) noexcept;

struct EwmTiming {
    std::uint32_t aux_timeout_ms = 1000;
    std::uint32_t settle_ms = 2; // EWM22M / E22 datasheet requires >= 2 ms after AUX rising edge.
    std::uint32_t io_timeout_ms = 200;
};

struct EwmStats {
    std::uint32_t mode_switches = 0;
    std::uint32_t persistent_writes = 0;
    std::uint32_t temp_writes = 0;
    std::uint32_t tx_frames = 0;
    std::uint32_t aux_timeouts = 0;
    std::uint32_t errors = 0;
};

// Hardware abstraction implemented by ESP32-C6 board adapter or Linux mock port.
class EwmPort {
public:
    virtual ~EwmPort() = default;
    virtual void set_mode_pins(bool m0, bool m1) = 0;
    virtual bool read_aux() = 0;
    virtual std::uint64_t now_ms() = 0;
    virtual void sleep_ms(std::uint32_t ms) = 0;
    virtual bool set_baud(std::uint32_t baud) = 0;
    virtual std::size_t write(const std::uint8_t* data, std::size_t len) = 0;
    virtual std::size_t read(std::uint8_t* out, std::size_t max_len, std::uint32_t timeout_ms) = 0;
    virtual void flush_rx() = 0;
};

// Portable C++17 driver for EWM22M-400T22S (E22-compatible) UART LoRa modules.
// Note: AUX HIGH indicates local UART/RF buffer completion only, never remote peer ACK.
class Ewm22mDriver final {
public:
    explicit Ewm22mDriver(EwmPort& port, EwmTiming timing = {}) noexcept;

    [[nodiscard]] EwmResult begin(Mode initial_mode);
    [[nodiscard]] EwmResult set_mode(Mode mode);
    [[nodiscard]] Mode mode() const noexcept { return mode_; }

    [[nodiscard]] EwmResult read_product_info(std::array<std::uint8_t, 7>& out);
    [[nodiscard]] EwmResult read_config(EwmConfig& out);
    [[nodiscard]] EwmResult apply_config(const EwmConfig& cfg, bool persist);

    [[nodiscard]] EwmResult send_fixed(std::uint16_t target_addr, std::uint8_t channel,
                                       const std::uint8_t* payload, std::size_t len);
    [[nodiscard]] std::size_t read_bytes(std::uint8_t* out, std::size_t max_len,
                                         std::uint32_t timeout_ms);

    [[nodiscard]] const EwmStats& stats() const noexcept { return stats_; }

private:
    EwmResult wait_aux_high();
    EwmResult read_registers(std::uint8_t start, std::uint8_t len, std::uint8_t* out);
    EwmResult write_registers(std::uint8_t opcode, std::uint8_t start,
                              const std::uint8_t* data, std::uint8_t len);
    EwmResult fail(EwmResult err) noexcept;

    EwmPort& port_;
    EwmTiming timing_;
    Mode mode_ = Mode::sleep_3;
    bool initialized_ = false;
    std::uint32_t normal_baud_ = 9600;
    std::size_t max_payload_ = 240;
    EwmStats stats_{};
};

} // namespace greenhouse_lora::radio
