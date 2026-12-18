#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "gdfu_frame.h"
// Generated from tests/test-vectors.json by tests/vectors.py.
#include "gdfu_test_vectors.h"

static void check_vector(const gdfu_test_vector_t *v)
{
  gdfu_frame_t frame;
  bool decoded = gdfu_frame_decode(v->raw, v->raw_len, &frame);
  if (decoded != v->valid) {
    printf("FAIL: %s: decode returned %d, want %d\n", v->name, decoded, v->valid);
    assert(0);
  }
  if (!v->valid) {
    return;
  }

  assert(frame.type == v->type);
  assert(frame.profile == v->profile);
  assert(frame.flags == v->flags);
  assert(frame.target_id == v->target_id);
  assert(frame.session_id == v->session_id);
  assert(frame.sequence == v->sequence);
  assert(frame.offset == v->offset);
  assert(frame.length == v->payload_len);
  assert(memcmp(frame.payload, v->payload, v->payload_len) == 0);

  uint8_t out_buf[GDFU_MAX_FRAME_SIZE];
  size_t out_len = 0;
  assert(gdfu_frame_encode(&frame, out_buf, sizeof(out_buf), &out_len));
  assert(out_len == v->raw_len);
  assert(memcmp(out_buf, v->raw, v->raw_len) == 0);
}

int main(void)
{
  for (size_t i = 0; i < GDFU_TEST_VECTOR_COUNT; ++i) {
    check_vector(&gdfu_test_vectors[i]);
  }

  gdfu_frame_t frame;
  uint8_t out_buf[GDFU_MAX_FRAME_SIZE];
  size_t out_len = 0;
  gdfu_frame_t power = {
    .type = GDFU_PKT_SET_TX_POWER,
    .profile = GDFU_PROFILE_433,
    .target_id = 0x01020304u,
    .session_id = 1u,
    .sequence = 1u,
    .length = 1u,
    .payload = { 22u },
  };
  assert(gdfu_frame_encode(&power, out_buf, sizeof(out_buf), &out_len));
  assert(gdfu_frame_decode(out_buf, out_len, &frame));
  assert(frame.type == GDFU_PKT_SET_TX_POWER);
  assert(frame.length == 1u && frame.payload[0] == 22u);

  return 0;
}
