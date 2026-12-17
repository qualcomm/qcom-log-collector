// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: BSD 3-Clause Clear License
//
// Unit tests for CLI argument parsing: byte-token parsing and multi-flag
// accumulation.

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "cli/cli_parser.h"

using namespace QC;

static int tests_passed = 0;
static int tests_failed = 0;

#define TEST(name) \
    static void test_##name(); \
    static struct Register_##name { \
        Register_##name() { \
            std::cout << "  " #name "... "; \
            try { test_##name(); std::cout << "PASS\n"; ++tests_passed; } \
            catch (const std::exception& e) { std::cout << "FAIL: " << e.what() << "\n"; ++tests_failed; } \
            catch (...) { std::cout << "FAIL: unknown exception\n"; ++tests_failed; } \
        } \
    } register_##name; \
    static void test_##name()

#define ASSERT_EQ(a, b) do { \
    if ((a) != (b)) throw std::runtime_error( \
        std::string("Expected ") + std::to_string(b) + " but got " + std::to_string(a) \
        + " at line " + std::to_string(__LINE__)); \
} while(0)

#define ASSERT_TRUE(x) do { \
    if (!(x)) throw std::runtime_error( \
        std::string("Assertion failed at line ") + std::to_string(__LINE__)); \
} while(0)

// --- parse_byte_tokens ---

TEST(parse_byte_tokens_hex) {
    ByteBuffer bytes = CliParser::parse_byte_tokens("0x60 0x00 0x75");
    ASSERT_EQ(bytes.size(), 3u);
    ASSERT_EQ(bytes[0], 0x60);
    ASSERT_EQ(bytes[1], 0x00);
    ASSERT_EQ(bytes[2], 0x75);
}

TEST(parse_byte_tokens_decimal) {
    ByteBuffer bytes = CliParser::parse_byte_tokens("96 0 117");
    ASSERT_EQ(bytes.size(), 3u);
    ASSERT_EQ(bytes[0], 96);
    ASSERT_EQ(bytes[1], 0);
    ASSERT_EQ(bytes[2], 117);
}

TEST(parse_byte_tokens_mixed_hex_and_decimal) {
    ByteBuffer bytes = CliParser::parse_byte_tokens("0x60 96 0x00");
    ASSERT_EQ(bytes.size(), 3u);
    ASSERT_EQ(bytes[0], 0x60);
    ASSERT_EQ(bytes[1], 0x60);
    ASSERT_EQ(bytes[2], 0x00);
}

TEST(parse_byte_tokens_hex_case_insensitive) {
    ByteBuffer bytes = CliParser::parse_byte_tokens("0XAB 0xcd");
    ASSERT_EQ(bytes.size(), 2u);
    ASSERT_EQ(bytes[0], 0xAB);
    ASSERT_EQ(bytes[1], 0xCD);
}

TEST(parse_byte_tokens_max_byte_value) {
    ByteBuffer bytes = CliParser::parse_byte_tokens("0xFF 255");
    ASSERT_EQ(bytes.size(), 2u);
    ASSERT_EQ(bytes[0], 0xFF);
    ASSERT_EQ(bytes[1], 255);
}

TEST(parse_byte_tokens_decimal_out_of_range_high_throws) {
    bool threw = false;
    try {
        CliParser::parse_byte_tokens("300");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT_TRUE(threw);
}

TEST(parse_byte_tokens_decimal_negative_throws) {
    bool threw = false;
    try {
        CliParser::parse_byte_tokens("-1");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT_TRUE(threw);
}

TEST(parse_byte_tokens_malformed_token_throws) {
    bool threw = false;
    try {
        CliParser::parse_byte_tokens("0x60 not_a_number 0x00");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT_TRUE(threw);
}

TEST(parse_byte_tokens_trailing_garbage_decimal_throws) {
    bool threw = false;
    try {
        CliParser::parse_byte_tokens("12junk");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT_TRUE(threw);
}

TEST(parse_byte_tokens_trailing_garbage_hex_throws) {
    bool threw = false;
    try {
        CliParser::parse_byte_tokens("0x60xyz");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT_TRUE(threw);
}

TEST(parse_byte_tokens_empty_string_throws) {
    bool threw = false;
    try {
        CliParser::parse_byte_tokens("");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT_TRUE(threw);
}

TEST(parse_byte_tokens_all_whitespace_throws) {
    bool threw = false;
    try {
        CliParser::parse_byte_tokens("   ");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    ASSERT_TRUE(threw);
}

// --- CLI accumulation ---

TEST(send_diag_command_multiple_options_accumulate_in_order) {
    std::vector<std::string> args = {
        "qlc",
        "--collect-log",
        "--cfg=mask.cfg",
        "--device=Test Device",
        "--duration=60",
        "--send-diag-command=0x00",
        "--send-diag-command=0x60 0x00 0x00",
        "--send-diag-command=0x75 96"
    };
    std::vector<char*> argv;
    for (auto& a : args) {
        argv.push_back(const_cast<char*>(a.c_str()));
    }

    CliOptions opts = CliParser::parse(static_cast<int>(argv.size()), argv.data());

    ASSERT_EQ(opts.send_diag_command_raw.size(), 3u);
    ASSERT_TRUE(opts.send_diag_command_raw[0] == "0x00");
    ASSERT_TRUE(opts.send_diag_command_raw[1] == "0x60 0x00 0x00");
    ASSERT_TRUE(opts.send_diag_command_raw[2] == "0x75 96");
}

int main() {
    std::cout << "CLI Parser Tests:\n";
    std::cout << "\nResults: " << tests_passed << " passed, "
              << tests_failed << " failed\n";
    return tests_failed > 0 ? 1 : 0;
}
