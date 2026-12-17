// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: BSD 3-Clause Clear License

#include "exports/qlc_diag_logger.h"

#include <cassert>
#include <cstring>
#include <iostream>
#include <thread>

int main() {
    // Test API version
    assert(qlc_version() == QLC_C_ABI_VERSION);

    // Test error handling with null config
    assert(qlc_start_logging(nullptr) == QLC_STATUS_INVALID_ARGUMENT);

    char error[256] = {};
    assert(qlc_last_error(error, sizeof(error), nullptr) == QLC_STATUS_OK);
    assert(std::strcmp(error, "config must not be null") == 0);

    // Test config with null port_name
    std::cout << "Testing config with null port_name" << std::endl;
    QlcDiagLoggerConfig config = {0};
    assert(qlc_start_logging(&config) == QLC_STATUS_INVALID_ARGUMENT);
    assert(qlc_last_error(error, sizeof(error), nullptr) == QLC_STATUS_OK);
    assert(std::strcmp(error, "port_name must be specified") == 0);
    std::cout << "Test Passed!" << std::endl;

    // Test that functions return DEVICE_NOT_FOUND when logger is not running
    std::cout << "Testing functions when logger is not running" << std::endl;
    uint8_t running = 0;
    assert(qlc_diag_logger_is_running(&running) == QLC_STATUS_DEVICE_NOT_FOUND);
    assert(qlc_diag_logger_is_running(nullptr) == QLC_STATUS_INVALID_ARGUMENT);

    char log_path_buf[512] = {};
    char data_path_buf[512] = {};
    QlcDiagStats stats = {};
    stats.session_summary.log_output_path = log_path_buf;
    stats.session_summary.log_output_path_capacity = sizeof(log_path_buf);
    stats.session_summary.data_output_path = data_path_buf;
    stats.session_summary.data_output_path_capacity = sizeof(data_path_buf);

    assert(qlc_diag_logger_stats(&stats) == QLC_STATUS_DEVICE_NOT_FOUND);
    assert(qlc_diag_logger_stats(nullptr) == QLC_STATUS_INVALID_ARGUMENT);
    // Test stop_logging when nothing is running
    assert(qlc_stop_logging(nullptr) == QLC_STATUS_DEVICE_NOT_FOUND);
    std::cout << "Test Passed!" << std::endl;

    // Test send_diag_command without logger running
    std::cout << "Testing send_diag_command without logger running" << std::endl;
    const uint8_t payload[] = {0x00};
    uint8_t response[16] = {};
    size_t response_size = 0;
    assert(qlc_diag_logger_send_diag_command(
        payload, sizeof(payload), 0, response, sizeof(response), &response_size)
        == QLC_STATUS_DEVICE_NOT_FOUND);
        
    // Test invalid arguments
    assert(qlc_diag_logger_send_diag_command(
        nullptr, 1, 0, response, sizeof(response), &response_size)
        == QLC_STATUS_INVALID_ARGUMENT);

    std::cout << "Test Passed!" << std::endl;

    // Note: Live hardware tests are intentionally excluded from this unit test.
    // The tests above verify the C API error handling, argument validation,
    // and state management without requiring connected hardware.

    std::cout << "\nAll C API tests passed!" << std::endl;
    return 0;
}
