// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: BSD 3-Clause Clear License

// C ABI wrapper around QC::DiagLogger and QC::DeviceDiscovery.
//
// All exported functions are thin, exception-safe entry points: C++ exceptions
// never cross the C boundary, they are converted to QlcStatus codes and the
// message is stored for retrieval through qlc_last_error().

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "exports/qlc_diag_logger.h"

#include "exports/device_discovery.h"
#include "exports/diag_logger.h"

#include <KL/kLogger.h>

namespace {

// Defaults applied when the caller leaves a config field at zero.
constexpr uint32_t DEFAULT_BAUD_RATE = 115200;
constexpr uint32_t DEFAULT_COMMAND_TIMEOUT_MS = 2000;
constexpr int32_t DEFAULT_RECOVERY_TIMEOUT_SECONDS = 120;
constexpr uint8_t DEFAULT_QDSS_PROCESSOR_MASK = 0x3F;
constexpr uint8_t DEFAULT_ADPL_VERSION = 7;

// Time conversion factors for the duration_* config fields.
constexpr int32_t SECONDS_PER_MINUTE = 60;
constexpr int32_t SECONDS_PER_HOUR = 3600;

// Initial device scan wait used when the monitor is started implicitly.
constexpr uint32_t DEFAULT_MONITOR_WAIT_MS = 5000;

// Logger lifecycle timeouts.
constexpr std::chrono::seconds LOGGER_READY_TIMEOUT{30};
constexpr std::chrono::seconds DIAG_VALIDATE_TIMEOUT{5};
constexpr std::chrono::seconds LOGGER_CLOSE_TIMEOUT{5};

// Last error message, shared by all entry points (guarded by g_error_mutex).
std::mutex g_error_mutex;
std::string g_last_error;

QC::DeviceDiscovery g_discovery;

// Single active logger and its per-session state (guarded by g_logger_mutex).
std::mutex g_logger_mutex;
std::unique_ptr<QC::DiagLogger> g_logger;
std::string g_device_description;
std::string g_qdss_port_name;
std::string g_adpl_port_name;

// Information about the current logging session, reported in QlcDiagStats.
struct SessionInfo {
    uint64_t session_id = 0;
    std::string log_output_path;
    std::string data_output_path;
} g_session;

// Store the message returned by qlc_last_error().
void set_error(const std::string& error) {
    std::lock_guard<std::mutex> lock(g_error_mutex);
    g_last_error = error;
}

// One-time library setup. Only the shared library build redirects the
// internal logger output to stderr.
void initialize_library() {
#ifdef QLC_DLL_EXPORTS
    static std::once_flag configured;
    std::call_once(configured, [] {
        auto& logger = KL::Logger::get_instance();
        logger.setOptions(logger.getOptions() | KL::LogOption::ConsoleToStderr);
    });
#endif
}



// Return the current process id, used as the session id.
uint64_t current_process_id() {
#ifdef _WIN32
    return static_cast<uint64_t>(_getpid());
#else
    return static_cast<uint64_t>(getpid());
#endif
}

// Drop the active logger and all per-session state.
// Caller must hold g_logger_mutex.
void reset_logger_state() {
    g_logger.reset();
    g_device_description.clear();
    g_session = {};
}

// Find the device owning the DIAG port `port_name` and return its description.
// Also auto-detects the QDSS/ADPL ports of the same composite device and
// stores them in g_qdss_port_name / g_adpl_port_name when requested.
// Returns an empty string if no device matches.
std::string resolve_device_by_port(const std::string& port_name, bool enable_qdss,
                                   bool enable_adpl) {
    const auto devices = g_discovery.get_device_list();

    for (const auto& device : devices) {
        // Look for the device that has the matching DIAG port.
        bool diag_matched = false;
        for (const auto& protocol : device.protocols) {
            if (protocol.description.find(port_name) != std::string::npos ||
                protocol.alternate_description.find(port_name) != std::string::npos) {
                diag_matched = true;
                break;
            }
        }

        if (!diag_matched) {
            continue;
        }

        // Found the device - resolve QDSS and ADPL ports from the same device.
        g_qdss_port_name.clear();
        g_adpl_port_name.clear();

        for (const auto& protocol : device.protocols) {
            if (enable_qdss && g_qdss_port_name.empty() &&
                protocol.protocol_type == QC::ProtocolType::PROT_QDSS) {
                g_qdss_port_name = protocol.description;
            } else if (enable_adpl && g_adpl_port_name.empty() &&
                       protocol.protocol_type == QC::ProtocolType::PROT_ADPL) {
                g_adpl_port_name = protocol.description;
            }
        }

        return device.description;
    }

    return "";
}

// Copy `value` into a caller-provided buffer as a NUL-terminated string.
// `required` (optional) receives the size needed including the terminator.
// Returns BUFFER_TOO_SMALL if the value was truncated.
QlcStatus copy_text(const std::string& value, char* buffer, size_t capacity, size_t* required) {
    const size_t needed = value.size() + 1;
    if (required != nullptr) {
        *required = needed;
    }

    // Size query: an empty value needs no buffer.
    if (buffer == nullptr || capacity == 0) {
        return needed == 1 ? QLC_STATUS_OK : QLC_STATUS_BUFFER_TOO_SMALL;
    }

    const size_t count = (std::min)(value.size(), capacity - 1);
    std::memcpy(buffer, value.data(), count);
    buffer[count] = '\0';
    return count == value.size() ? QLC_STATUS_OK : QLC_STATUS_BUFFER_TOO_SMALL;
}

// Copy one string field of a record. Returns `current` unless this field was
// truncated, so a BUFFER_TOO_SMALL result is sticky across a series of fields.
QlcStatus copy_field(const std::string& value, char* buffer, size_t capacity, QlcStatus current) {
    const QlcStatus status = copy_text(value, buffer, capacity, nullptr);
    return status == QLC_STATUS_OK ? current : QLC_STATUS_BUFFER_TOO_SMALL;
}

// Convert the C API config into the internal logger config.
QC::DiagLoggerConfig make_config(const QlcDiagLoggerConfig& source) {
    QC::DiagLoggerConfig result;
    if (source.cfg_path) {
        result.cfg_path = source.cfg_path;
    }
    if (source.port_name) {
        result.port_name = source.port_name;
    }
    if (source.qdss_port_name) {
        result.qdss_port_name = source.qdss_port_name;
    }
    if (source.adpl_port_name) {
        result.adpl_port_name = source.adpl_port_name;
    }
    if (source.output_path) {
        result.output_path = source.output_path;
    }
    result.baud_rate = source.baud_rate;
    result.duration_seconds = source.duration_seconds;
    result.command_timeout_ms = source.command_timeout_ms;
    result.verbose = source.verbose != 0;
    result.hdlc_only = source.hdlc_only != 0;
    result.enable_recovery = source.enable_recovery != 0;
    result.recovery_timeout_seconds = source.recovery_timeout_seconds;
    result.enable_qdss = source.enable_qdss != 0;
    result.enable_adpl = source.enable_adpl != 0;
    result.qdss_processor_mask = source.qdss_processor_mask;
    result.adpl_version = source.adpl_version;
    return result;
}

// Fill a caller-provided QlcDeviceInfo. The string buffers and capacities in
// `target` are supplied by the caller.
QlcStatus copy_device(const QC::DeviceInfo& source, QlcDeviceInfo& target) {
    QlcStatus status = QLC_STATUS_OK;
    target.device_handle = source.device_handle;
    status = copy_field(source.description, target.description, target.description_capacity,
                        status);
    status = copy_field(source.serial_number, target.serial_number,
                        target.serial_number_capacity, status);
    status = copy_field(source.adb_serial_number, target.adb_serial_number,
                        target.adb_serial_number_capacity, status);
    status = copy_field(source.location, target.location, target.location_capacity, status);
    status = copy_field(source.vid, target.vid, target.vid_capacity, status);
    status = copy_field(source.pid, target.pid, target.pid_capacity, status);
    status = copy_field(source.edl_chip_id, target.edl_chip_id, target.edl_chip_id_capacity,
                        status);
    status = copy_field(source.device_physical_location, target.device_physical_location,
                        target.device_physical_location_capacity, status);
    status = copy_field(source.soc_info.chip_name, target.soc_chip_name,
                        target.soc_chip_name_capacity, status);
    status = copy_field(source.soc_info.version, target.soc_version,
                        target.soc_version_capacity, status);
    return status;
}

// Fill a caller-provided QlcProtocolInfo.
QlcStatus copy_protocol(const QC::ProtocolInfo& source, QlcProtocolInfo& target) {
    QlcStatus status = QLC_STATUS_OK;
    target.protocol_handle = source.protocol_handle;
    target.device_handle = source.device_handle;
    target.protocol_type = static_cast<int32_t>(source.protocol_type);
    target.connection_type = static_cast<int32_t>(source.connection_type);
    target.connection_status = static_cast<int32_t>(source.connection_status);
    target.share_status = static_cast<int32_t>(source.share_status);
    target.protocol_state = static_cast<int32_t>(source.protocol_state);
    target.local_port = source.local_port;
    target.remote_port = source.remote_port;
    status = copy_field(source.description, target.description, target.description_capacity,
                        status);
    status = copy_field(source.alternate_description, target.alternate_description,
                        target.alternate_description_capacity, status);

    // com_port, parent_device, parent_location, adb_serial_number,
    // msm_serial_number, vid, pid, edl_chip_id, soc_version, and flags moved
    // to QC::DeviceInfo upstream (they were device-level facts duplicated
    // onto every protocol). None of these are read by any caller of this C
    // ABI today, so they are left at their zero-initialized defaults here
    // rather than threading the parent DeviceInfo through for values nothing
    // consumes.
    status = copy_field(std::string(), target.com_port, target.com_port_capacity, status);
    status = copy_field(std::string(), target.parent_device, target.parent_device_capacity,
                        status);
    status = copy_field(std::string(), target.parent_location, target.parent_location_capacity,
                        status);
    status = copy_field(std::string(), target.adb_serial_number,
                        target.adb_serial_number_capacity, status);
    status = copy_field(std::string(), target.msm_serial_number,
                        target.msm_serial_number_capacity, status);
    status = copy_field(std::string(), target.vid, target.vid_capacity, status);
    status = copy_field(std::string(), target.pid, target.pid_capacity, status);
    status = copy_field(std::string(), target.edl_chip_id, target.edl_chip_id_capacity, status);
    status = copy_field(std::string(), target.soc_version, target.soc_version_capacity, status);
    target.flags = 0;
    return status;
}

// Copy a vector of records into a caller-provided array using `copier`.
// `written` receives the number of records filled, `required` the total number
// available. Returns BUFFER_TOO_SMALL if records or any string field were
// truncated.
template <typename Source, typename Target, typename Copier>
QlcStatus copy_records(const std::vector<Source>& source, Target* records, size_t capacity,
                       size_t* written, size_t* required, Copier copier) {
    if (written) {
        *written = (std::min)(source.size(), capacity);
    }
    if (required) {
        *required = source.size();
    }

    // Size query only.
    if (capacity == 0 && records == nullptr) {
        return QLC_STATUS_OK;
    }
    if (!source.empty() && records == nullptr && capacity != 0) {
        return QLC_STATUS_INVALID_ARGUMENT;
    }

    QlcStatus status = QLC_STATUS_OK;
    const size_t count = (std::min)(source.size(), capacity);
    for (size_t index = 0; index < count; ++index) {
        if (copier(source[index], records[index]) != QLC_STATUS_OK) {
            status = QLC_STATUS_BUFFER_TOO_SMALL;
        }
    }

    if (capacity < source.size()) {
        return QLC_STATUS_BUFFER_TOO_SMALL;
    }
    return status;
}

// Run `fn` against the active logger, translating exceptions to status codes.
// Returns DEVICE_NOT_FOUND if no logger exists.
template <typename Fn>
QlcStatus logger_call(Fn&& fn) {
    if (!g_logger) {
        return QLC_STATUS_DEVICE_NOT_FOUND;
    }
    try {
        return fn(*g_logger);
    } catch (const std::exception& error) {
        set_error(error.what());
        return QLC_STATUS_INTERNAL_ERROR;
    } catch (...) {
        set_error("Unknown C++ exception");
        return QLC_STATUS_INTERNAL_ERROR;
    }
}

// Reset `config` to zero and apply library defaults.
void config_init(QlcDiagLoggerConfig* config) {
    if (!config) {
        return;
    }
    std::memset(config, 0, sizeof(*config));
    config->baud_rate = DEFAULT_BAUD_RATE;
    config->command_timeout_ms = DEFAULT_COMMAND_TIMEOUT_MS;
    config->enable_recovery = 1;
    config->recovery_timeout_seconds = DEFAULT_RECOVERY_TIMEOUT_SECONDS;
    config->qdss_processor_mask = DEFAULT_QDSS_PROCESSOR_MASK;
    config->adpl_version = DEFAULT_ADPL_VERSION;
}

}  // namespace

// Return the C ABI version of this library.
QLC_C_API uint32_t qlc_version(void) {
    initialize_library();
    return QLC_C_ABI_VERSION;
}

// Copy the last error message into `buffer`; see copy_text() for sizing rules.
QLC_C_API QlcStatus qlc_last_error(char* buffer, size_t capacity, size_t* required_size) {
    initialize_library();
    std::lock_guard<std::mutex> lock(g_error_mutex);
    return copy_text(g_last_error, buffer, capacity, required_size);
}

// Start the device monitor and wait up to `wait_ms` for the initial scan.
QlcStatus qlc_start_monitor(uint32_t wait_ms) {
    initialize_library();
    try {
        g_discovery.start_monitor(wait_ms);
        return QLC_STATUS_OK;
    } catch (const std::exception& error) {
        set_error(error.what());
        return QLC_STATUS_INTERNAL_ERROR;
    } catch (...) {
        set_error("Unknown C++ exception");
        return QLC_STATUS_INTERNAL_ERROR;
    }
}

// Stop the device monitor. Safe to call when it is not running.
QlcStatus qlc_stop_monitor(void) {
    initialize_library();
    try {
        g_discovery.stop_monitor();
        return QLC_STATUS_OK;
    } catch (const std::exception& error) {
        set_error(error.what());
        return QLC_STATUS_INTERNAL_ERROR;
    } catch (...) {
        set_error("Unknown C++ exception");
        return QLC_STATUS_INTERNAL_ERROR;
    }
}

// Start logging on the device that owns config->port_name.
// Zero-valued optional config fields are replaced with library defaults.
QLC_C_API QlcStatus qlc_start_logging(const QlcDiagLoggerConfig* config) {
    initialize_library();
    qlc_start_monitor(DEFAULT_MONITOR_WAIT_MS);

    if (!config) {
        set_error("config must not be null");
        return QLC_STATUS_INVALID_ARGUMENT;
    }
    if (!config->port_name) {
        set_error("port_name must be specified");
        return QLC_STATUS_INVALID_ARGUMENT;
    }

    // Start from the defaults, then restore the user-provided values.
    QlcDiagLoggerConfig initialized_config = *config;
    config_init(&initialized_config);
    initialized_config.cfg_path = config->cfg_path;
    initialized_config.port_name = config->port_name;
    initialized_config.qdss_port_name = config->qdss_port_name;
    initialized_config.adpl_port_name = config->adpl_port_name;
    initialized_config.output_path = config->output_path;
    if (config->baud_rate != 0) {
        initialized_config.baud_rate = config->baud_rate;
    }

    // Convert duration to seconds (most granular unit takes precedence).
    if (config->duration_seconds != 0) {
        initialized_config.duration_seconds = config->duration_seconds;
    } else if (config->duration_minutes != 0) {
        initialized_config.duration_seconds = config->duration_minutes * SECONDS_PER_MINUTE;
    } else if (config->duration_hours != 0) {
        initialized_config.duration_seconds = config->duration_hours * SECONDS_PER_HOUR;
    }

    if (config->command_timeout_ms != 0) {
        initialized_config.command_timeout_ms = config->command_timeout_ms;
    }
    initialized_config.verbose = config->verbose;
    initialized_config.hdlc_only = config->hdlc_only;
    initialized_config.enable_recovery = config->enable_recovery;
    if (config->recovery_timeout_seconds != 0) {
        initialized_config.recovery_timeout_seconds = config->recovery_timeout_seconds;
    }
    initialized_config.enable_qdss = config->enable_qdss;
    initialized_config.enable_adpl = config->enable_adpl;
    if (config->qdss_processor_mask != 0) {
        initialized_config.qdss_processor_mask = config->qdss_processor_mask;
    }
    if (config->adpl_version != 0) {
        initialized_config.adpl_version = config->adpl_version;
    }

    std::lock_guard<std::mutex> lock(g_logger_mutex);

    // Reject a second session while running; clean up a stale stopped logger.
    if (g_logger) {
        if (g_logger->is_running()) {
            set_error("Logger already running. Call qlc_stop_logging() first.");
            return QLC_STATUS_ALREADY_EXISTS;
        }
        reset_logger_state();
    }

    try {
        // Resolve the device and auto-detect QDSS/ADPL ports from the same
        // composite device.
        const std::string device_desc = resolve_device_by_port(
            initialized_config.port_name,
            initialized_config.enable_qdss != 0,
            initialized_config.enable_adpl != 0);
        if (device_desc.empty()) {
            set_error("Device not found for port: " + std::string(initialized_config.port_name));
            return QLC_STATUS_DEVICE_NOT_FOUND;
        }
        g_device_description = device_desc;

        // QDSS/ADPL were requested, so the device must expose them.
        if (initialized_config.enable_qdss && g_qdss_port_name.empty()) {
            set_error("No QDSS protocol found on device: " + g_device_description +
                      ". Use qlc_get_devices() to verify QDSS is available.");
            return QLC_STATUS_DEVICE_NOT_FOUND;
        }
        if (initialized_config.enable_adpl && g_adpl_port_name.empty()) {
            set_error("No ADPL protocol found on device: " + g_device_description +
                      ". Use qlc_get_devices() to verify ADPL is available.");
            return QLC_STATUS_DEVICE_NOT_FOUND;
        }

        // Use the resolved port names for QDSS/ADPL.
        if (initialized_config.enable_qdss) {
            initialized_config.qdss_port_name = g_qdss_port_name.c_str();
        }
        if (initialized_config.enable_adpl) {
            initialized_config.adpl_port_name = g_adpl_port_name.c_str();
        }

        g_logger = std::make_unique<QC::DiagLogger>(make_config(initialized_config));

        // Open the transport and wait for the protocol to become ready.
        g_logger->request_open();
        if (!g_logger->wait_ready(LOGGER_READY_TIMEOUT)) {
            const std::string message =
                "Timed out waiting for diag protocol to be ready for device " +
                g_device_description;
            g_logger->request_close();
            g_logger->wait_closed(LOGGER_CLOSE_TIMEOUT);
            reset_logger_state();
            set_error(message);
            return QLC_STATUS_TIMEOUT;
        }

        // Confirm the Diag protocol is actually usable.
        try {
            g_logger->validate_diag_ready(DIAG_VALIDATE_TIMEOUT);
        } catch (const std::exception& error) {
            g_logger->request_close();
            g_logger->wait_closed(LOGGER_CLOSE_TIMEOUT);
            reset_logger_state();
            set_error("Protocol validation failed: " + std::string(error.what()));
            return QLC_STATUS_NOT_READY;
        }

        if (!g_logger->start()) {
            g_logger->request_close();
            g_logger->wait_closed(LOGGER_CLOSE_TIMEOUT);
            reset_logger_state();
            set_error("Failed to start logging");
            return QLC_STATUS_NOT_READY;
        }

        // Capture session information.
        g_session.session_id = current_process_id();
        g_session.log_output_path = g_logger->diag_output_path();

        // Prefer the QDSS data path if available, otherwise ADPL.
        g_session.data_output_path = g_logger->qdss_output_path();
        if (g_session.data_output_path.empty()) {
            g_session.data_output_path = g_logger->adpl_output_path();
        }

        return QLC_STATUS_OK;

    } catch (const std::exception& error) {
        reset_logger_state();
        set_error(error.what());
        return QLC_STATUS_INTERNAL_ERROR;
    } catch (...) {
        reset_logger_state();
        set_error("Unknown C++ exception");
        return QLC_STATUS_INTERNAL_ERROR;
    }
}

// Stop logging, optionally returning final statistics, and stop the monitor.
// The logger and session state are released even if an error occurs.
QLC_C_API QlcStatus qlc_stop_logging(QlcDiagStats* session_stats) {
    initialize_library();

    std::lock_guard<std::mutex> lock(g_logger_mutex);

    if (!g_logger) {
        set_error("No logger currently running. Please call qlc_start_logging() first.");
        return QLC_STATUS_DEVICE_NOT_FOUND;
    }

    try {
        g_logger->stop();

        // Retrieve final stats if requested. Truncated path strings are
        // tolerated here; they are not reported as an error.
        if (session_stats) {
            const QC::DiagStats source = g_logger->stats();
            session_stats->rx_packets = source.rx_packets;
            session_stats->rx_bytes = source.rx_bytes;
            session_stats->tx_packets = source.tx_packets;
            session_stats->tx_bytes = source.tx_bytes;
            session_stats->frame_errors = source.frame_errors;

            session_stats->session_summary.session_id = g_session.session_id;
            copy_field(g_session.log_output_path,
                       session_stats->session_summary.log_output_path,
                       session_stats->session_summary.log_output_path_capacity,
                       QLC_STATUS_OK);
            copy_field(g_session.data_output_path,
                       session_stats->session_summary.data_output_path,
                       session_stats->session_summary.data_output_path_capacity,
                       QLC_STATUS_OK);
        }

        g_logger->request_close();
        g_logger->wait_closed(LOGGER_CLOSE_TIMEOUT);

        reset_logger_state();
        qlc_stop_monitor();
        return QLC_STATUS_OK;

    } catch (const std::exception& error) {
        reset_logger_state();
        set_error(error.what());
        qlc_stop_monitor();
        return QLC_STATUS_INTERNAL_ERROR;
    } catch (...) {
        reset_logger_state();
        set_error("Unknown C++ exception");
        qlc_stop_monitor();
        return QLC_STATUS_INTERNAL_ERROR;
    }
}

// // Enumerate discovered devices into a caller-provided array.
// QLC_C_API QlcStatus qlc_get_devices(QlcDeviceInfo* records, size_t capacity, size_t* written,
//                                     size_t* required) {
//     initialize_library();
//     qlc_start_monitor(DEFAULT_MONITOR_WAIT_MS);
//     try {
//         const std::vector<QC::DeviceInfo> devices = g_discovery.get_device_list();
//         return copy_records(devices, records, capacity, written, required, copy_device);
//     } catch (const std::exception& error) {
//         set_error(error.what());
//         return QLC_STATUS_INTERNAL_ERROR;
//     } catch (...) {
//         set_error("Unknown C++ exception");
//         return QLC_STATUS_INTERNAL_ERROR;
//     }
// }


// Fill `stats` with the live counters and session summary of the active logger.
// Returns BUFFER_TOO_SMALL if an output path did not fit in its buffer.
QLC_C_API QlcStatus qlc_diag_logger_stats(QlcDiagStats* stats) {
    initialize_library();
    if (!stats) {
        return QLC_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> lock(g_logger_mutex);
    if (!g_logger) {
        return QLC_STATUS_DEVICE_NOT_FOUND;
    }

    return logger_call([stats](QC::DiagLogger& logger) {
        const QC::DiagStats source = logger.stats();
        stats->rx_packets = source.rx_packets;
        stats->rx_bytes = source.rx_bytes;
        stats->tx_packets = source.tx_packets;
        stats->tx_bytes = source.tx_bytes;
        stats->frame_errors = source.frame_errors;

        stats->session_summary.session_id = g_session.session_id;
        const QlcStatus log_status = copy_field(
            g_session.log_output_path,
            stats->session_summary.log_output_path,
            stats->session_summary.log_output_path_capacity, QLC_STATUS_OK);
        const QlcStatus data_status = copy_field(
            g_session.data_output_path,
            stats->session_summary.data_output_path,
            stats->session_summary.data_output_path_capacity, QLC_STATUS_OK);

        // Report truncation if either path did not fit.
        if (log_status != QLC_STATUS_OK || data_status != QLC_STATUS_OK) {
            return QLC_STATUS_BUFFER_TOO_SMALL;
        }

        return QLC_STATUS_OK;
    });
}

// Send a raw diag command and copy the reply into `response`.
// `response_size` (optional) always receives the full reply size. Returns
// TIMEOUT if no reply arrived and BUFFER_TOO_SMALL if it does not fit.
QLC_C_API QlcStatus qlc_diag_logger_send_diag_command(
    const uint8_t* payload, size_t payload_size,
    uint32_t timeout_ms, uint8_t* response, size_t response_capacity, size_t* response_size) {
    initialize_library();
    qlc_start_monitor(DEFAULT_MONITOR_WAIT_MS);
    if (!payload && payload_size != 0) {
        return QLC_STATUS_INVALID_ARGUMENT;
    }

    std::lock_guard<std::mutex> lock(g_logger_mutex);
    if (!g_logger) {
        return QLC_STATUS_DEVICE_NOT_FOUND;
    }

    return logger_call([=](QC::DiagLogger& logger) {
        const QC::ByteBuffer request(payload, payload + payload_size);
        const QC::ByteBuffer reply = logger.send_diag_command(request, timeout_ms);
        if (response_size) {
            *response_size = reply.size();
        }
        if (reply.empty()) {
            return QLC_STATUS_TIMEOUT;
        }
        if (response == nullptr || response_capacity < reply.size()) {
            return QLC_STATUS_BUFFER_TOO_SMALL;
        }
        std::memcpy(response, reply.data(), reply.size());
        return QLC_STATUS_OK;
    });
}
