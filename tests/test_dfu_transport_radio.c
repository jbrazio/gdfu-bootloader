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
#include "gdfu_auth.h"
#include "gdfu_test_vectors.h"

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
uint8_t g_bank0[4096];
static uint32_t s_ms;
uint32_t board_millis(void) { return s_ms; }
void led_state(uint32_t state) { (void) state; }
static bool s_app_valid;
bool bootloader_app_is_valid(void) { return s_app_valid; }
static bool s_reset_expected, s_reset;
static jmp_buf s_exit;
void NVIC_SystemReset(void)
{
  assert(s_reset_expected);
  s_reset = true;
  longjmp(s_exit, 1);
}
// Challenges: the vector's first, then others that never repeat.
static int s_challenges;
void gdfu_port_random(uint8_t *out, size_t len)
{
  assert(len == GDFU_AUTH_CHALLENGE_LEN);
  memcpy(out, auth_vector_challenge, len);
  out[0] ^= (uint8_t) s_challenges++;
}

// ---- fake DFU core -------------------------------------------------------------
static int s_writes;          // dfu_data_pkt_handle() calls
static uint32_t s_written;    // bytes handed to it
static int s_fail_write_at;   // 1-based call index that fails with NRF_ERROR_DATA_SIZE (0 = never)
static int s_inits, s_starts;     // dfu_init() and dfu_start_pkt_handle() calls: the second erases
static uint8_t s_init_packet[GDFU_MAX_PAYLOAD];
uint32_t dfu_init(void) { s_inits++; return NRF_SUCCESS; }
void dfu_register_callback(dfu_callback_t cb) { (void) cb; }
uint32_t dfu_start_pkt_handle(dfu_update_packet_t *p) { (void) p; s_starts++; return NRF_SUCCESS; }
uint32_t dfu_init_pkt_handle(dfu_update_packet_t *p)
{
  memcpy(s_init_packet, p->params.data_packet.p_data_packet, p->params.data_packet.packet_length * 4u);
  return NRF_SUCCESS;
}
uint32_t dfu_init_pkt_complete(void) { return NRF_SUCCESS; }
uint32_t dfu_data_pkt_handle(dfu_update_packet_t *p)
{
  s_writes++;
  if (s_writes == s_fail_write_at) return NRF_ERROR_DATA_SIZE;
  uint32_t const len = p->params.data_packet.packet_length * 4u;
  if (s_written + len <= sizeof(g_bank0)) memcpy(&g_bank0[s_written], p->params.data_packet.p_data_packet, len);
  s_written += len;
  return NRF_SUCCESS;
}
uint32_t dfu_image_validate(void) { return NRF_SUCCESS; }
uint32_t dfu_image_activate(void) { return NRF_SUCCESS; }

// ---- fake radio -----------------------------------------------------------------
typedef struct { gdfu_frame_t f; bool fast; } sent_t;
static sent_t s_sent[256];
static int s_sent_count;
static uint8_t s_power_log[16];
static int s_power_count;
static gdfu_frame_t s_script[256];
static bool s_script_empty[256]; // a receive window that ends without a frame
static uint32_t s_script_ms[256]; // time until the frame arrives; 0 = 5 ms
static int s_script_len, s_script_pos;
static uint32_t s_beacon_ms[256];
static int s_beacon_count;
static gdfu_frame_t s_beacon; // the last one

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
    assert(s_beacon_count < 256);
    s_beacon_ms[s_beacon_count++] = s_ms;
    s_beacon = f;
    return 0;
  }
  assert(s_sent_count < 256);
  s_sent[s_sent_count].f = f;
  s_sent[s_sent_count++].fast = fast;
  return 0;
}
int gdfu_radio_send(const uint8_t *buf, size_t len, uint32_t timeout_ms) { return gdfu_radio_send_ex(buf, len, timeout_ms, false); }
int gdfu_radio_recv(uint8_t *buf, size_t cap, size_t *out_len, uint32_t timeout_ms)
{
  bool const after_finish = s_script_len > 0 && s_script[s_script_len - 1].type == GDFU_PKT_FINISH && s_script_pos >= s_script_len && s_reset_expected;
  assert(timeout_ms > 0u && timeout_ms <= (after_finish ? GDFU_FINISH_ACK_WINDOW_MS : GDFU_BEACON_INTERVAL_MS));
  if (after_finish && timeout_ms > GDFU_BEACON_INTERVAL_MS) // re-ACK window of an accepted FINISH
  {
    s_ms += timeout_ms;
    *out_len = 0;
    return -1;
  }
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
  s_inits = s_starts = s_challenges = 0;
  s_app_valid = s_reset_expected = s_reset = false;
  memset(s_script_empty, 0, sizeof(s_script_empty));
  memset(s_script_ms, 0, sizeof(s_script_ms));
}

static gdfu_frame_t *push(gdfu_packet_type_t type, uint64_t sid, uint32_t seq, uint32_t offset, uint8_t flags,
                          const uint8_t *payload, uint16_t len)
{
  assert(s_script_len < 256);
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
static void push_empty(void) { assert(s_script_len < 256); s_script_empty[s_script_len++] = true; }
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
// A START refused before the erase leaves the application intact, so the target
// still returns to it after 10 idle minutes. An accepted one never does.
static void test_only_an_accepted_start_stops_the_idle_return(void)
{
  for (int kind = 0; kind < 4; ++kind)
  {
    reset();
    s_app_valid = true;
    s_reset_expected = kind != 3;
    s_power.GPREGRET = 0;
    push_start(0);
    if (kind == 0) s_script[0].payload[0] = DFU_UPDATE_BL;                              // _nosd package
    if (kind == 1) s_script[0].payload[15] = 0xFF;                                      // image too large
    if (kind == 2) s_script[0].profile = (gdfu_profile_id_t)(GDFU_PROFILE + 1); // another band
    if (kind == 3) push(GDFU_PKT_ABORT, SID, 1, 0, 0, NULL, 0);                         // accepted, then aborted
    for (int i = 0; i < 125; ++i) push_empty();
    run();
    if (kind == 3) expect_ack(0, 0, 0, false);
    else expect_nack(0, 0, kind == 2 ? GDFU_NACK_PROFILE : GDFU_NACK_IMAGE_META);
    assert(s_starts == (kind == 3));
    assert(s_reset == (kind != 3) && s_power.GPREGRET == (kind != 3 ? DFU_MAGIC_SKIP : 0));
  }
}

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

// ---- authenticated transfer (docs/PROTOCOL_AUTH.md) -------------------------------
// The scripts above run without a key. These run on a target with the key and
// target ID of the shared vectors.
#define SEALED_START_LEN 36u
static uint8_t s_nonce[GDFU_AUTH_NONCE_LEN];
static gdfu_auth_keys_t s_keys; // the app's side

static void put_key(int slot, const uint8_t *key, bool damaged)
{
  uint8_t fingerprint[4];
  gdfu_auth_fingerprint(key, fingerprint);
  if (damaged) fingerprint[0] ^= 1u;
  memcpy(&s_uicr.CUSTOMER[slot * 5], key, 16);
  memcpy(&s_uicr.CUSTOMER[slot * 5 + 4], fingerprint, 4);
}
static void keyed_reset(void)
{
  reset();
  memset(&s_uicr, 0xFF, sizeof(s_uicr));
  put_key(0, auth_vector_key, false);
  s_ficr.DEVICEADDR[0] = GDFU_AUTH_TARGET_ID;
  memset(g_bank0, 0, sizeof(g_bank0));
}
static void unkeyed_reset(void)
{
  reset();
  memset(&s_uicr, 0xFF, sizeof(s_uicr));
  s_ficr.DEVICEADDR[0] = TARGET;
  memset(g_bank0, 0, sizeof(g_bank0));
}
static gdfu_frame_t *kpush(gdfu_packet_type_t type, uint32_t seq, uint32_t offset, const uint8_t *payload, uint16_t len)
{
  gdfu_frame_t *f = push(type, SID, seq, offset, 0, payload, len);
  f->target_id = GDFU_AUTH_TARGET_ID;
  return f;
}
static void put_le32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i)); }
static void seal_tag(uint8_t type, uint32_t offset, uint8_t *payload, size_t body)
{
  uint8_t msg[5 + GDFU_MAX_PAYLOAD] = { type, (uint8_t)(offset >> 24), (uint8_t)(offset >> 16), (uint8_t)(offset >> 8), (uint8_t) offset };
  uint8_t mac[16];
  memcpy(&msg[5], payload, body);
  gdfu_auth_cmac(s_keys.mac, msg, 5u + body, mac);
  memcpy(&payload[body], mac, GDFU_AUTH_TAG_LEN);
}
// Seals a START for the n-th challenge of this run.
static void seal_start(uint8_t *out, int challenge_no, uint8_t mode, uint32_t sd, uint32_t bl, uint32_t app, uint8_t flags)
{
  uint8_t challenge[16];
  memcpy(challenge, auth_vector_challenge, 16);
  challenge[0] ^= (uint8_t) challenge_no;
  memcpy(s_nonce, auth_vector_app_nonce, sizeof(s_nonce));
  gdfu_auth_derive(auth_vector_key, challenge, s_nonce, GDFU_AUTH_TARGET_ID, &s_keys);
  memset(out, 0, SEALED_START_LEN);
  out[0] = mode;
  put_le32(&out[4], sd);
  put_le32(&out[8], bl);
  put_le32(&out[12], app);
  out[16] = flags;
  memcpy(&out[20], s_nonce, sizeof(s_nonce));
  seal_tag(GDFU_PKT_START, 0, out, 28);
}
static gdfu_frame_t *push_sealed_start(int challenge_no, uint32_t app)
{
  uint8_t p[SEALED_START_LEN];
  seal_start(p, challenge_no, DFU_UPDATE_APP, 0, 0, app, 0);
  return kpush(GDFU_PKT_START, 0, 0, p, sizeof(p));
}
static gdfu_frame_t *push_sealed(uint32_t seq, uint32_t offset, const uint8_t *plain, uint16_t len, bool more)
{
  uint8_t p[GDFU_MAX_PAYLOAD];
  memcpy(p, plain, len);
  gdfu_auth_crypt(&s_keys, offset, p, len);
  seal_tag(GDFU_PKT_DATA, offset, p, len);
  gdfu_frame_t *f = kpush(GDFU_PKT_DATA, seq, offset, p, (uint16_t)(len + GDFU_AUTH_TAG_LEN));
  if (more) f->flags = GDFU_FLAG_MORE;
  return f;
}
static const uint8_t s_init[14] = { 0x52 };
static void push_empties(int n) { while (n-- > 0) push_empty(); }
static void expect_refused(int i) // NACK 16 and nothing touched so far
{
  expect_nack(i, reply(i)->f.sequence, GDFU_NACK_AUTH);
  assert(s_inits == 0 && s_starts == 0);
}

static void test_auth_vector_session_writes_plain_bytes(void)
{
  static uint8_t image[4096];
  for (size_t i = 0; i < sizeof(image); ++i) image[i] = (uint8_t)(i * 7u);
  memcpy(image, auth_vector_data1_plain, sizeof(auth_vector_data1_plain));

  keyed_reset();
  uint8_t rebuilt[SEALED_START_LEN];
  seal_start(rebuilt, 0, DFU_UPDATE_APP, 0, 0, sizeof(image), 0);
  assert(memcmp(rebuilt, auth_vector_start_payload, sizeof(rebuilt)) == 0);
  kpush(GDFU_PKT_START, 0, 0, auth_vector_start_payload, sizeof(auth_vector_start_payload));
  kpush(GDFU_PKT_START, 0, 0, auth_vector_start_payload, sizeof(auth_vector_start_payload)); // our ACK was lost
  kpush(GDFU_PKT_DATA, 1, GDFU_AUTH_DATA0_OFFSET, auth_vector_data0_payload, sizeof(auth_vector_data0_payload));
  kpush(GDFU_PKT_DATA, 2, GDFU_AUTH_DATA1_OFFSET, auth_vector_data1_payload, sizeof(auth_vector_data1_payload));
  kpush(GDFU_PKT_DATA, 2, GDFU_AUTH_DATA1_OFFSET, auth_vector_data1_payload, sizeof(auth_vector_data1_payload)); // retry: no second write
  uint32_t seq = 3, offset = GDFU_AUTH_DATA1_OFFSET + sizeof(auth_vector_data1_payload);
  for (uint32_t at = sizeof(auth_vector_data1_plain); at < sizeof(image);)
  {
    uint16_t const n = (uint16_t)(sizeof(image) - at < GDFU_AUTH_MAX_PLAIN ? sizeof(image) - at : GDFU_AUTH_MAX_PLAIN);
    push_sealed(seq++, offset, &image[at], n, false);
    at += n;
    offset += n + GDFU_AUTH_TAG_LEN;
  }
  kpush(GDFU_PKT_FINISH, seq, offset, NULL, 0);
  s_reset_expected = true;
  run();

  assert(s_inits == 1 && s_starts == 1);
  expect_ack(0, 0, 0, false);
  expect_ack(1, 0, 0, false);
  expect_ack(2, 1, GDFU_AUTH_DATA1_OFFSET, false);
  expect_ack(3, 2, GDFU_AUTH_DATA1_OFFSET + sizeof(auth_vector_data1_payload), false);
  expect_ack(4, 2, GDFU_AUTH_DATA1_OFFSET + sizeof(auth_vector_data1_payload), false);
  expect_ack(s_sent_count - 1, seq, offset, false);
  assert(memcmp(s_init_packet, auth_vector_data0_plain, sizeof(auth_vector_data0_plain)) == 0);
  assert(s_written == sizeof(image) && memcmp(g_bank0, image, sizeof(image)) == 0);
}

static void test_auth_beacon(void)
{
  // Same 22 bytes as the vector, but for the board ID of this build.
  keyed_reset();
  run();
  assert(s_beacon_count == 1 && s_beacon.length == sizeof(auth_vector_beacon_payload));
  assert(s_beacon.payload[0] == GDFU_BOARD_ID);
  assert(memcmp(&s_beacon.payload[1], &auth_vector_beacon_payload[1], sizeof(auth_vector_beacon_payload) - 1u) == 0);

  // 60 s of advertising: the beacon at 60 s has the next challenge.
  keyed_reset();
  push_empties(11);
  run();
  assert(s_beacon_count == 12 && s_beacon.payload[2] == auth_vector_challenge[0]);
  keyed_reset();
  push_empties(12);
  run();
  assert(s_beacon_count == 13 && s_beacon.payload[2] == (auth_vector_challenge[0] ^ 1u) && s_challenges == 2);
}

static void test_auth_changed_byte_is_refused(void)
{
  uint8_t p[GDFU_MAX_PAYLOAD];
  // START: each changed byte gives NACK 16 and touches nothing; the original still opens the session.
  keyed_reset();
  for (size_t i = 0; i < SEALED_START_LEN; ++i)
  {
    memcpy(p, auth_vector_start_payload, SEALED_START_LEN);
    p[i] ^= (uint8_t)(1u << (i % 8u));
    kpush(GDFU_PKT_START, (uint32_t) i, 0, p, SEALED_START_LEN);
  }
  run();
  assert(s_sent_count == (int) SEALED_START_LEN && s_beacon_count == 1);
  for (int i = 0; i < s_sent_count; ++i) expect_refused(i);

  // DATA: each changed byte is dropped in silence and the session state stays the same.
  keyed_reset();
  kpush(GDFU_PKT_START, 0, 0, auth_vector_start_payload, sizeof(auth_vector_start_payload));
  for (size_t i = 0; i < sizeof(auth_vector_data0_payload); ++i)
  {
    memcpy(p, auth_vector_data0_payload, sizeof(auth_vector_data0_payload));
    p[i] ^= 0x80u;
    kpush(GDFU_PKT_DATA, 1, 0, p, sizeof(auth_vector_data0_payload));
  }
  kpush(GDFU_PKT_DATA, 1, 0, auth_vector_data0_payload, sizeof(auth_vector_data0_payload));
  for (size_t i = 0; i < sizeof(auth_vector_data1_payload); ++i)
  {
    memcpy(p, auth_vector_data1_payload, sizeof(auth_vector_data1_payload));
    p[i] ^= 0x01u;
    kpush(GDFU_PKT_DATA, 2, GDFU_AUTH_DATA1_OFFSET, p, sizeof(auth_vector_data1_payload));
  }
  // Too short for a tag and a byte; valid bytes at another offset.
  kpush(GDFU_PKT_DATA, 2, GDFU_AUTH_DATA1_OFFSET, auth_vector_data1_payload, GDFU_AUTH_TAG_LEN);
  kpush(GDFU_PKT_DATA, 2, GDFU_AUTH_DATA1_OFFSET, auth_vector_data0_payload, sizeof(auth_vector_data0_payload));
  kpush(GDFU_PKT_DATA, 2, GDFU_AUTH_DATA1_OFFSET, auth_vector_data1_payload, sizeof(auth_vector_data1_payload));
  run();
  expect_ack(0, 0, 0, false);
  expect_ack(1, 1, 22, false);
  expect_ack(2, 2, 50, false);
  assert(s_sent_count == 3 && s_writes == 1 && s_written == sizeof(auth_vector_data1_plain));
  assert(memcmp(g_bank0, auth_vector_data1_plain, sizeof(auth_vector_data1_plain)) == 0);
}

static void test_auth_unwanted_start_touches_nothing(void)
{
  uint8_t p[SEALED_START_LEN];
  keyed_reset();
  push_start(0); // released app: plain 16 bytes
  s_script[0].target_id = GDFU_AUTH_TARGET_ID;
  kpush(GDFU_PKT_START, 1, 0, NULL, 0);
  push_sealed_start(5, 4096)->sequence = 2;                                 // another challenge
  push_sealed_start(0, 4096)->session_id = 0u;                              // header fields the tag does not cover
  push_sealed_start(0, 4096)->profile = (gdfu_profile_id_t)(GDFU_PROFILE + 1);
  seal_start(p, 0, DFU_UPDATE_APP, 0, 0, 4096, 0x02);                       // unknown flag, valid tag
  kpush(GDFU_PKT_START, 5, 0, p, sizeof(p));
  seal_start(p, 0, DFU_UPDATE_APP, 0, 0, 4096, 0);
  p[18] = 1;                                                                // reserved byte, valid tag
  seal_tag(GDFU_PKT_START, 0, p, 28);
  kpush(GDFU_PKT_START, 6, 0, p, sizeof(p));
  seal_start(p, 0, DFU_UPDATE_BL, 0, 64, 0, 0);                             // bad metadata, bad tag: not NACK 8
  p[35] ^= 1u;
  kpush(GDFU_PKT_START, 7, 0, p, sizeof(p));
  run();
  assert(s_sent_count == 8 && s_beacon_count == 1);
  for (int i = 0; i < 8; ++i) expect_refused(i);

  // Bad metadata with a valid tag: NACK 8 before the erase, as without a key.
  keyed_reset();
  seal_start(p, 0, DFU_UPDATE_BL, 0, 64, 0, 0);
  kpush(GDFU_PKT_START, 0, 0, p, sizeof(p));
  run();
  expect_nack(0, 0, GDFU_NACK_IMAGE_META);
  assert(s_starts == 0);

  // Refused STARTs do not stop the 10-minute return to the application.
  keyed_reset();
  s_app_valid = s_reset_expected = true;
  for (int i = 0; i < 125; ++i)
  {
    push_empty();
    if (i % 10 == 0) push_sealed_start(200, 4096);
  }
  run();
  assert(s_reset && s_power.GPREGRET == DFU_MAGIC_SKIP && s_sent_count == 12);
  expect_refused(0);
}

static void test_auth_challenge_lifetime_and_replay(void)
{
  // Sealed for a challenge older than 60 s, also when it arrives inside the
  // receive window in which the 60 s pass.
  keyed_reset();
  push_empties(12);
  push_sealed_start(0, 4096);
  run();
  expect_refused(0);
  keyed_reset();
  push_empties(11);
  push_sealed_start(0, 4096);
  s_script_ms[s_script_len - 1] = GDFU_BEACON_INTERVAL_MS;
  run();
  expect_refused(0);
  keyed_reset();
  push_empties(11);
  push_sealed_start(0, 4096);
  run();
  expect_ack(0, 0, 0, false);

  // A recorded START after its session timed out: new challenge, so refused.
  keyed_reset();
  push_sealed_start(0, 4096);
  push_empties((int) (GDFU_SESSION_TIMEOUT_MS / GDFU_DATA_ACK_TIMEOUT_MS));
  push_sealed_start(0, 4096);
  push_sealed_start(1, 4096);
  run();
  expect_ack(0, 0, 0, false);
  expect_nack(1, 0, GDFU_NACK_AUTH);
  expect_ack(2, 0, 0, false);
  assert(s_inits == 2 && s_starts == 2 && s_challenges == 2);

  // By design the tag does not cover the header session ID: the proxy picks it.
  // The same START works with another one, but only for its own challenge.
  keyed_reset();
  push_sealed_start(0, 4096)->session_id = SID + 7u;
  push_empties((int) (GDFU_SESSION_TIMEOUT_MS / GDFU_DATA_ACK_TIMEOUT_MS));
  push_sealed_start(0, 4096)->session_id = SID + 8u;
  run();
  assert(reply(0)->f.type == GDFU_PKT_ACK && reply(0)->f.session_id == SID + 7u);
  expect_nack(1, 0, GDFU_NACK_AUTH);
  assert(s_sent_count == 2 && s_starts == 1);

  // The challenge stays while a session is open, however long it takes.
  keyed_reset();
  push_sealed_start(0, 4096);
  uint32_t offset = 0;
  for (uint32_t i = 0; i < 4; ++i)
  {
    push_empties(12);
    push_sealed(1 + i, offset, s_init, i == 0 ? 14 : 4, false);
    offset += i == 0 ? 22 : 12;
  }
  run();
  assert(s_sent_count == 5 && s_challenges == 1);
  expect_ack(4, 4, offset, false);
}

static void push_forged(uint32_t i) // frames with the open session's ID, one of each kind in turn
{
  static const uint8_t junk[36] = { 14 };
  switch (i % 5u)
  {
    case 0: kpush(GDFU_PKT_DATA, 9, 22, junk, 20); break;
    case 1: kpush(GDFU_PKT_SET_TX_POWER, 9, 0, junk, 1); break;
    case 2: kpush(GDFU_PKT_FINISH, 9, 0, NULL, 0); break;
    case 3: kpush(GDFU_PKT_ABORT, 9, 0, NULL, 0); break;
    default: kpush(GDFU_PKT_START, 9, 0, junk, sizeof(junk)); break;
  }
}

static void test_auth_forged_frames_neither_end_nor_hold_a_session(void)
{
  // 50 unwanted frames in 1 s.
  keyed_reset();
  push_sealed_start(0, 4096);
  push_sealed(1, 0, s_init, 14, false);
  for (uint32_t i = 0; i < 50; ++i)
  {
    if (i % 2u) push_forged(i / 2u); else push_foreign();
    s_script_ms[s_script_len - 1] = 20;
  }
  push_sealed(2, 22, s_init, 4, false);
  run();
  expect_ack(1, 1, 22, false);
  expect_ack(s_sent_count - 1, 2, 34, false);
  assert(s_inits == 1 && s_starts == 1 && s_power_count == 0);

  // Forged frames for 30 s after the last DATA: the session ends anyway.
  keyed_reset();
  push_sealed_start(0, 4096);
  push_sealed(1, 0, s_init, 14, false);
  for (uint32_t i = 0; i < 30; ++i) { push_forged(i); s_script_ms[s_script_len - 1] = 1000; }
  push_sealed(1, 0, s_init, 14, false);
  run();
  expect_nack(s_sent_count - 1, 1, GDFU_NACK_SESSION);
  assert(s_beacon_count == 2 && s_challenges == 2);

  // A repeated valid DATA frame does not hold it open either.
  keyed_reset();
  push_sealed_start(0, 4096);
  for (int i = 0; i < 32; ++i) { push_sealed(1, 0, s_init, 14, false); s_script_ms[s_script_len - 1] = 1000; }
  run();
  expect_ack(1, 1, 22, false);
  expect_nack(s_sent_count - 1, 1, GDFU_NACK_SESSION);
}

static void test_auth_control_frames_in_a_session(void)
{
  uint8_t const power[2] = { 14, GDFU_CAP_FAST_LINK };
  keyed_reset();
  push_sealed_start(0, 8);
  kpush(GDFU_PKT_SET_TX_POWER, 1, 0, power, 2); // before DATA: as in v1
  kpush(GDFU_PKT_ABORT, 2, 0, NULL, 0);
  push_sealed(3, 0, s_init, 14, false);
  kpush(GDFU_PKT_SET_TX_POWER, 4, 0, power, 1);
  push_sealed_start(0, 8)->session_id = SID + 1u; // START of another session
  push_sealed(5, 22, s_init, 4, false);
  uint8_t const force = GDFU_FINISH_FORCE_BL;
  kpush(GDFU_PKT_FINISH, 6, 0, &force, 1); // 4 of 8 bytes
  push_sealed(7, 34, s_init, 4, false);
  kpush(GDFU_PKT_FINISH, 8, 0, NULL, 0);
  s_reset_expected = true;
  run();
  expect_ack(0, 0, 0, false);
  expect_ack(1, 1, 0, false);
  assert(reply(1)->f.length == 1 && reply(1)->f.payload[0] == GDFU_CAP_FAST_LINK);
  expect_nack(2, 2, GDFU_NACK_AUTH);
  expect_ack(3, 3, 22, true);
  expect_nack(4, 4, GDFU_NACK_SEQUENCE);
  assert(s_power_count == 1 && s_power_log[0] == 14);
  expect_nack(5, 0, GDFU_NACK_BUSY);
  expect_ack(6, 5, 34, true);
  expect_nack(7, 6, GDFU_NACK_SEQUENCE);
  expect_ack(8, 7, 46, true);
  expect_ack(9, 8, 46, false);
  assert(s_reset && s_written == 8 && s_inits == 1);
}

static void test_auth_bad_tag_in_a_burst_is_a_lost_frame(void)
{
  uint8_t const power[2] = { 14, GDFU_CAP_FAST_LINK };
  keyed_reset();
  push_sealed_start(0, 4096);
  kpush(GDFU_PKT_SET_TX_POWER, 1, 0, power, 2);
  push_sealed(2, 0, s_init, 14, false);
  push_sealed(3, 22, s_init, 4, true);
  push_sealed(4, 34, s_init, 4, true)->payload[0] ^= 1u;
  push_sealed(5, 46, s_init, 4, false);
  push_sealed(6, 34, s_init, 4, true);
  push_sealed(7, 46, s_init, 4, false);
  run();
  expect_ack(3, 5, 34, true); // confirmed offset: the proxy resends from there
  expect_ack(4, 7, 58, true);
  assert(s_sent_count == 5 && s_writes == 3);
}

// SoftDevice packages declare their real size; the app pads only the last chunk.
static void test_auth_declared_size_not_a_multiple_of_4(void)
{
  for (int complete = 0; complete <= 1; ++complete)
  {
    keyed_reset();
    push_sealed_start(0, 18);
    push_sealed(1, 0, s_init, 14, false);
    push_sealed(2, 22, auth_vector_data1_plain, complete ? 20 : 16, false);
    kpush(GDFU_PKT_FINISH, 3, 0, NULL, 0);
    s_reset_expected = complete != 0;
    run();
    if (complete) expect_ack(3, 3, 50, false);
    else expect_nack(3, 3, GDFU_NACK_SEQUENCE);
  }
}

// One update of SoftDevice (16 bytes) and bootloader (64 bytes) with the given text in it.
static void run_bootloader_update(bool keyed, const char *text, uint8_t start_flags, bool finish_force)
{
  uint8_t image[80] = { 0 }, p[SEALED_START_LEN];
  memcpy(&image[20], text, strlen(text));
  for (char *c = (char *) &image[20]; (c = memchr(c, '|', (size_t)((char *) &image[80] - c))) != NULL;) *c = 0;
  if (keyed) keyed_reset(); else unkeyed_reset();
  seal_start(p, 0, DFU_UPDATE_SD | DFU_UPDATE_BL, 16, 64, 0, start_flags);
  uint8_t const force = GDFU_FINISH_FORCE_BL;
  if (keyed)
  {
    kpush(GDFU_PKT_START, 0, 0, p, sizeof(p));
    push_sealed(1, 0, s_init, 14, false);
    push_sealed(2, 22, image, sizeof(image), false);
    kpush(GDFU_PKT_FINISH, 3, 0, &force, finish_force ? 1 : 0);
  }
  else
  {
    push(GDFU_PKT_START, SID, 0, 0, 0, p, 16);
    push(GDFU_PKT_DATA, SID, 1, 0, 0, s_init, 14);
    push(GDFU_PKT_DATA, SID, 2, 14, 0, image, sizeof(image));
    push(GDFU_PKT_FINISH, SID, 3, 0, 0, &force, finish_force ? 1 : 0);
  }
  s_reset_expected = true;
  run();
  assert(s_sent_count == 4);
}

#define STR_(x) #x
#define STR(x) STR_(x)
#define RF_MARKER "GDFU-RF:b" STR(GDFU_BOARD_ID) ":p" STR(GDFU_PROFILE) "|"
static void test_bootloader_markers(void)
{
  // '|' stands for the NUL that ends each marker.
  char const *const rf = RF_MARKER, *const both = RF_MARKER "GDFU-AUTH1|", *const auth = "GDFU-AUTH1|";
  uint32_t const ok = 22 + 88;

  run_bootloader_update(true, both, 0, false);
  expect_ack(3, 3, ok, false);
  assert(s_reset);
  char const *const incomplete[] = { rf, auth, "", RF_MARKER "GDFU-AUTH12|" };
  for (int i = 0; i < 4; ++i)
  {
    run_bootloader_update(true, incomplete[i], 0, false);
    expect_nack(3, 3, GDFU_NACK_BL_INCOMPATIBLE);
    run_bootloader_update(true, incomplete[i], 0, true); // the frame's force bit does not count
    expect_nack(3, 3, GDFU_NACK_BL_INCOMPATIBLE);
    assert(!s_reset);
    run_bootloader_update(true, incomplete[i], 1, false); // the authenticated START flag does
    expect_ack(3, 3, ok, false);
    assert(s_reset);
  }

  // Without a key: as before, GDFU-AUTH1 is not required and FINISH decides.
  run_bootloader_update(false, rf, 0, false);
  expect_ack(3, 3, 94, false);
  run_bootloader_update(false, auth, 0, false);
  expect_nack(3, 3, GDFU_NACK_BL_INCOMPATIBLE);
  run_bootloader_update(false, auth, 0, true);
  expect_ack(3, 3, 94, false);
}

static void test_auth_locked_target_refuses_everything(void)
{
  uint8_t p[SEALED_START_LEN];
  keyed_reset();
  memset(&s_uicr, 0xFF, sizeof(s_uicr));
  put_key(2, auth_vector_key, true);
  push_sealed_start(0, 4096);                   // right key, but the slot is damaged
  push_start(1);                                // plain
  s_script[1].target_id = GDFU_AUTH_TARGET_ID;
  uint8_t const zero_key[16] = { 0 };           // the key an empty state would hold
  gdfu_auth_derive(zero_key, auth_vector_challenge, auth_vector_app_nonce, GDFU_AUTH_TARGET_ID, &s_keys);
  memcpy(p, auth_vector_start_payload, sizeof(p));
  seal_tag(GDFU_PKT_START, 0, p, 28);
  kpush(GDFU_PKT_START, 2, 0, p, sizeof(p));
  run();
  assert(s_sent_count == 3);
  for (int i = 0; i < 3; ++i) expect_refused(i);
  uint8_t const no_fingerprint[4] = { 0 };
  assert(s_beacon.length == 22 && s_beacon.payload[1] == 0x07u);
  assert(memcmp(&s_beacon.payload[2], auth_vector_challenge, 16) == 0);
  assert(memcmp(&s_beacon.payload[18], no_fingerprint, 4) == 0);
}

// Backward compatibility: without a key only the "keys supported" beacon bit changes on the air.
static void test_no_key_is_unchanged(void)
{
  unkeyed_reset();
  kpush(GDFU_PKT_START, 0, 0, auth_vector_start_payload, sizeof(auth_vector_start_payload))->target_id = TARGET;
  push_start(1);
  push_data(2, 0, 14, false);
  push_data(3, 14, 192, false); // full 192-byte plain payload
  push_power(4, 14, -1);        // still allowed after DATA
  push(GDFU_PKT_ABORT, SID, 5, 0, 0, NULL, 0);
  run();
  expect_nack(0, 0, GDFU_NACK_IMAGE_META);
  expect_ack(1, 1, 0, false);
  expect_ack(2, 2, 14, false);
  expect_ack(3, 3, 206, false);
  expect_ack(4, 4, 206, false);
  expect_ack(5, 5, 0, false);
  assert(s_challenges == 0 && s_written == 192);
  assert(s_beacon.length == 2 && s_beacon.payload[0] == GDFU_BOARD_ID && s_beacon.payload[1] == 0x05u);
  assert(s_beacon.target_id == TARGET && s_beacon.session_id == 0u && s_beacon.sequence == 0u && s_beacon.offset == 0u);

  // Any frame of the session restarts the idle clock.
  unkeyed_reset();
  push_start(0);
  for (uint32_t i = 0; i < 4; ++i) { push_empties(10); push_power(1 + i, 14, -1); }
  run();
  expect_ack(4, 4, 0, false);

  // All slots cleared: the same as a target that never had a key.
  unkeyed_reset();
  memset(&s_uicr, 0, 10u * sizeof(uint32_t));
  push_start(0);
  run();
  expect_ack(0, 0, 0, false);
  assert(s_beacon.length == 2 && s_challenges == 0);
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
  test_only_an_accepted_start_stops_the_idle_return();
  test_foreign_traffic_does_not_end_a_session_early();
  test_session_ends_after_the_timeout_with_foreign_traffic();
  test_feeds_running_watchdog();
  test_no_key_is_unchanged();
  test_bootloader_markers();
  test_auth_beacon();
  test_auth_vector_session_writes_plain_bytes();
  test_auth_changed_byte_is_refused();
  test_auth_unwanted_start_touches_nothing();
  test_auth_challenge_lifetime_and_replay();
  test_auth_forged_frames_neither_end_nor_hold_a_session();
  test_auth_control_frames_in_a_session();
  test_auth_bad_tag_in_a_burst_is_a_lost_frame();
  test_auth_declared_size_not_a_multiple_of_4();
  test_auth_locked_target_refuses_everything();
  puts("dfu_transport_radio ok");
  return 0;
}
