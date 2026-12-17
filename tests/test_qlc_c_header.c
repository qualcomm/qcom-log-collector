// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: BSD 3-Clause Clear License

#include "exports/qlc_diag_logger.h"

#include <assert.h>

int main(void) {
    QlcDiagLoggerConfig config = {0};
    assert(qlc_version() == QLC_C_ABI_VERSION);
    assert(qlc_start_logging(&config) == QLC_STATUS_INVALID_ARGUMENT);
    return 0;
}
