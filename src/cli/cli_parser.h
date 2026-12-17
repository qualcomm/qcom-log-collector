// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: BSD 3-Clause Clear License
//
// Command-line argument parser with two-level command + option support.

#ifndef QC_CLI_PARSER_H
#define QC_CLI_PARSER_H

#include <string>
#include <vector>

#include "cli_options.h"
#include "types.h"

namespace QC {

class CliParser {
public:
    static CliOptions parse(int argc, char* argv[]);

    /// Parse a --send-diag-command value into its raw bytes. Splits on whitespace;
    /// each token starting with "0x"/"0X" is parsed as hex, everything else
    /// as decimal. Every token must resolve to 0-255. Throws
    /// std::invalid_argument (naming the bad token and the full input) on any
    /// malformed token, an out-of-range value, or an empty/all-whitespace
    /// input.
    static ByteBuffer parse_byte_tokens(const std::string& value);

private:
    struct ParsedArg {
        std::string key;
        std::string value;
    };

    static ParsedArg extract_option(const std::string& arg);
    static bool is_command(const std::string& name);
    static void validate_collect_log_options(const CliOptions& opts);
};

} // namespace QC

#endif // QC_CLI_PARSER_H
