// Host unit tests for adis binary log framing (crc16, frame/parse, header)
#include <unity.h>

#include <cstdint>
#include <cstring>

#include "core/logging.h"

using namespace adis;

void setUp() {}
void tearDown() {}

void test_crc16_ccitt_known_vector() {
  // CRC-16/CCITT-FALSE check value for ASCII "123456789" is 0x29B1.
  const std::uint8_t data[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  const std::uint16_t crc = crc16_ccitt(data, sizeof(data));
  TEST_ASSERT_EQUAL_HEX16(0x29B1, crc);
}

void test_frame_and_parse_roundtrip() {
  const std::uint8_t payload[] = {0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02};
  std::uint8_t buf[64];
  const std::size_t written = frameRecord(RecordType::Motion, payload,
                                          sizeof(payload), buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(sizeof(payload) + 4, written);

  RecordType type;
  const std::uint8_t* out_payload = nullptr;
  std::uint8_t out_len = 0;
  bool crc_ok = false;
  const std::size_t consumed =
      parseRecord(buf, written, &type, &out_payload, &out_len, &crc_ok);

  TEST_ASSERT_EQUAL_UINT32(written, consumed);
  TEST_ASSERT_EQUAL(static_cast<int>(RecordType::Motion),
                    static_cast<int>(type));
  TEST_ASSERT_EQUAL_UINT8(sizeof(payload), out_len);
  TEST_ASSERT_TRUE(crc_ok);
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(payload, out_payload, sizeof(payload)));
}

void test_parse_detects_corruption() {
  const std::uint8_t payload[] = {1, 2, 3, 4};
  std::uint8_t buf[32];
  const std::size_t written =
      frameRecord(RecordType::Status, payload, sizeof(payload), buf, sizeof(buf));
  buf[3] ^= 0xFF;  // flip a payload byte

  RecordType type;
  const std::uint8_t* out_payload = nullptr;
  std::uint8_t out_len = 0;
  bool crc_ok = true;
  parseRecord(buf, written, &type, &out_payload, &out_len, &crc_ok);
  TEST_ASSERT_FALSE(crc_ok);
}

void test_parse_needs_complete_record() {
  const std::uint8_t payload[] = {9, 9, 9, 9, 9};
  std::uint8_t buf[32];
  const std::size_t written =
      frameRecord(RecordType::Gnss, payload, sizeof(payload), buf, sizeof(buf));
  RecordType type;
  const std::uint8_t* out_payload = nullptr;
  std::uint8_t out_len = 0;
  bool crc_ok = false;
  TEST_ASSERT_EQUAL_UINT32(
      0, parseRecord(buf, written - 1, &type, &out_payload, &out_len, &crc_ok));
}

void test_frame_rejects_small_buffer() {
  const std::uint8_t payload[] = {1, 2, 3};
  std::uint8_t tiny[4];  // need 3 + 4 = 7
  TEST_ASSERT_EQUAL_UINT32(
      0, frameRecord(RecordType::Motion, payload, sizeof(payload), tiny,
                     sizeof(tiny)));
}

void test_file_header_serialises() {
  FileHeader h;
  std::strncpy(h.node_id, "CANOPY", sizeof(h.node_id) - 1);
  h.role = 2;
  h.sample_rate_hz = 2000;
  h.timebase_source = 3;
  h.start_utc = 1234567.5;
  h.timebase_est_error_s = 1e-6;

  std::uint8_t buf[sizeof(FileHeader)];
  const std::size_t n = serialiseFileHeader(h, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_UINT32(sizeof(FileHeader), n);

  FileHeader back;
  std::memcpy(&back, buf, sizeof(FileHeader));
  TEST_ASSERT_EQUAL_UINT32(kLogMagic, back.magic);
  TEST_ASSERT_EQUAL_UINT16(kLogVersion, back.version);
  TEST_ASSERT_EQUAL_UINT32(2000, back.sample_rate_hz);
  TEST_ASSERT_EQUAL_INT(0, std::strcmp(back.node_id, "CANOPY"));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_crc16_ccitt_known_vector);
  RUN_TEST(test_frame_and_parse_roundtrip);
  RUN_TEST(test_parse_detects_corruption);
  RUN_TEST(test_parse_needs_complete_record);
  RUN_TEST(test_frame_rejects_small_buffer);
  RUN_TEST(test_file_header_serialises);
  return UNITY_END();
}
