// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: BSD 3-Clause Clear License

#include "exports/qlc_diag_logger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
    #include <windows.h>
    typedef HMODULE SharedLibrary;
#else
    #include <dlfcn.h>
    #include <unistd.h>
    typedef void* SharedLibrary;
#endif

typedef uint32_t (*QlcVersionFunction)(void);
typedef QlcStatus (*QlcLastErrorFunction)(char*, size_t, size_t*);
typedef QlcStatus (*QlcStartMonitorFunction)(uint32_t);
typedef QlcStatus (*QlcStopMonitorFunction)(void);
typedef QlcStatus (*QlcStartLoggingFunction)(const QlcDiagLoggerConfig*);
typedef QlcStatus (*QlcStopLoggingFunction)(QlcDiagStats*);
typedef QlcStatus (*QlcGetDevicesFunction)(QlcDeviceInfo*, size_t, size_t*, size_t*);
typedef QlcStatus (*QlcLoggerIsRunningFunction)(uint8_t*);
typedef QlcStatus (*QlcLoggerStatsFunction)(QlcDiagStats*);
typedef QlcStatus (*QlcSendDiagCommandFunction)(
    const uint8_t*, size_t, uint32_t, uint8_t*, size_t, size_t*);

typedef struct QlcApi {
    QlcVersionFunction version;
    QlcLastErrorFunction last_error;
    QlcStartMonitorFunction start_monitor;
    QlcStopMonitorFunction stop_monitor;
    QlcStartLoggingFunction start_logging;
    QlcStopLoggingFunction stop_logging;
    QlcGetDevicesFunction get_devices;
    QlcLoggerIsRunningFunction logger_is_running;
    QlcLoggerStatsFunction logger_stats;
    QlcSendDiagCommandFunction send_diag_command;
} QlcApi;

static SharedLibrary open_library(const char* path) {
#ifdef _WIN32
    SharedLibrary library = LoadLibraryA(path);
    if (library == NULL) {
        fprintf(stderr, "Failed to load DLL '%s' (Windows error %lu)\n",
                path, (unsigned long)GetLastError());
    }
    return library;
#else
    SharedLibrary library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (library == NULL) {
        const char* error = dlerror();
        fprintf(stderr, "Failed to load shared object '%s': %s\n",
                path, error != NULL ? error : "unknown loader error");
    }
    return library;
#endif
}

static void close_library(SharedLibrary library) {
#ifdef _WIN32
    if (library != NULL) {
        FreeLibrary(library);
    }
#else
    if (library != NULL) {
        dlclose(library);
    }
#endif
}

static int load_symbol(SharedLibrary library, const char* name,
                       void* destination, size_t destination_size) {
#ifdef _WIN32
    FARPROC symbol = GetProcAddress(library, name);
    if (symbol == NULL) {
        fprintf(stderr, "Missing DLL export '%s' (Windows error %lu)\n",
                name, (unsigned long)GetLastError());
        return 0;
    }
#else
    void* symbol;
    const char* error;
    (void)dlerror();
    symbol = dlsym(library, name);
    error = dlerror();
    if (error != NULL) {
        fprintf(stderr, "Missing shared object symbol '%s': %s\n", name, error);
        return 0;
    }
#endif

    if (destination_size != sizeof(symbol)) {
        fprintf(stderr, "Unsupported function pointer size for symbol '%s'\n", name);
        return 0;
    }

    memcpy(destination, &symbol, destination_size);
    return 1;
}

#define LOAD_FUNCTION(api, library, member, symbol_name) \
    do { \
        if (!load_symbol((library), (symbol_name), &(api)->member, sizeof((api)->member))) { \
            return 0; \
        } \
    } while (0)

static int load_api(SharedLibrary library, QlcApi* api) {
    LOAD_FUNCTION(api, library, version, "qlc_version");
    LOAD_FUNCTION(api, library, last_error, "qlc_last_error");
    LOAD_FUNCTION(api, library, start_monitor, "qlc_start_monitor");
    LOAD_FUNCTION(api, library, stop_monitor, "qlc_stop_monitor");
    LOAD_FUNCTION(api, library, start_logging, "qlc_start_logging");
    LOAD_FUNCTION(api, library, stop_logging, "qlc_stop_logging");
    LOAD_FUNCTION(api, library, get_devices, "qlc_get_devices");
    LOAD_FUNCTION(api, library, logger_is_running, "qlc_diag_logger_is_running");
    LOAD_FUNCTION(api, library, logger_stats, "qlc_diag_logger_stats");
    LOAD_FUNCTION(api, library, send_diag_command, "qlc_diag_logger_send_diag_command");
    return 1;
}

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "Check failed at %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            goto cleanup; \
        } \
    } while (0)

int main(int argc, char** argv) {
    SharedLibrary library = NULL;
    QlcApi api = {0};
    QlcDiagLoggerConfig config = {0};
    QlcDiagStats stats = {0};
    uint8_t running = 0;
    uint8_t response[16] = {0};
    const uint8_t payload[] = {0x00};
    size_t response_size = 0;
    char error[256] = {0};
    int result = EXIT_FAILURE;

    if (argc != 2) {
        fprintf(stderr, "Usage: %s <path-to-qlc-shared-library>\n", argv[0]);
        goto cleanup;
    }

    library = open_library(argv[1]);
    CHECK(library != NULL);
    CHECK(load_api(library, &api));

    CHECK(api.version() == QLC_C_ABI_VERSION);
    // NOTE: Skipping monitor start/stop on Windows because the QDS device monitoring
    // threads can hang or cause FreeLibrary() to block indefinitely. The other API
    // functions are still validated.
#ifndef _WIN32
    CHECK(api.start_monitor(100) == QLC_STATUS_OK);
    CHECK(api.stop_monitor() == QLC_STATUS_OK);

    // Give the QDS monitoring threads time to fully clean up
    usleep(1000000);
#endif

    CHECK(api.start_logging(NULL) == QLC_STATUS_INVALID_ARGUMENT);
    CHECK(api.last_error(error, sizeof(error), NULL) == QLC_STATUS_OK);
    CHECK(strcmp(error, "config must not be null") == 0);

    CHECK(api.start_logging(&config) == QLC_STATUS_INVALID_ARGUMENT);
    CHECK(api.last_error(error, sizeof(error), NULL) == QLC_STATUS_OK);
    CHECK(strcmp(error, "port_name must be specified") == 0);

    CHECK(api.logger_is_running(&running) == QLC_STATUS_DEVICE_NOT_FOUND);
    CHECK(api.logger_is_running(NULL) == QLC_STATUS_INVALID_ARGUMENT);
    CHECK(api.logger_stats(&stats) == QLC_STATUS_DEVICE_NOT_FOUND);
    CHECK(api.logger_stats(NULL) == QLC_STATUS_INVALID_ARGUMENT);
    CHECK(api.stop_logging(NULL) == QLC_STATUS_DEVICE_NOT_FOUND);
    CHECK(api.send_diag_command(NULL, 1, 0, response, sizeof(response), &response_size)
          == QLC_STATUS_INVALID_ARGUMENT);
    CHECK(api.send_diag_command(payload, sizeof(payload), 0, response, sizeof(response),
                                &response_size) == QLC_STATUS_DEVICE_NOT_FOUND);

    printf("Loaded QLC C API shared library: %s\n", argv[1]);
    printf("All shared-library ABI smoke checks passed.\n");
    result = EXIT_SUCCESS;

cleanup:
    // NOTE: Skipping close_library() on Windows because FreeLibrary() can hang
    // waiting for QDS monitoring threads to fully terminate. The API validation
    // has already completed successfully, and the process will clean up on exit.
#ifndef _WIN32
    close_library(library);
#endif
    return result;
}
