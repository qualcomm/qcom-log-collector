// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: BSD 3-Clause Clear License

#include "cli_argument_definitions.h"

namespace QC {

namespace {

// NOTE: these builders are only ever invoked via the function-local statics
// in the accessors below (Construct-On-First-Use idiom). That is deliberate:
// a prior version of this file held the parsed command/argument tables as
// CliArgumentDefinitions class-static data members, lazily populated by a
// private initialize() method guarded by a "initialized_" bool. That pattern
// is a Static Initialization Order Fiasco (SIOF) hazard: those class statics
// (a std::map and a std::vector) require non-trivial dynamic initialization,
// and their construction order relative to *other* translation units' own
// dynamic initializers (e.g. global objects that run code during static init
// and end up calling into this class before main() starts) is unspecified.
// Access before construction is undefined behavior, and is reliably
// reproducible as an access violation. Function-local statics avoid this
// entirely: they are guaranteed to be initialized exactly once, on first
// control flow through the declaration, regardless of global/static init
// ordering.

std::vector<CommandDefinition> build_command_definitions() {
    return {
        {
            "devices",
            "List connected QcDevice diag devices and exit",
            {},  // no required args
            {},  // no optional args
            "qlc --devices",
            CommandType::LIST_DEVICES
        },
        {
            "collect-log",
            "Collect diagnostic logs from a device",
            {"cfg", "device", "duration|duration-minutes|duration-hours"},
            {"out", "baud", "verbose", "hdlc", "no-recovery", "recovery-timeout", "enable-qdss", "enable-adpl", "send-diag-command"},
            "qlc --collect-log --cfg=mask.cfg --device=\"Qualcomm HS-USB\" --duration=60",
            CommandType::COLLECT_LOG
        }
    };
}

std::map<std::string, ArgumentDefinition> build_argument_definitions() {
    return {
        {"cfg", {
            "cfg",
            "Path to CFG mask configuration file",
            ArgumentType::PATH,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            true,
            "--cfg=mask.cfg",
            [](CliOptions& opts, const std::string& val) {
                opts.cfg_path = val;
                opts.has_cfg = true;
            }
        }},
        {"device", {
            "device",
            "Device description (use --devices to find)",
            ArgumentType::STRING,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            true,
            "--device=\"Qualcomm USB Composite Device 90DB (0003)\"",
            [](CliOptions& opts, const std::string& val) {
                opts.device_name = val;
                opts.has_port = true;
            }
        }},
        {"duration", {
            "duration",
            "Auto-stop after N seconds",
            ArgumentType::INTEGER,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--duration=60",
            [](CliOptions& opts, const std::string& val) {
                opts.duration_seconds = std::stoi(val);
                opts.has_duration = true;
            }
        }},
        {"duration-minutes", {
            "duration-minutes",
            "Auto-stop after N minutes",
            ArgumentType::INTEGER,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--duration-minutes=5",
            [](CliOptions& opts, const std::string& val) {
                opts.duration_seconds = std::stoi(val) * 60;
                opts.has_duration = true;
            }
        }},
        {"duration-hours", {
            "duration-hours",
            "Auto-stop after N hours",
            ArgumentType::INTEGER,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--duration-hours=1",
            [](CliOptions& opts, const std::string& val) {
                opts.duration_seconds = std::stoi(val) * 3600;
                opts.has_duration = true;
            }
        }},
        {"out", {
            "out",
            "Path to store ptrace logs",
            ArgumentType::PATH,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--out=C:\\Logs\\PTrace",
            [](CliOptions& opts, const std::string& val) {
                opts.output_path = val;
                opts.has_path = true;
            }
        }},
        {"baud", {
            "baud",
            "Baud rate",
            ArgumentType::INTEGER,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "115200",
            false,
            "--baud=115200",
            [](CliOptions& opts, const std::string& val) {
                opts.baud_rate = static_cast<uint32_t>(std::stoul(val));
            }
        }},
        {"verbose", {
            "verbose",
            "Print decoded command IDs to stderr",
            ArgumentType::FLAG,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--verbose",
            [](CliOptions& opts, const std::string&) {
                opts.verbose = true;
            }
        }},
        {"hdlc", {
            "hdlc",
            "Force HDLC-only mode (skip Non-HDLC framing switch)",
            ArgumentType::FLAG,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--hdlc",
            [](CliOptions& opts, const std::string&) {
                opts.hdlc_only = true;
            }
        }},
        {"no-recovery", {
            "no-recovery",
            "Disable automatic reboot recovery (enabled by default)",
            ArgumentType::FLAG,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--no-recovery",
            [](CliOptions& opts, const std::string&) {
                opts.enable_recovery = false;
            }
        }},
        {"recovery-timeout", {
            "recovery-timeout",
            "Max seconds to wait for device recovery",
            ArgumentType::INTEGER,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "120",
            false,
            "--recovery-timeout=120",
            [](CliOptions& opts, const std::string& val) {
                opts.recovery_timeout_seconds = std::stoi(val);
            }
        }},
        {"enable-qdss", {
            "enable-qdss",
            "Enable QDSS high-speed capture to .bin file (auto-resolves QDSS port from device)",
            ArgumentType::FLAG,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--enable-qdss",
            [](CliOptions& opts, const std::string&) {
                opts.enable_qdss = true;
            }
        }},
        {"enable-adpl", {
            "enable-adpl",
            "Write binary ADPL file alongside ptrace (requires ADPL-enabled device)",
            ArgumentType::FLAG,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--enable-adpl",
            [](CliOptions& opts, const std::string&) {
                opts.enable_adpl = true;
            }
        }},
        {"send-diag-command", {
            "send-diag-command",
            "Send a raw diag command once the live session starts (repeatable; space-separated 0x hex or decimal byte tokens)",
            ArgumentType::STRING,
            ArgumentCategory::COLLECT_LOG_OPTIONS,
            "",
            false,
            "--send-diag-command=\"0x60 0x00 0x00\"",
            [](CliOptions& opts, const std::string& val) {
                opts.send_diag_command_raw.push_back(val);
            }
        }}
    };
}

} // namespace

const std::map<std::string, ArgumentDefinition>& CliArgumentDefinitions::get_argument_definitions() {
    static const std::map<std::string, ArgumentDefinition> defs = build_argument_definitions();
    return defs;
}

const std::vector<CommandDefinition>& CliArgumentDefinitions::get_command_definitions() {
    static const std::vector<CommandDefinition> cmds = build_command_definitions();
    return cmds;
}

const ArgumentDefinition* CliArgumentDefinitions::get_argument_definition(const std::string& name) {
    const auto& defs = get_argument_definitions();
    auto it = defs.find(name);
    if (it != defs.end()) {
        return &it->second;
    }
    return nullptr;
}

const CommandDefinition* CliArgumentDefinitions::get_command_definition(const std::string& name) {
    const auto& cmds = get_command_definitions();
    for (const auto& cmd : cmds) {
        if (cmd.name == name) {
            return &cmd;
        }
    }
    return nullptr;
}

} // namespace QC
