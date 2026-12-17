# QLC C API

QLC provides a C-compatible API for consumers that cannot directly use the
C++ classes in the QLC library. The API is intended for language bindings such
as Rust and for tools that load QLC dynamically.

The public declarations are in:

- `src/exports/qlc_diag_logger.h`
- `src/exports/qlc_export.h`

The shared library is named `DiagLoggerLib` and exports the `qlc_*` functions.

The API is not a replacement for the C++ API. C++ classes, STL containers,
exceptions, and callbacks are deliberately kept behind the ABI boundary.

**Note**: This API has been simplified to support a single device. The logger,
device discovery, and monitor lifecycle are managed internally by
`qlc_start_logging()` / `qlc_stop_logging()` and no longer require explicit
handle, monitor, or device-enumeration calls.

## Quick Start

The QLC C API provides a simplified interface for device logging:

1. **Two main functions**: `qlc_start_logging()` and `qlc_stop_logging()`
2. **All functions return `QlcStatus`**: Check for `QLC_STATUS_OK` to verify success
3. **No handle management**: All functions operate on the internal global logger
4. **Single device**: Only one logging session at a time
5. **Device discovery and monitoring are automatic**: `qlc_start_logging()`
   finds the device by `port_name` and tears everything down again on
   `qlc_stop_logging()`; there is no separate monitor-control or
   device-enumeration entry point in this API version

**Essential sections:**
- [Status Codes Reference](#status-codes-reference) - All possible return values
- [Important Structs](#important-structs) - Configuration and statistics structures
- [API Reference](#api-reference) - Complete function documentation
- [Usage Workflow](#usage-workflow) - Complete working example

## Return Values

**All QLC API functions return `QlcStatus`** to indicate success or failure. Always check the return value before proceeding.

```c
QlcStatus status = qlc_start_logging(&config);
if (status != QLC_STATUS_OK) {
    // Handle error
    char error[256];
    qlc_last_error(error, sizeof(error), NULL);
    fprintf(stderr, "Error: %s\n", error);
}
```

## Status Codes Reference

The `QlcStatus` enum defines all possible return values:

### `QLC_STATUS_OK` (0)
Operation completed successfully. This is the only success status.

### `QLC_STATUS_INVALID_ARGUMENT` (1)
A required parameter is invalid, missing, or NULL.

**Common causes:**
- Passing `NULL` for required pointer parameters
- Missing `port_name` in `QlcDiagLoggerConfig`
- Invalid buffer pointers in string output functions

**Example:**
```c
// Invalid: config is NULL
qlc_start_logging(NULL);  // Returns QLC_STATUS_INVALID_ARGUMENT

// Invalid: port_name not set
QlcDiagLoggerConfig config = {0};
qlc_start_logging(&config);  // Returns QLC_STATUS_INVALID_ARGUMENT
```

### `QLC_STATUS_INVALID_HANDLE` (2)
Reserved for handle-based operations. The current single-device API does not use
handles, so no function returns this status today.

### `QLC_STATUS_BUFFER_TOO_SMALL` (3)
Output buffer is too small to hold the complete result.

**When this occurs:**
- Error message retrieval when buffer is too small
- Command response is larger than provided buffer
- `qlc_stop_logging()`: a session output path did not fit in its buffer

**How to handle:** Use the `required_size` output parameter to allocate a larger buffer.

### `QLC_STATUS_TIMEOUT` (4)
Operation timed out waiting for device response.

**When this occurs:**
- Device not responding during protocol handshake (30s timeout in `start_logging`)
- Diag command didn't receive response within configured timeout

### `QLC_STATUS_NOT_READY` (5)
Protocol validation failed during startup.

**When this occurs:**
- Device responded but protocol handshake validation failed
- Device is in an unexpected state

**What to do:** Check device connection and try restarting the device.

### `QLC_STATUS_DEVICE_NOT_FOUND` (7)
No device found or no logger is running.

**When this occurs:**
- `qlc_start_logging()`: Device with specified `port_name` not found after discovery
- `qlc_stop_logging()`: Called when no logger is running
- `qlc_diag_logger_send_diag_command()`: Called before starting logging

**What to do:** 
- Verify device is connected and port name is correct
- Call `qlc_start_logging()` first before sending diag commands

### `QLC_STATUS_ALREADY_EXISTS` (8)
Logger is already running.

**When this occurs:**
- Calling `qlc_start_logging()` when a logging session is already active

**What to do:** Call `qlc_stop_logging()` first, then start a new session.

### `QLC_STATUS_INTERNAL_ERROR` (6)
Internal C++ exception was caught.

**When this occurs:**
- Unexpected internal error in QLC library
- Use `qlc_last_error()` for details

## Error Messages

Use `qlc_last_error()` to retrieve detailed error messages for any failed operation. Error strings are UTF-8 and use the same caller-buffer convention described below.

## Caller-provided strings and records

String fields use a pointer plus capacity:

```c
char log_path[512];
SessionSummary summary = {0};
summary.log_output_path = log_path;
summary.log_output_path_capacity = sizeof(log_path);
```

For an individual string, pass a null buffer or zero capacity to query its
required size when using an error accessor. A required size includes the
terminating null character. Truncation returns `QLC_STATUS_BUFFER_TOO_SMALL`
and always leaves the destination null-terminated when the capacity is
nonzero.

## Important Structs

### QlcDiagLoggerConfig

Configuration structure passed to `qlc_start_logging()` to control logging behavior.

**Required fields:**
- **`port_name`** (const char*): Serial port name for DIAG protocol (e.g., "COM5" on Windows, "/dev/ttyUSB0" on Linux)

**Optional fields:**
- **`cfg_path`** (const char*): Path to .cfg file containing log masks and filters (default: none)
- **`output_path`** (const char*): Directory for output files (default: current directory)
- **`baud_rate`** (uint32_t): Serial port baud rate (default: 115200)
- **`duration_seconds`** (int32_t): Auto-stop duration in seconds (default: 0 = run until `stop_logging()`)
- **`duration_minutes`** (int32_t): Auto-stop duration in minutes (converted to seconds, default: 0)
- **`duration_hours`** (int32_t): Auto-stop duration in hours (converted to seconds, default: 0)
- **`command_timeout_ms`** (uint32_t): Timeout for diag commands in milliseconds (default: 2000)
- **`verbose`** (uint8_t): Enable verbose logging (0=off, 1=on, default: 0)
- **`hdlc_only`** (uint8_t): Use HDLC framing exclusively (default: 0)
- **`enable_recovery`** (uint8_t): Enable auto-recovery on connection loss (default: 1)
- **`recovery_timeout_seconds`** (int32_t): Recovery timeout in seconds (default: 120)
- **`enable_qdss`** (uint8_t): Enable QDSS trace capture (default: 0)
- **`enable_adpl`** (uint8_t): Enable ADPL logging (default: 0)
- **`qdss_processor_mask`** (uint8_t): QDSS processor selection mask (default: 0x3F = ALL)
- **`adpl_version`** (uint8_t): ADPL protocol version (default: 7 = HIGHEST_SUPPORTED)
- **`qdss_port_name`** (const char*): QDSS port name (auto-resolved if `enable_qdss=1`)
- **`adpl_port_name`** (const char*): ADPL port name (auto-resolved if `enable_adpl=1`)

**Duration priority:**
When multiple duration fields are set, the most granular unit takes precedence:
1. `duration_seconds` (highest priority)
2. `duration_minutes` (used if `duration_seconds` is 0)
3. `duration_hours` (used if both seconds and minutes are 0)

**QDSS/ADPL auto-resolution:**
When `enable_qdss` or `enable_adpl` is set to 1, the DLL automatically resolves the corresponding port names from the same composite device. You don't need to manually specify `qdss_port_name` or `adpl_port_name`.

**Example:**
```c
QlcDiagLoggerConfig config = {0};
config.port_name = "COM5";                      // Required
config.cfg_path = "Default.cfg";                // Optional
config.duration_minutes = 10;                   // Auto-stop after 10 minutes
config.enable_qdss = 1;                         // Enable QDSS (port auto-resolved)
config.enable_adpl = 1;                         // Enable ADPL (port auto-resolved)
config.qdss_processor_mask = 0x3F;              // All processors (default)

QlcStatus status = qlc_start_logging(&config);
```

### QlcDiagStats

Statistics structure returned by `qlc_stop_logging()`. This is currently the
only function that fills this struct; there is no mid-session query function
in this API version.

**Packet counters:**
- **`rx_packets`** (uint64_t): Number of packets received from device
- **`rx_bytes`** (uint64_t): Total bytes received from device
- **`tx_packets`** (uint64_t): Number of packets sent to device
- **`tx_bytes`** (uint64_t): Total bytes sent to device
- **`frame_errors`** (uint32_t): Number of framing errors detected

**Session information:**
- **`session_summary`** (SessionSummary): Session metadata including:
  - **`session_id`** (uint64_t): Process ID of the logging session
  - **`log_output_path`** (char*): Path to DIAG log file (.bin or .ptrace)
  - **`log_output_path_capacity`** (size_t): Buffer size for log path
  - **`data_output_path`** (char*): Path to QDSS (.bin) or ADPL (.adplvX) file
  - **`data_output_path_capacity`** (size_t): Buffer size for data path

**Usage:**
You must allocate buffers for the string fields before calling `qlc_stop_logging()`:

```c
char log_path[512] = {0};
char data_path[512] = {0};
QlcDiagStats stats = {0};

// Set up string buffers
stats.session_summary.log_output_path = log_path;
stats.session_summary.log_output_path_capacity = sizeof(log_path);
stats.session_summary.data_output_path = data_path;
stats.session_summary.data_output_path_capacity = sizeof(data_path);

// Stop logging and retrieve final stats
QlcStatus status = qlc_stop_logging(&stats);
if (status == QLC_STATUS_OK) {
    printf("Session ID: %llu\n", stats.session_summary.session_id);
    printf("RX packets: %llu\n", stats.rx_packets);
    printf("Log file: %s\n", stats.session_summary.log_output_path);
    printf("Data file: %s\n", stats.session_summary.data_output_path);
}
```

**When to query stats:**
- **At session end:** Call `qlc_stop_logging(&stats)` to get final counters and session paths. Pass `NULL` if you don't need them.

### QlcDeviceInfo

Describes device discovery results. The struct is declared in the public
header for ABI consumers, but no function in the current API returns it
(device discovery is performed internally by `qlc_start_logging()`, matching
`port_name` against the discovered device's `description`).

- **`device_handle`** (uint64_t): Opaque handle identifying the device
- **`description`** (char*): Device description (also used to match `port_name`)
- **`serial_number`** (char*): Device serial number
- **`adb_serial_number`** (char*): ADB serial number
- **`location`** (char*): USB/bus location
- **`vid`** (char*): USB vendor ID
- **`pid`** (char*): USB product ID
- **`edl_chip_id`** (char*): EDL chip ID
- **`device_physical_location`** (char*): Physical location of the device
- **`soc_chip_name`** (char*): SoC chip name
- **`soc_version`** (char*): SoC version

Each string field above has a corresponding `<field>_capacity` (size_t) member,
for example `description_capacity`.

### QlcProtocolInfo

Describes one protocol/interface exposed by a device. The struct is declared in
the public header for ABI consumers, but no function in the current API returns
it. The fields are:

- **`protocol_handle`**, **`device_handle`** (uint64_t): Opaque handles
- **`protocol_type`** (int32_t): One of the `QLC_PROT_*` values below
- **`connection_type`**, **`connection_status`**, **`share_status`** (int32_t): Connection details
- **`protocol_state`** (int32_t): One of the `QLC_STATE_*` values below
- **`local_port`**, **`remote_port`** (uint32_t): Port numbers
- **`description`**, **`alternate_description`**, **`com_port`**, **`parent_device`**,
  **`parent_location`**, **`adb_serial_number`**, **`msm_serial_number`**, **`vid`**,
  **`pid`**, **`edl_chip_id`**, **`soc_version`** (char*): Caller-provided string
  buffers, each with a matching `_capacity` field
- **`flags`** (uint32_t): Reserved

### Protocol type and state constants

`protocol_type` values match `QC::ProtocolType` in `exports/Definitions.h`:

| Constant | Value |
|----------|-------|
| `QLC_PROT_UNKNOWN` | -1 |
| `QLC_PROT_SAHARA` | 0 |
| `QLC_PROT_FIREHOSE` | 1 |
| `QLC_PROT_DIAG` | 2 |
| `QLC_PROT_ADPL` | 3 |
| `QLC_PROT_QDSS` | 4 |
| `QLC_PROT_QMI` | 5 |
| `QLC_PROT_ADB` | 6 |
| `QLC_PROT_FASTBOOT` | 7 |
| `QLC_PROT_NMEA` | 8 |
| `QLC_PROT_DUN` | 9 |
| `QLC_PROT_RMNET` | 10 |
| `QLC_PROT_RNDIS` | 11 |
| `QLC_PROT_MBIM` | 12 |
| `QLC_PROT_PROTOBUF` | 13 |
| `QLC_PROT_TAC` | 14 |
| `QLC_PROT_EPM` | 15 |
| `QLC_PROT_TELNET` | 16 |
| `QLC_PROT_FTP` | 17 |
| `QLC_PROT_EUD` | 18 |
| `QLC_PROT_QSPS` | 19 |
| `QLC_PROT_SERIAL` | 20 |
| `QLC_PROT_PROMIRA` | 21 |
| `QLC_PROT_MAX` | 22 (count, not a protocol) |

`protocol_state` values:

| Constant | Value |
|----------|-------|
| `QLC_STATE_AVAILABLE` | 0 |
| `QLC_STATE_DISCONNECTED` | 1 |
| `QLC_STATE_UNRESPONSIVE` | 2 |
| `QLC_STATE_INITIALIZING` | 3 |

## Logger configuration and usage

Populate a configuration structure with the required settings:

```c
QlcDiagLoggerConfig config = {0};
config.port_name = "COM5";  // Required: port to connect to
config.cfg_path = "Default.cfg";
config.output_path = "logs";
config.enable_qdss = 1;
// Other fields default to sensible values if left at 0
```

Default values (applied internally if not specified):
- baud rate: `115200`
- command timeout: `2000` ms
- recovery: enabled
- recovery timeout: `120` seconds
- QDSS processor mask: `0x3F`
- ADPL version: `7`

**Auto-stop feature:** Set `config.duration_seconds` to automatically stop logging after the specified duration. When `duration_seconds > 0`, the logger will automatically call `qlc_stop_logging()` after that many seconds.

```c
config.duration_seconds = 60;  // Auto-stop after 60 seconds
```

## API Reference

### Core Logging APIs

#### `qlc_start_logging(const QlcDiagLoggerConfig* config)`

Starts a logging session. This function consolidates all initialization steps,
including device discovery and monitoring, which are managed internally:
1. Validates configuration
2. Checks if logger is running and clears it if stopped
3. Starts device discovery (internal; no separate monitor API is exposed)
4. Finds device by port name
5. Creates logger instance
6. Opens and validates DIAG protocol
7. Starts logging session
8. Starts auto-stop timer (if `duration_seconds > 0`)

**Parameters:**
- `config`: Configuration structure (must not be NULL, `port_name` is required)

**Returns:**
- `QLC_STATUS_OK`: Logging started successfully
- `QLC_STATUS_INVALID_ARGUMENT`: Config or port_name is NULL/invalid
- `QLC_STATUS_DEVICE_NOT_FOUND`: Device not found at specified port
- `QLC_STATUS_ALREADY_EXISTS`: Logger is already running (call `qlc_stop_logging()` first)
- `QLC_STATUS_TIMEOUT`: Device didn't respond within 30 seconds
- `QLC_STATUS_NOT_READY`: Protocol validation failed
- `QLC_STATUS_INTERNAL_ERROR`: Internal exception occurred

**Important:** 
- If a logger exists but is not running (e.g., after auto-stop duration expires), it will be automatically cleared and a new session will start.
- If the logger is actively running, `QLC_STATUS_ALREADY_EXISTS` is returned.
- If this function returns an error, resources are automatically cleaned up. Do NOT call `qlc_stop_logging()` on failure.

**Example:**
```c
QlcDiagLoggerConfig config = {0};
config.port_name = "COM5";
config.cfg_path = "Default.cfg";
config.duration_seconds = 60;  // Optional: auto-stop after 60 seconds

QlcStatus status = qlc_start_logging(&config);
if (status == QLC_STATUS_OK) {
    printf("Logging started successfully\n");
} else {
    char error[256];
    qlc_last_error(error, sizeof(error), NULL);
    fprintf(stderr, "Failed to start: %s\n", error);
}
```

---

#### `qlc_stop_logging(QlcDiagStats* session_stats)`

Stops the logging session and cleans up all resources:
1. Cancels auto-stop timer (if running)
2. Stops logging session
3. Retrieves final statistics (if `session_stats` is provided)
4. Closes DIAG protocol
5. Destroys logger instance
6. Stops device discovery

**Parameters:**
- `session_stats`: Optional output parameter to receive final statistics before cleanup. Pass `NULL` if not needed.

**Returns:**
- `QLC_STATUS_OK`: Logging stopped successfully
- `QLC_STATUS_DEVICE_NOT_FOUND`: No logger is running
- `QLC_STATUS_BUFFER_TOO_SMALL`: A session output path did not fit in its buffer (counters are still filled)
- `QLC_STATUS_INTERNAL_ERROR`: Internal exception occurred

**Note:** If auto-stop duration expires, logging stops automatically, but you must still call `qlc_stop_logging()` to release resources and retrieve the final statistics.

**Examples:**
```c
// Stop without retrieving stats
QlcStatus status = qlc_stop_logging(NULL);
if (status == QLC_STATUS_OK) {
    printf("Logging stopped successfully\n");
}

// Stop and get final stats
QlcDiagStats final_stats = {0};
status = qlc_stop_logging(&final_stats);
if (status == QLC_STATUS_OK) {
    printf("Stopped. Final: %llu packets, %llu bytes\n",
           final_stats.rx_packets, final_stats.rx_bytes);
}
```

---

#### `qlc_diag_logger_send_diag_command(payload, payload_size, timeout_ms, response, response_capacity, response_size)`

Send a raw DIAG command and wait for response. Requires an active logging
session started with `qlc_start_logging()`.

**Parameters:**
- `payload`: Command payload bytes
- `payload_size`: Size of payload in bytes
- `timeout_ms`: Timeout in milliseconds (`0` = use default from config)
- `response`: Buffer to receive response
- `response_capacity`: Size of response buffer
- `response_size`: Output parameter for actual response size

**Returns:**
- `QLC_STATUS_OK`: Command sent and response received
- `QLC_STATUS_INVALID_ARGUMENT`: Invalid payload or buffer
- `QLC_STATUS_DEVICE_NOT_FOUND`: No logger is running
- `QLC_STATUS_TIMEOUT`: No response within timeout
- `QLC_STATUS_BUFFER_TOO_SMALL`: Response larger than buffer (see `response_size`)

**Example:**
```c
const uint8_t cmd[] = {0x60, 0x00, 0x00};
uint8_t response[256];
size_t response_size = 0;

QlcStatus status = qlc_diag_logger_send_diag_command(
    cmd, sizeof(cmd), 0,  // 0 = use default timeout
    response, sizeof(response), &response_size);

if (status == QLC_STATUS_OK) {
    printf("Received %zu bytes\n", response_size);
}
```

---

### Utility APIs

#### `qlc_version(void)`

Returns the C ABI version implemented by the library (`uint32_t`). Compare it
with `QLC_C_ABI_VERSION` from the header to verify compatibility.

```c
if (qlc_version() != QLC_C_ABI_VERSION) {
    fprintf(stderr, "Incompatible QLC library version\n");
}
```

---

#### `qlc_last_error(char* buffer, size_t capacity, size_t* required_size)`

Get the last error message from any failed operation.

**Parameters:**
- `buffer`: Output buffer for error text (can be NULL to query size)
- `capacity`: Buffer size in bytes (use `0` to query size)
- `required_size`: Output parameter for required buffer size (can be NULL)

**Returns:**
- `QLC_STATUS_OK`: Error text retrieved
- `QLC_STATUS_BUFFER_TOO_SMALL`: Buffer too small

**Example:**
```c
QlcStatus status = qlc_start_logging(&config);
if (status != QLC_STATUS_OK) {
    char error[256];
    qlc_last_error(error, sizeof(error), NULL);
    fprintf(stderr, "Error: %s\n", error);
}
```

---

## Usage Workflow

Complete example showing proper error handling:

```c
#include "exports/qlc_diag_logger.h"
#include <stdio.h>

int main() {
    // 1. Verify ABI compatibility
    if (qlc_version() != QLC_C_ABI_VERSION) {
        fprintf(stderr, "Incompatible QLC library version\n");
        return 1;
    }

    // 2. Configure logging
    QlcDiagLoggerConfig config = {0};
    config.port_name = "COM5";           // Required
    config.cfg_path = "Default.cfg";     // Optional
    config.output_path = "logs";         // Optional
    config.duration_seconds = 60;        // Optional: auto-stop after 60s
    // Other fields use defaults if not set

    // 3. Start logging - returns QlcStatus
    QlcStatus status = qlc_start_logging(&config);
    if (status != QLC_STATUS_OK) {
        char error[256];
        qlc_last_error(error, sizeof(error), NULL);
        fprintf(stderr, "Failed to start logging: %s\n", error);
        return 1;
    }
    printf("Logging started successfully\n");

    // 4. Send a diag command (optional)
    const uint8_t cmd[] = {0x60, 0x00, 0x00};
    uint8_t response[256];
    size_t response_size = 0;
    status = qlc_diag_logger_send_diag_command(
        cmd, sizeof(cmd), 0,  // 0 = use default timeout
        response, sizeof(response), &response_size);

    if (status == QLC_STATUS_OK) {
        printf("Command response: %zu bytes\n", response_size);
    } else if (status == QLC_STATUS_TIMEOUT) {
        printf("Command timed out\n");
    }

    // 5. Stop logging and get final stats - returns QlcStatus
    char log_path[512] = {0};
    char data_path[512] = {0};
    QlcDiagStats final_stats = {0};
    final_stats.session_summary.log_output_path = log_path;
    final_stats.session_summary.log_output_path_capacity = sizeof(log_path);
    final_stats.session_summary.data_output_path = data_path;
    final_stats.session_summary.data_output_path_capacity = sizeof(data_path);

    status = qlc_stop_logging(&final_stats);
    if (status == QLC_STATUS_OK) {
        printf("Logging stopped. Final: %llu packets, %llu bytes\n",
               final_stats.rx_packets, final_stats.rx_bytes);
        printf("Log file: %s\n", log_path);
        printf("Data file: %s\n", data_path);
    }

    return 0;
}
```

**Key Points:**

1. **Single Device Support**: Only one logger can be active at a time. Calling `qlc_start_logging()` when a logger is already running returns `QLC_STATUS_ALREADY_EXISTS`. If a logger exists but is not running (e.g., after auto-stop), it will be automatically cleared.

2. **Automatic Resource Management**: 
   - `qlc_start_logging()` performs ALL setup (discovery, connection, validation, start) — device discovery and monitoring are internal and not exposed as separate API calls.
   - `qlc_stop_logging()` performs ALL teardown (stop, close, cleanup) and optionally returns final stats.
   - If `qlc_start_logging()` fails, it cleans up automatically - do NOT call `qlc_stop_logging()`.

3. **No Handle Management**: `qlc_diag_logger_send_diag_command()` operates on the global logger without requiring a handle parameter.

4. **Return Values**: All functions return `QlcStatus` - always check for `QLC_STATUS_OK` before proceeding.

5. **Auto-Stop Behavior**: Set `config.duration_seconds` to automatically stop logging after the specified time. When duration expires, logging stops internally, but you must still call `qlc_stop_logging()` to release resources and retrieve final stats.

6. **No mid-session queries**: This API version has no function to check whether logging is active or to read counters while a session is in progress. Statistics are only available from `qlc_stop_logging()`.

For detailed API documentation, see the [API Reference](#api-reference) section above.

## Building

The shared target produces:

- Windows: `DiagLoggerLib.dll` and `DiagLoggerLib.lib`
- Linux: `libDiagLoggerLib.so` and its link library as applicable

The static target is also available as `DiagLoggerLib`, built alongside the
shared target from the same sources (see `CMakeLists.txt`). External consumers
should link to the shared import library and make sure the runtime DLL is
available on the platform library search path.

## Threading and Concurrency

The logger owns worker threads internally for device communication and data processing.

**Thread Safety:**
- All C API functions use internal locking and are thread-safe.
- However, it is recommended to serialize calls from a single thread for predictable behavior.
- Do not call `qlc_stop_logging()` from one thread while another thread is actively using `qlc_diag_logger_send_diag_command()`.
