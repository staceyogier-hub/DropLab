// Host unit tests for the console command parser (core/console_parser.h).
#include <unity.h>

#include "core/console_parser.h"

using namespace adis;

void setUp() {}
void tearDown() {}

static ConsoleCmd cmd(const char* line) { return parseConsoleLine(line).cmd; }

void test_simple_commands() {
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Help), static_cast<int>(cmd("help")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Status), static_cast<int>(cmd("status")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Role), static_cast<int>(cmd("role")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Selftest), static_cast<int>(cmd("selftest")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Arm), static_cast<int>(cmd("arm")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Disarm), static_cast<int>(cmd("disarm")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Mark), static_cast<int>(cmd("mark")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Ls), static_cast<int>(cmd("ls")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Version), static_cast<int>(cmd("version")));
}

void test_empty_and_unknown() {
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Empty), static_cast<int>(cmd("")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Empty), static_cast<int>(cmd("   ")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Unknown), static_cast<int>(cmd("frob")));
}

void test_id_and_dump_arguments() {
  ParsedCommand id = parseConsoleLine("id SLING-L2");
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Id), static_cast<int>(id.cmd));
  TEST_ASSERT_EQUAL_STRING("SLING-L2", id.text);

  ParsedCommand id_show = parseConsoleLine("id");  // no arg => show current
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Id), static_cast<int>(id_show.cmd));
  TEST_ASSERT_EQUAL_STRING("", id_show.text);

  ParsedCommand dump = parseConsoleLine("dump ADRLOG07.BIN");
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Dump), static_cast<int>(dump.cmd));
  TEST_ASSERT_EQUAL_STRING("ADRLOG07.BIN", dump.text);
}

void test_cal_subcommands() {
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::CalShow), static_cast<int>(cmd("cal")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::CalShow), static_cast<int>(cmd("cal show")));

  ParsedCommand z = parseConsoleLine("cal zero 3");
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::CalZero), static_cast<int>(z.cmd));
  TEST_ASSERT_EQUAL_INT(3, z.channel);

  ParsedCommand s = parseConsoleLine("cal set 2 0.000452");
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::CalSet), static_cast<int>(s.cmd));
  TEST_ASSERT_EQUAL_INT(2, s.channel);
  TEST_ASSERT_TRUE(s.has_value);
  TEST_ASSERT_FLOAT_WITHIN(1e-7, 0.000452f, s.value);

  // Missing arguments fall back to Unknown.
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Unknown), static_cast<int>(cmd("cal zero")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Unknown), static_cast<int>(cmd("cal set 2")));
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::Unknown), static_cast<int>(cmd("cal bogus")));
}

void test_extra_whitespace_tolerated() {
  ParsedCommand s = parseConsoleLine("  cal   set   1    0.0005  ");
  TEST_ASSERT_EQUAL(static_cast<int>(ConsoleCmd::CalSet), static_cast<int>(s.cmd));
  TEST_ASSERT_EQUAL_INT(1, s.channel);
  TEST_ASSERT_FLOAT_WITHIN(1e-7, 0.0005f, s.value);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_simple_commands);
  RUN_TEST(test_empty_and_unknown);
  RUN_TEST(test_id_and_dump_arguments);
  RUN_TEST(test_cal_subcommands);
  RUN_TEST(test_extra_whitespace_tolerated);
  return UNITY_END();
}
