// Host test for the target transport (dfu_transport_radio.c) against a
// scripted radio and a fake DFU core. Each run() feeds frames into the real
// receive loop and leaves it when the script is exhausted.
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#include "bootloader.h"
#include "dfu.h"
#include "dfu_transport.h"
#include "gdfu_frame.h"
#include "gdfu_radio_hal.h"
#include "nrf_error.h"
#include "nrf_ficr.h"
#include "nrf_wdt.h"
#include "aes128.h"

#define TARGET 0xAABBCCDDu
#define SID 0x1122334455667788ULL

// ---- fake MCU ----------------------------------------------------------------
static NRF_FICR_Type s_ficr = { { TARGET, 0 } };
static NRF_POWER_Type s_power;
NRF_FICR_Type *NRF_FICR = &s_ficr;
static NRF_UICR_Type s_uicr;
NRF_UICR_Type *NRF_UICR = &s_uicr;
NRF_POWER_Type *NRF_POWER = &s_power;
static NRF_WDT_Type s_wdt;
NRF_WDT_Type *NRF_WDT = &s_wdt;
uint8_t g_bank0[16];
static uint32_t s_ms;
uint32_t board_millis(void) { return s_ms; }
void led_state(uint32_t state) { (void) state; }
bool bootloader_app_is_valid(void) { return false; }
void NVIC_SystemReset(void) { assert(!"reset"); }

// ---- fake DFU core -------------------------------------------------------------
static int s_writes;          // dfu_data_pkt_handle() calls
static uint32_t s_written;    // bytes handed to it
static int s_fail_write_at;   // 1-based call index that fails with NRF_ERROR_DATA_SIZE (0 = never)
uint32_t dfu_init(void) { return NRF_SUCCESS; }
void dfu_register_callback(dfu_callback_t cb) { (void) cb; }
uint32_t dfu_start_pkt_handle(dfu_update_packet_t *p) { (void) p; return NRF_SUCCESS; }
uint32_t dfu_init_pkt_handle(dfu_update_packet_t *p) { (void) p; return NRF_SUCCESS; }
uint32_t dfu_init_pkt_complete(void) { return NRF_SUCCESS; }
uint32_t dfu_data_pkt_handle(dfu_update_packet_t *p)
{
  s_writes++;
  if (s_writes == s_fail_write_at) return NRF_ERROR_DATA_SIZE;
  s_written += p->params.data_packet.packet_length * 4u;
  return NRF_SUCCESS;
}
uint32_t dfu_image_validate(void) { return NRF_SUCCESS; }
uint32_t dfu_image_activate(void) { return NRF_SUCCESS; }

// ---- fake radio -----------------------------------------------------------------
typedef struct { gdfu_frame_t f; bool fast; } sent_t;
static sent_t s_sent[32];
static int s_sent_count;
static uint8_t s_power_log[16];
static int s_power_count;
static gdfu_frame_t s_script[32];
static bool s_script_empty[32]; // a receive window that ends without a frame
static uint32_t s_script_ms[32]; // time until the frame arrives; 0 = 5 ms
static int s_script_len, s_script_pos;
static jmp_buf s_exit;
static uint32_t s_beacon_ms[32];
static int s_beacon_count;

int gdfu_radio_init(void) { return 0; }
int gdfu_radio_set_tx_power(uint8_t dbm)
{
  assert(s_power_count < 16);
  s_power_log[s_power_count++] = dbm;
  return 0;
}
void gdfu_radio_sleep(void) {}
int gdfu_radio_send_ex(const uint8_t *buf, size_t len, uint32_t timeout_ms, bool fast)
{
  (void) timeout_ms;
  gdfu_frame_t f;
  assert(gdfu_frame_decode(buf, len, &f));
  if (f.type == GDFU_PKT_BEACON)
  {
    assert(s_beacon_count < 32);
    s_beacon_ms[s_beacon_count++] = s_ms;
    return 0;
  }
  assert(s_sent_count < 32);
  s_sent[s_sent_count].f = f;
  s_sent[s_sent_count++].fast = fast;
  return 0;
}
int gdfu_radio_send(const uint8_t *buf, size_t len, uint32_t timeout_ms) { return gdfu_radio_send_ex(buf, len, timeout_ms, false); }
int gdfu_radio_recv(uint8_t *buf, size_t cap, size_t *out_len, uint32_t timeout_ms)
{
  assert(timeout_ms > 0u && timeout_ms <= GDFU_BEACON_INTERVAL_MS);
  if (s_script_pos >= s_script_len) longjmp(s_exit, 1);
  int const i = s_script_pos++;
  if (s_script_empty[i])
  {
    s_ms += timeout_ms;
    *out_len = 0;
    return -1;
  }
  s_ms += s_script_ms[i] ? s_script_ms[i] : 5u;
  assert(gdfu_frame_encode(&s_script[i], buf, cap, out_len));
  return 0;
}

// ---- script helpers ------------------------------------------------------------
static void reset(void)
{
  s_beacon_count = s_sent_count = s_power_count = s_script_len = s_script_pos = 0;
  s_writes = 0;
  s_written = 0;
  s_fail_write_at = 0;
  memset(s_script_empty, 0, sizeof(s_script_empty));
  memset(s_script_ms, 0, sizeof(s_script_ms));
}

static gdfu_frame_t *push(gdfu_packet_type_t type, uint64_t sid, uint32_t seq, uint32_t offset, uint8_t flags,
                          const uint8_t *payload, uint16_t len)
{
  assert(s_script_len < 32);
  gdfu_frame_t *f = &s_script[s_script_len++];
  memset(f, 0, sizeof(*f));
  f->type = type;
  f->profile = GDFU_PROFILE;
  f->flags = flags;
  f->target_id = TARGET;
  f->session_id = sid;
  f->sequence = seq;
  f->offset = offset;
  f->length = len;
  if (len) memcpy(f->payload, payload, len);
  return f;
}
static void push_empty(void) { assert(s_script_len < 32); s_script_empty[s_script_len++] = true; }
static void push_start(uint32_t seq)
{
  uint8_t pkt[16] = { DFU_UPDATE_APP, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00, 0x10, 0, 0 };
  push(GDFU_PKT_START, SID, seq, 0, 0, pkt, sizeof(pkt));
}
static void push_power(uint32_t seq, uint8_t dbm, int caps) // caps < 0: 1-byte legacy frame
{
  uint8_t p[2] = { dbm, (uint8_t) caps };
  push(GDFU_PKT_SET_TX_POWER, SID, seq, 0, 0, p, caps < 0 ? 1u : 2u);
}
static void push_data(uint32_t seq, uint32_t offset, uint16_t len, bool more)
{
  uint8_t p[GDFU_MAX_PAYLOAD];
  memset(p, (int) seq, sizeof(p));
  push(GDFU_PKT_DATA, SID, seq, offset, more ? GDFU_FLAG_MORE : 0u, p, len);
}

// Runs the real transport loop over the script. The loop never returns on its
// own (FINISH resets the MCU), so the empty script jumps out.
static void run(void)
{
  if (setjmp(s_exit) == 0) (void) dfu_transport_radio_update_start();
}

static const sent_t *reply(int i) { assert(i < s_sent_count); return &s_sent[i]; }
static void expect_ack(int i, uint32_t seq, uint32_t offset, bool fast)
{
  const sent_t *s = reply(i);
  assert(s->f.type == GDFU_PKT_ACK && s->f.sequence == seq && s->f.offset == offset && s->f.session_id == SID);
  assert(s->fast == fast);
}
static void expect_nack(int i, uint32_t seq, gdfu_nack_code_t code)
{
  const sent_t *s = reply(i);
  assert(s->f.type == GDFU_PKT_NACK && s->f.sequence == seq && s->f.offset == (uint32_t) code);
}

// START + SET_TX_POWER; caps < 0 keeps the old link.
static void bring_up(int caps)
{
  push_start(0);
  push_power(1, 14, caps);
}
static void check_bring_up(int caps)
{
  expect_ack(0, 0, 0, false);
  expect_ack(1, 1, 0, false);
  assert(s_power_count >= 1 && s_power_log[0] == 14);
  if (caps >= 0)
  {
    assert(reply(1)->f.length == 1 && reply(1)->f.payload[0] == (uint8_t)(caps & GDFU_CAP_FAST_LINK));
  }
  else
  {
    assert(reply(1)->f.length == 0);
  }
}

// ---- tests ----------------------------------------------------------------------
static void test_legacy_stop_and_wait(void)
{
  reset();
  bring_up(-1);
  push_data(2, 0, 14, false);     // init packet
  push_data(3, 14, 192, false);
  push_data(3, 14, 192, false);   // retry of the same frame: no second write
  push_data(4, 300, 192, false);  // wrong offset
  push_data(5, 206, 192, true);   // MORE from a legacy peer is ignored: still an ACK
  run();
  check_bring_up(-1);
  expect_ack(2, 2, 14, false);
  expect_ack(3, 3, 206, false);
  expect_ack(4, 3, 206, false);
  expect_nack(5, 4, GDFU_NACK_SEQUENCE);
  expect_ack(6, 5, 398, false);
  assert(s_sent_count == 7);
  assert(s_writes == 2 && s_written == 384);
}

static void test_capability_echo(void)
{
  // Offer without the fast bit: echo 0, old link stays.
  reset();
  bring_up(0);
  push_data(2, 0, 14, false);
  push_data(3, 14, 192, true);
  run();
  check_bring_up(0);
  expect_ack(2, 2, 14, false);
  expect_ack(3, 3, 206, false);
  assert(s_sent_count == 4);

  // Offer with the fast bit: echoed on an old-timing ACK, DATA replies then fast.
  reset();
  bring_up(GDFU_CAP_FAST_LINK);
  push_data(2, 0, 14, false);
  run();
  check_bring_up(GDFU_CAP_FAST_LINK);
  expect_ack(2, 2, 14, true);
}

static void test_fast_burst_one_ack(void)
{
  reset();
  bring_up(GDFU_CAP_FAST_LINK);
  push_data(2, 0, 14, false);
  for (int i = 0; i < 4; ++i) push_data(3 + (uint32_t) i, 14 + 192u * (uint32_t) i, 192, i < 3);
  push_data(6, 14 + 192u * 3, 192, false); // retried burst end: same ACK, nothing written
  run();
  check_bring_up(GDFU_CAP_FAST_LINK);
  expect_ack(2, 2, 14, true);
  expect_ack(3, 6, 14 + 4 * 192, true);
  expect_ack(4, 6, 14 + 4 * 192, true);
  assert(s_sent_count == 5);
  assert(s_writes == 4 && s_written == 4 * 192);
}

static void test_fast_lost_frame_recovers_from_confirmed_offset(void)
{
  reset();
  bring_up(GDFU_CAP_FAST_LINK);
  push_data(2, 0, 14, false);
  push_data(3, 14, 192, true);
  push_data(4, 14 + 192, 192, true);
  // Frame 5 (offset 398) was lost; frame 6 ends the burst.
  push_data(6, 14 + 3 * 192, 192, false);
  // Proxy resends from the confirmed offset.
  push_data(7, 14 + 2 * 192, 192, true);
  push_data(8, 14 + 3 * 192, 192, false);
  run();
  expect_ack(2, 2, 14, true);
  expect_ack(3, 6, 14 + 2 * 192, true); // confirmed offset, not a terminal NACK
  expect_ack(4, 8, 14 + 4 * 192, true);
  assert(s_sent_count == 5);
  assert(s_writes == 4 && s_written == 4 * 192);
}

// Issue #46: a flash failure on a MORE frame is answered on the burst's last
// frame with the original error; the rest of the burst is not written.
static void test_fast_mid_burst_flash_failure_keeps_its_error(void)
{
  reset();
  bring_up(GDFU_CAP_FAST_LINK);
  push_data(2, 0, 14, false);
  for (int i = 0; i < 4; ++i) push_data(3 + (uint32_t) i, 14 + 192u * (uint32_t) i, 192, i < 3);
  push_data(7, 14 + 4 * 192, 192, false); // after recovery: the session is gone
  s_fail_write_at = 2;                    // frame 4 (second DATA write) fails
  run();
  expect_ack(2, 2, 14, true);
  expect_nack(3, 6, GDFU_NACK_FLASH);
  expect_nack(4, 7, GDFU_NACK_SESSION);
  assert(s_sent_count == 5);
  assert(s_writes == 2 && s_written == 192); // frames 5 and 6 never reached flash
  assert(s_power_log[s_power_count - 1] == GDFU_DEFAULT_TX_POWER_DBM); // recovery restored power

  // Burst end lost: the proxy's lone resend of it still gets the latched error.
  reset();
  bring_up(GDFU_CAP_FAST_LINK);
  push_data(2, 0, 14, false);
  push_data(3, 14, 192, true);
  push_data(4, 14 + 192, 192, true);
  push_data(5, 14 + 2 * 192, 192, false); // resend, alone
  s_fail_write_at = 1;
  run();
  expect_nack(3, 5, GDFU_NACK_FLASH);
  assert(s_sent_count == 4 && s_writes == 1);

  // Old link: a failed frame is answered at once, as before.
  reset();
  bring_up(-1);
  push_data(2, 0, 14, false);
  push_data(3, 14, 192, false);
  s_fail_write_at = 1;
  run();
  expect_nack(3, 3, GDFU_NACK_FLASH);
  assert(s_sent_count == 4);
}

static void test_abort_and_fresh_session_reset_fast_state(void)
{
  reset();
  bring_up(GDFU_CAP_FAST_LINK);
  push(GDFU_PKT_ABORT, SID, 2, 0, 0, NULL, 0);
  push_start(0);                 // new session: fast link off until agreed again
  push_data(1, 0, 14, true);     // MORE without agreement: answered, old timing
  run();
  check_bring_up(GDFU_CAP_FAST_LINK);
  expect_ack(2, 2, 0, false);
  assert(s_power_log[s_power_count - 1] == GDFU_DEFAULT_TX_POWER_DBM);
  expect_ack(3, 0, 0, false);
  expect_ack(4, 1, 14, false);
  assert(s_sent_count == 5);

  // Idle timeout recovers the session; later traffic gets a session NACK.
  reset();
  bring_up(GDFU_CAP_FAST_LINK);
  for (int i = 0; i < (int) (GDFU_SESSION_TIMEOUT_MS / GDFU_DATA_ACK_TIMEOUT_MS); ++i) push_empty();
  push_data(2, 0, 14, false);
  run();
  expect_nack(2, 2, GDFU_NACK_SESSION);
  assert(s_sent_count == 3);
}

// Issue #77: the idle timeout is time without a frame of this session, not a
// count of receive windows.
static void push_foreign(void) { push(GDFU_PKT_DATA, SID, 0, 0, 0, NULL, 0)->target_id = TARGET + 1u; }
static void test_foreign_traffic_does_not_end_a_session_early(void)
{
  reset();
  s_ms = UINT32_MAX - 1000u; // the clock wraps during the session
  bring_up(-1);
  for (int i = 0; i < 20; ++i) push_foreign(); // 5 ms each
  push_data(2, 0, 14, false);
  run();
  expect_ack(2, 2, 14, false);
  assert(s_sent_count == 3);
}

static void test_session_ends_after_the_timeout_with_foreign_traffic(void)
{
  int const windows = (int) (GDFU_SESSION_TIMEOUT_MS / GDFU_DATA_ACK_TIMEOUT_MS);
  // One foreign frame between the empty windows does not keep the session open.
  reset();
  bring_up(-1);
  for (int i = 0; i < windows; ++i)
  {
    if (i == 5) push_foreign();
    push_empty();
  }
  push_data(2, 0, 14, false);
  run();
  expect_nack(2, 2, GDFU_NACK_SESSION);
  assert(s_sent_count == 3 && s_beacon_count == 2); // entry, then after the timeout

  // A frame of this session that arrives in the window where the timeout
  // passes is processed, not discarded.
  reset();
  bring_up(-1);
  for (int i = 0; i < windows - 1; ++i) push_empty();
  for (int i = 0; i < (int) GDFU_DATA_ACK_TIMEOUT_MS / 500 - 1; ++i) { push_foreign(); s_script_ms[s_script_len - 1] = 500; }
  push_data(2, 0, 14, false);
  s_script_ms[s_script_len - 1] = 1000; // 1500 + 1000 ms: past 30 s
  run();
  expect_ack(2, 2, 14, false);
  assert(s_sent_count == 3);
}

// An application watchdog keeps running in the bootloader: every pass of the
// loop must feed all channels, while advertising and during a session.
static void test_feeds_running_watchdog(void)
{
  for (int started = 0; started <= 1; ++started)
  {
    reset();
    memset(&s_wdt, 0, sizeof(s_wdt));
    s_wdt.started = started != 0;
    push_empty();
    bring_up(-1);
    push_data(2, 0, 14, false);
    push_empty();
    run();
    // One pass per scripted window, plus the one that finds the script empty.
    for (int i = 0; i < 8; ++i) assert(s_wdt.feeds[i] == (started ? (uint32_t) s_script_len + 1u : 0u));
  }
}

// Issue #68: a received frame must neither trigger a BEACON nor delay the next one.
static void test_beacon_interval_ignores_received_frames(void)
{
  reset();
  s_ms = UINT32_MAX - 2000u; // the clock wraps inside the first interval
  uint32_t const t0 = s_ms;
  for (int n = 0; n < 2; ++n)
  {
    for (int i = 0; i < 3; ++i) push(GDFU_PKT_DATA, SID, 0, 0, 0, NULL, 0)->target_id = TARGET + 1u;
    push_empty();
  }
  push_start(0);
  push(GDFU_PKT_ABORT, SID, 1, 0, 0, NULL, 0);
  run();
  // Entry, two full intervals, then at once after the ABORT ends the session.
  uint32_t const expected[] = { 0, GDFU_BEACON_INTERVAL_MS, 2u * GDFU_BEACON_INTERVAL_MS, 2u * GDFU_BEACON_INTERVAL_MS + 10u };
  assert(s_beacon_count == 4);
  for (int i = 0; i < 4; ++i) assert(s_beacon_ms[i] - t0 == expected[i]);
}

int main(void)
{
  memset(&s_uicr, 0xFF, sizeof(s_uicr)); // no device key
  test_beacon_interval_ignores_received_frames();
  test_legacy_stop_and_wait();
  test_capability_echo();
  test_fast_burst_one_ack();
  test_fast_lost_frame_recovers_from_confirmed_offset();
  test_fast_mid_burst_flash_failure_keeps_its_error();
  test_abort_and_fresh_session_reset_fast_state();
  test_foreign_traffic_does_not_end_a_session_early();
  test_session_ends_after_the_timeout_with_foreign_traffic();
  test_feeds_running_watchdog();
  puts("dfu_transport_radio ok");
  return 0;
}
