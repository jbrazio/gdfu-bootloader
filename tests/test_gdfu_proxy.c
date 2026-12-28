// Host test for the proxy core against a fake radio and a fake clock.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "gdfu_frame.h"
#include "gdfu_proxy.h"
#include "gdfu_proxy_state.h"
#include "gdfu_radio_hal.h"

// ---- fake radio -------------------------------------------------------------
static uint8_t s_profile = 1, s_power = 10;
static int s_configure_rc = 0;
static int s_configure_calls = 0;
static bool s_tx_active, s_rx_active, s_tx_done;
static uint8_t s_tx_frame[GDFU_MAX_FRAME_SIZE];
static size_t s_tx_len;
static int s_tx_count;
static uint8_t s_rx_frame[GDFU_MAX_FRAME_SIZE];
static size_t s_rx_len;
static int8_t s_rx_rssi = -70;

int gdfu_radio_configure(uint8_t profile, uint8_t power)
{
  s_configure_calls++;
  if (s_configure_rc != 0) return -1;
  s_profile = profile;
  s_power = power;
  return 0;
}
uint8_t gdfu_radio_profile(void) { return s_profile; }
static bool s_tx_fast;
int gdfu_radio_tx_start_ex(const uint8_t *data, size_t length, bool fast)
{
  s_tx_fast = fast;
  memcpy(s_tx_frame, data, length);
  s_tx_len = length;
  s_tx_active = true;
  s_rx_active = false;
  s_tx_done = false;
  s_tx_count++;
  return 0;
}
int gdfu_radio_tx_poll(void)
{
  if (!s_tx_done) return GDFU_RADIO_PENDING;
  s_tx_active = false;
  return GDFU_RADIO_DONE;
}
static int s_rx_start_rc = 0;
static int s_rx_start_calls = 0;
int gdfu_radio_rx_start(void)
{
  s_rx_start_calls++;
  s_rx_active = s_rx_start_rc == 0;
  return s_rx_start_rc;
}
int gdfu_radio_rx_poll(uint8_t *data, size_t cap, size_t *len, int8_t *rssi)
{
  if (s_rx_len == 0) return GDFU_RADIO_PENDING;
  assert(s_rx_len <= cap);
  memcpy(data, s_rx_frame, s_rx_len);
  *len = s_rx_len;
  if (rssi) *rssi = s_rx_rssi;
  s_rx_len = 0;
  s_rx_active = false;
  return GDFU_RADIO_DONE;
}
static bool s_radio_dead;
static int s_health_checks;
bool gdfu_radio_rx_healthy(void)
{
  s_health_checks++;
  return !s_radio_dead;
}
void gdfu_radio_sleep(void) {}

// ---- fake BLE / platform ----------------------------------------------------
static int s_notify[0x40];
void ble_proxy_notify(uint16_t c) { s_notify[c & 0x3F]++; }
uint64_t gdfu_proxy_random_u64(void) { return 0x1122334455667788ULL; }

// ---- helpers ----------------------------------------------------------------
static uint32_t now;

static void tick(uint32_t ms)
{
  for (uint32_t i = 0; i < ms; ++i) gdfu_proxy_poll(++now);
}

static gdfu_frame_t last_tx(void)
{
  gdfu_frame_t f;
  assert(gdfu_frame_decode(s_tx_frame, s_tx_len, &f));
  return f;
}

static void finish_tx(void) { s_tx_done = true; gdfu_proxy_poll(++now); }

static void inject(gdfu_packet_type_t type, uint32_t target, uint64_t session, uint32_t seq, uint32_t offset,
                   const uint8_t *payload, uint16_t len)
{
  gdfu_frame_t f;
  memset(&f, 0, sizeof(f));
  f.type = type;
  f.profile = (gdfu_profile_id_t) s_profile;
  f.target_id = target;
  f.session_id = session;
  f.sequence = seq;
  f.offset = offset;
  f.length = len;
  if (len) memcpy(f.payload, payload, len);
  assert(gdfu_frame_encode(&f, s_rx_frame, sizeof(s_rx_frame), &s_rx_len));
  gdfu_proxy_poll(++now);
}

static void inject_beacon(uint32_t target, uint8_t board)
{
  inject(GDFU_PKT_BEACON, target, 0, 0, 0, &board, 1);
}

static uint8_t status_byte(void)
{
  uint8_t s[GDFU_PROXY_STATUS_LEN];
  assert(gdfu_proxy_read(GDFU_CHAR_STATUS, s, sizeof(s)) == GDFU_PROXY_STATUS_LEN);
  return s[0];
}
static uint8_t last_error(void)
{
  uint8_t s[GDFU_PROXY_STATUS_LEN];
  gdfu_proxy_read(GDFU_CHAR_STATUS, s, sizeof(s));
  return s[9];
}
static uint32_t be32(const uint8_t *p) { return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | p[3]; }
static uint32_t confirmed(void)
{
  uint8_t s[GDFU_PROXY_STATUS_LEN];
  gdfu_proxy_read(GDFU_CHAR_STATUS, s, sizeof(s));
  return be32(&s[5]);
}
static uint32_t accepted(void)
{
  uint8_t s[GDFU_PROXY_STATUS_LEN];
  gdfu_proxy_read(GDFU_CHAR_STATUS, s, sizeof(s));
  return be32(&s[1]);
}

static void cmd(uint8_t c, const uint8_t *payload, size_t len)
{
  uint8_t buf[1 + GDFU_MAX_PAYLOAD + 8];
  buf[0] = c;
  if (len) memcpy(&buf[1], payload, len);
  gdfu_proxy_write(GDFU_CHAR_COMMAND, buf, 1 + len);
}

static void select_target(uint32_t tid)
{
  uint8_t p[4] = { (uint8_t)(tid >> 24), (uint8_t)(tid >> 16), (uint8_t)(tid >> 8), (uint8_t) tid };
  cmd(GDFU_PROXY_CMD_SELECT_TARGET, p, 4);
}

// Drive START → SET_TX_POWER → STREAMING for target 0xAABBCCDD; returns the session id.
static uint64_t bring_up_streaming(uint32_t total_bytes)
{
  inject_beacon(0xAABBCCDDu, 1);
  select_target(0xAABBCCDDu);
  assert(status_byte() == GDFU_PROXY_STATUS_IDLE);

  uint8_t start[16] = { 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                        (uint8_t) total_bytes, (uint8_t)(total_bytes >> 8), (uint8_t)(total_bytes >> 16), (uint8_t)(total_bytes >> 24) };
  cmd(GDFU_PROXY_CMD_START_DFU, start, sizeof(start));
  gdfu_proxy_poll(++now);
  assert(status_byte() == GDFU_PROXY_STATUS_BUSY);
  gdfu_frame_t f = last_tx();
  assert(f.type == GDFU_PKT_START && f.target_id == 0xAABBCCDDu && f.length == 16);
  uint64_t sid = f.session_id;
  assert(sid != 0);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 0, NULL, 0);

  f = last_tx();
  assert(f.type == GDFU_PKT_SET_TX_POWER && f.length == 1 && f.payload[0] == 10);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 0, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_STREAMING);
  return sid;
}

static void reset_all(void)
{
  s_tx_count = 0;
  s_rx_len = 0;
  s_tx_done = false;
  s_configure_rc = 0;
  s_rx_start_rc = 0;
  gdfu_proxy_start();
  gdfu_proxy_poll(++now);
}

// ---- tests ------------------------------------------------------------------
static void test_reads_match_contract(void)
{
  reset_all();
  uint8_t caps[8];
  assert(gdfu_proxy_read(GDFU_CHAR_VERSION_CAPS, caps, sizeof(caps)) == 8);
  assert(caps[0] == 1);                        // protocol
  assert(caps[4] == 0 && caps[5] == 0x07);     // profiles mask
  assert(caps[6] == 0 && caps[7] == 192);      // max chunk

  char rel[32];
  size_t n = gdfu_proxy_read(GDFU_CHAR_RELEASE_VERSION, (uint8_t *) rel, sizeof(rel));
  assert(n > 0 && n < sizeof(rel));

  uint8_t cfg[18];
  assert(gdfu_proxy_read(GDFU_CHAR_RADIO_CONFIG, cfg, sizeof(cfg)) == 18);
  assert(cfg[0] == 1 && be32(&cfg[1]) == 433175000u && cfg[5] == 10);
  assert(be32(&cfg[6]) == 80000u && be32(&cfg[10]) == 28000u && be32(&cfg[14]) == 187200u);

  uint8_t pw;
  assert(gdfu_proxy_read(GDFU_CHAR_TX_POWER, &pw, 1) == 1 && pw == 10);

  uint8_t disc[GDFU_PROXY_DISCOVERY_MAX_LEN];
  assert(gdfu_proxy_read(GDFU_CHAR_DISCOVERY, disc, sizeof(disc)) == 1 && disc[0] == 0);

  // File group is absent.
  assert(gdfu_proxy_read(0x0043u, cfg, sizeof(cfg)) == 0);
  assert(status_byte() == GDFU_PROXY_STATUS_IDLE);
  assert(s_rx_active); // listening for beacons from the start
}

static void test_discovery_entries_and_ttl(void)
{
  reset_all();
  inject_beacon(0x01020304u, 1);
  uint8_t disc[GDFU_PROXY_DISCOVERY_MAX_LEN];
  size_t n = gdfu_proxy_read(GDFU_CHAR_DISCOVERY, disc, sizeof(disc));
  assert(n == 1 + 10 && disc[0] == 1);
  assert(be32(&disc[1]) == 0x01020304u && disc[5] == 1 && (int8_t) disc[6] == -70);
  assert(((disc[7] << 8) | disc[8]) == 15); // ttl_s
  assert(disc[9] == 1);                     // board trailer
  assert(disc[10] == 0);                    // capabilities trailer: none in a 1-byte BEACON
  assert(s_rx_active);                      // back to listening after a beacon

  int before = s_notify[GDFU_CHAR_DISCOVERY];
  tick(1000);
  assert(s_notify[GDFU_CHAR_DISCOVERY] > before); // republished each second
  tick(15000);
  assert(gdfu_proxy_read(GDFU_CHAR_DISCOVERY, disc, sizeof(disc)) == 1 && disc[0] == 0);
}

static void test_rejected_inputs_change_nothing(void)
{
  reset_all();
  // Select an unknown target → error 3, nothing selected.
  select_target(0xDEADBEEFu);
  assert(status_byte() == GDFU_PROXY_STATUS_ERROR && last_error() == 3);
  gdfu_proxy_status_t st;
  gdfu_proxy_status(&st);
  assert(st.target_id == 0);

  // START with no target → error 3, no frame on air.
  cmd(GDFU_PROXY_CMD_START_DFU, NULL, 0);
  gdfu_proxy_poll(++now);
  assert(last_error() == 3 && s_tx_count == 0);

  // Oversized START payload → malformed (5).
  uint8_t big[GDFU_MAX_PAYLOAD + 1] = {0};
  cmd(GDFU_PROXY_CMD_START_DFU, big, sizeof(big));
  assert(last_error() == 5);

  // DATA while not streaming is held (not counted).
  uint8_t chunk[192] = {1};
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  assert(accepted() == 0);

  // Bad profile / power writes: error 2, radio untouched, read value restored.
  int calls = s_configure_calls;
  uint8_t bad_profile[18] = { 4 };
  gdfu_proxy_write(GDFU_CHAR_RADIO_CONFIG, bad_profile, sizeof(bad_profile));
  assert(last_error() == 2 && s_configure_calls == calls);
  uint8_t bad_power = 23;
  gdfu_proxy_write(GDFU_CHAR_TX_POWER, &bad_power, 1);
  assert(last_error() == 2 && s_configure_calls == calls);
  uint8_t pw;
  gdfu_proxy_read(GDFU_CHAR_TX_POWER, &pw, 1);
  assert(pw == 10);

  // Valid profile write reconfigures; bandwidth/frequency follow.
  uint8_t p2[1] = { 2 };
  gdfu_proxy_write(GDFU_CHAR_RADIO_CONFIG, p2, 1);
  assert(s_configure_calls == calls + 1 && s_profile == 2);
  uint8_t cfg[18];
  gdfu_proxy_read(GDFU_CHAR_RADIO_CONFIG, cfg, sizeof(cfg));
  assert(cfg[0] == 2 && be32(&cfg[1]) == 864100000u);
  assert(s_rx_active); // listening resumed on the new profile

  // HAL failure on a power write rolls back and reports radio error 13.
  calls = s_configure_calls;
  s_configure_rc = -1;
  uint8_t p20 = 20;
  gdfu_proxy_write(GDFU_CHAR_TX_POWER, &p20, 1);
  assert(last_error() == 13);
  gdfu_proxy_read(GDFU_CHAR_TX_POWER, &pw, 1);
  assert(pw == 10);
  s_configure_rc = 0;
}

static void test_happy_path_streams_and_finishes(void)
{
  reset_all();
  uint64_t sid = bring_up_streaming(384);
  assert(s_tx_count == 2); // START + SET_TX_POWER, nothing before power ACK

  uint8_t chunk[192];
  memset(chunk, 0xA5, sizeof(chunk));
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  assert(accepted() == 384 && confirmed() == 0);

  gdfu_proxy_poll(++now);
  gdfu_frame_t f = last_tx();
  assert(f.type == GDFU_PKT_DATA && f.length == 192 && f.offset == 0);
  finish_tx();

  // Stale ACK (wrong session) must not advance confirmed bytes.
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid ^ 1u, f.sequence, 192, NULL, 0);
  assert(confirmed() == 0);
  // Wrong target id likewise.
  inject(GDFU_PKT_ACK, 0x11111111u, sid, f.sequence, 192, NULL, 0);
  assert(confirmed() == 0);
  // Wrong sequence likewise.
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence + 7, 192, NULL, 0);
  assert(confirmed() == 0);
  // Matching ACK advances.
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 192, NULL, 0);
  assert(confirmed() == 192);
  assert(status_byte() == GDFU_PROXY_STATUS_STREAMING);

  gdfu_proxy_poll(++now);
  f = last_tx();
  assert(f.type == GDFU_PKT_DATA && f.offset == 192);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 384, NULL, 0);
  assert(confirmed() == 384);

  gdfu_proxy_status_t st;
  gdfu_proxy_status(&st);
  assert(st.confirmed_bytes == 384 && st.total_bytes == 384 && st.queue_count == 0);

  cmd(GDFU_PROXY_CMD_FINISH_DFU, NULL, 0);
  gdfu_proxy_poll(++now);
  f = last_tx();
  assert(f.type == GDFU_PKT_FINISH);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 384, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_IDLE);
  gdfu_proxy_status(&st);
  assert(st.confirmed_bytes == 0);
}

// The flags byte reaches the target only when nonzero, and is never remembered:
// a FINISH without flags after a forced one must be empty.
static void test_finish_forwards_nonzero_flags(void)
{
  static const struct { uint8_t len, flags, sent; } cases[] = { { 1, 1, 1 }, { 0, 0, 0 }, { 1, 1, 1 }, { 1, 0, 0 } };
  reset_all();
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
  {
    uint64_t sid = bring_up_streaming(0);
    cmd(GDFU_PROXY_CMD_FINISH_DFU, &cases[i].flags, cases[i].len);
    gdfu_proxy_poll(++now);
    gdfu_frame_t f = last_tx();
    assert(f.type == GDFU_PKT_FINISH && f.length == cases[i].sent);
    if (f.length) assert(f.payload[0] == cases[i].flags);
    finish_tx();
    inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 0, NULL, 0);
    assert(status_byte() == GDFU_PROXY_STATUS_IDLE);
  }
}

static void test_queue_backpressure(void)
{
  reset_all();
  bring_up_streaming(0);
  uint8_t chunk[192] = {0};
  for (int i = 0; i < 8; ++i) gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  assert(status_byte() == GDFU_PROXY_STATUS_BUSY);
  assert(accepted() == 8 * 192);
  // Ninth write is dropped and reported BUSY with radio error.
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  assert(accepted() == 8 * 192 && status_byte() == GDFU_PROXY_STATUS_BUSY);
  // Oversized chunk is rejected too.
  uint8_t big[193] = {0};
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, big, sizeof(big));
  assert(accepted() == 8 * 192);
}

static void test_data_retries_fast_then_errors(void)
{
  reset_all();
  bring_up_streaming(192);
  uint8_t chunk[192] = {0};
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  int before = s_tx_count;
  for (int attempt = 0; attempt < (int) GDFU_DATA_MAX_TX; ++attempt)
  {
    gdfu_proxy_poll(++now);
    finish_tx();
    // Not yet: the ACK window is 100 ms, not the target's 2 s receive window.
    tick(GDFU_DATA_RETRY_TIMEOUT_MS + 1);
  }
  // GDFU_DATA_MAX_TX transmissions, then the round fails with radio error 13. Like the ESP32
  // proxy, the head chunk stays queued and a new round starts until the app
  // aborts or the session expires.
  assert(status_byte() == GDFU_PROXY_STATUS_ERROR && last_error() == 13);
  assert(s_tx_count - before >= (int) GDFU_DATA_MAX_TX && s_tx_count - before <= (int) GDFU_DATA_MAX_TX + 1);
  cmd(GDFU_PROXY_CMD_ABORT, NULL, 0);
  gdfu_proxy_poll(++now);
  assert(last_tx().type == GDFU_PKT_ABORT);
}

// Target announcing GDFU_CAP_FAST_LINK; returns the session id once streaming.
static uint64_t bring_up_fast(bool target_agrees)
{
  const uint8_t beacon[2] = { 1, GDFU_CAP_FAST_LINK };
  inject(GDFU_PKT_BEACON, 0xAABBCCDDu, 0, 0, 0, beacon, 2);
  select_target(0xAABBCCDDu);
  cmd(GDFU_PROXY_CMD_START_DFU, NULL, 0);
  gdfu_proxy_poll(++now);
  gdfu_frame_t f = last_tx();
  uint64_t sid = f.session_id;
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 0, NULL, 0);

  // The offer rides on SET_TX_POWER, still with the old timing.
  f = last_tx();
  assert(f.type == GDFU_PKT_SET_TX_POWER && f.length == 2 && f.payload[0] == 10 && f.payload[1] == GDFU_CAP_FAST_LINK);
  assert(!s_tx_fast);
  finish_tx();
  const uint8_t agreed = GDFU_CAP_FAST_LINK;
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 0, &agreed, target_agrees ? 1 : 0);
  assert(status_byte() == GDFU_PROXY_STATUS_STREAMING);
  return sid;
}

static void test_legacy_target_gets_single_frames(void)
{
  reset_all();
  bring_up_streaming(0); // beacon without capabilities: 1-byte SET_TX_POWER (asserted inside)
  uint8_t chunk[192] = {0};
  for (int i = 0; i < 3; ++i) gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  gdfu_proxy_poll(++now);
  int before = s_tx_count;
  finish_tx();
  assert(s_tx_count == before); // waits for the ACK, no second frame
  gdfu_frame_t f = last_tx();
  assert(f.flags == 0 && !s_tx_fast);

  // A target that saw the offer but sent no capabilities back stays on the old link.
  reset_all();
  uint64_t sid = bring_up_fast(false);
  (void) sid;
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, 14);
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  gdfu_proxy_poll(++now);
  before = s_tx_count;
  finish_tx();
  assert(s_tx_count == before && last_tx().flags == 0 && !s_tx_fast);
}

static void test_fast_link_bursts_with_one_ack(void)
{
  reset_all();
  uint64_t sid = bring_up_fast(true);
  uint8_t chunk[192];
  memset(chunk, 0x5A, sizeof(chunk));
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, 14); // init packet
  for (int i = 0; i < 7; ++i) gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));

  // The init packet goes alone, without the TCXO restart.
  gdfu_proxy_poll(++now);
  gdfu_frame_t f = last_tx();
  assert(f.type == GDFU_PKT_DATA && f.offset == 0 && f.flags == 0 && s_tx_fast);
  int before = s_tx_count;
  finish_tx();
  assert(s_tx_count == before);
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 14, NULL, 0);
  assert(confirmed() == 14);

  // The rest go in bursts of GDFU_WINDOW_FRAMES; only the last frame asks for an ACK.
  assert(GDFU_WINDOW_FRAMES == 4);
  gdfu_proxy_poll(++now);
  uint32_t const seq0 = last_tx().sequence;
  assert(seq0 == f.sequence + 1);
  for (int i = 0; i < 4; ++i)
  {
    f = last_tx();
    assert(f.type == GDFU_PKT_DATA && f.sequence == seq0 + (uint32_t) i && f.offset == 14u + 192u * (uint32_t) i);
    assert(f.flags == (i < 3 ? GDFU_FLAG_MORE : 0));
    finish_tx();
  }
  before = s_tx_count;
  gdfu_proxy_poll(++now);
  assert(s_tx_count == before); // waiting for the ACK

  // An ACK echoing an earlier frame of the burst is stray and changes nothing.
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, seq0, 14 + 192, NULL, 0);
  assert(confirmed() == 14);

  // Frame 3 was lost: the target confirms two, and the proxy resends from there.
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, seq0 + 3, 14 + 2 * 192, NULL, 0);
  assert(confirmed() == 14 + 2 * 192);
  gdfu_proxy_status_t st;
  gdfu_proxy_status(&st);
  assert(st.queue_count == 5);
  gdfu_proxy_poll(++now);
  for (int i = 0; i < 4; ++i)
  {
    f = last_tx();
    assert(f.offset == 14u + 192u * (uint32_t)(2 + i) && f.sequence == seq0 + 4 + (uint32_t) i);
    assert(f.flags == (i < 3 ? GDFU_FLAG_MORE : 0));
    finish_tx();
  }

  // The ACK is lost: after 100 ms the last frame goes again, alone, same sequence.
  before = s_tx_count;
  tick(GDFU_DATA_RETRY_TIMEOUT_MS + 1);
  assert(s_tx_count == before + 1);
  gdfu_frame_t poll = last_tx();
  assert(poll.sequence == f.sequence && poll.offset == f.offset && poll.flags == 0);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, poll.sequence, 14 + 6 * 192, NULL, 0);
  assert(confirmed() == 14 + 6 * 192);
  gdfu_proxy_status(&st);
  assert(st.queue_count == 1 && status_byte() == GDFU_PROXY_STATUS_STREAMING);

  // The last chunk goes alone (nothing queued behind it).
  gdfu_proxy_poll(++now);
  f = last_tx();
  assert(f.offset == 14 + 6 * 192 && f.flags == 0);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 14 + 7 * 192, NULL, 0);
  gdfu_proxy_status(&st);
  assert(confirmed() == 14 + 7 * 192 && st.queue_count == 0);

  // FINISH uses the fast timing too.
  cmd(GDFU_PROXY_CMD_FINISH_DFU, NULL, 0);
  gdfu_proxy_poll(++now);
  assert(last_tx().type == GDFU_PKT_FINISH && s_tx_fast);
}

static void test_fast_link_ack_outside_burst_aborts(void)
{
  reset_all();
  uint64_t sid = bring_up_fast(true);
  uint8_t chunk[192] = {0};
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, 14);
  gdfu_proxy_poll(++now);
  gdfu_frame_t f = last_tx();
  finish_tx();
  // Offset mid-chunk: the queue no longer maps to the image, so give up.
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 10, NULL, 0);
  gdfu_proxy_poll(++now);
  assert(last_tx().type == GDFU_PKT_ABORT);
}

static uint16_t error_count(void)
{
  gdfu_proxy_status_t st;
  gdfu_proxy_status(&st);
  return st.error_count;
}

// Runs START up to try `tries`, whose frame is still on air on return.
static gdfu_frame_t start_until_try(int tries)
{
  reset_all();
  inject_beacon(0xAABBCCDDu, 1);
  select_target(0xAABBCCDDu);
  int const before = s_tx_count;
  cmd(GDFU_PROXY_CMD_START_DFU, NULL, 0);
  gdfu_proxy_poll(++now);
  for (int n = 1; n < tries; ++n)
  {
    finish_tx();
    tick(999);
    assert(s_tx_count - before == n);
    tick(1);
    assert(s_tx_count - before == n + 1); // one START each second
    assert(last_tx().type == GDFU_PKT_START && last_tx().sequence == 0u);
    assert(status_byte() == GDFU_PROXY_STATUS_BUSY && error_count() == 0u);
  }
  return last_tx();
}

static void test_start_timeout_retries_and_reports(void)
{
  start_until_try(60);
  int const before = s_tx_count;
  finish_tx();
  tick(14999); // the last wait covers an erase that began on the last try
  assert(s_tx_count == before && status_byte() == GDFU_PROXY_STATUS_BUSY);
  tick(1);
  assert(s_tx_count == before);
  assert(status_byte() == GDFU_PROXY_STATUS_ERROR && last_error() == 13);
  assert(error_count() == 1u); // not one for each try
}

static void test_start_is_answered_on_any_try(void)
{
  static const int tries[] = { 1, 2, 30, 60 };
  for (size_t i = 0; i < sizeof(tries) / sizeof(tries[0]); ++i)
  {
    gdfu_frame_t const f = start_until_try(tries[i]);
    finish_tx();
    if (tries[i] == 60) tick(14000); // the ACK arrives late in the last wait
    inject(GDFU_PKT_ACK, 0xAABBCCDDu, f.session_id, 0, 0, NULL, 0);
    assert(last_tx().type == GDFU_PKT_SET_TX_POWER);
  }
}

// The frame on air goes out once each second, `max_tx` times in total.
static void expect_tries_each_second(uint8_t type, int max_tx)
{
  int const before = s_tx_count;
  for (int n = 1; n <= max_tx; ++n)
  {
    assert(last_tx().type == type && s_tx_count - before == n - 1);
    finish_tx();
    tick(999);
    assert(s_tx_count - before == n - 1);
    tick(1);
  }
}

static void test_power_and_finish_go_out_each_second(void)
{
  gdfu_frame_t const f = start_until_try(1);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, f.session_id, 0, 0, NULL, 0);
  expect_tries_each_second(GDFU_PKT_SET_TX_POWER, 25);
  assert(last_tx().type == GDFU_PKT_ABORT); // releases the target, then error 13
  for (int n = 0; n < 5; ++n)
  {
    finish_tx();
    tick(GDFU_ABORT_ACK_TIMEOUT_MS);
  }
  assert(status_byte() == GDFU_PROXY_STATUS_ERROR && last_error() == 13);

  reset_all();
  uint64_t const sid = bring_up_streaming(0);
  for (int round = 0; round < 2; ++round) // the app sends FINISH_DFU again after error 13
  {
    cmd(GDFU_PROXY_CMD_FINISH_DFU, NULL, 0);
    gdfu_proxy_poll(++now);
    int const max_tx = round == 0 ? 10 : 9;
    expect_tries_each_second(GDFU_PKT_FINISH, max_tx);
    if (round == 0) assert(status_byte() == GDFU_PROXY_STATUS_ERROR && last_error() == 13);
  }
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, last_tx().sequence, 0, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_IDLE);
}

static void test_start_that_collides_with_the_ack_goes_on(void)
{
  // The first ACK is on air while try 10 is: neither side hears the other. The
  // target ACKs try 11 again.
  gdfu_frame_t const f = start_until_try(11);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, f.session_id, 0, 0, NULL, 0);
  assert(last_tx().type == GDFU_PKT_SET_TX_POWER);
  // One more START ACK does not pass for the SET_TX_POWER ACK.
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, f.session_id, 0, 0, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_BUSY);
}

static void test_nack_and_abort_end_the_start_tries(void)
{
  static const uint8_t codes[] = { GDFU_NACK_BUSY, GDFU_NACK_AUTH };
  for (size_t i = 0; i < sizeof(codes); ++i)
  {
    gdfu_frame_t const f = start_until_try(6);
    finish_tx();
    inject(GDFU_PKT_NACK, 0xAABBCCDDu, f.session_id, 0, codes[i], NULL, 0);
    assert(status_byte() == GDFU_PROXY_STATUS_ERROR && last_error() == codes[i]);
    int const before = s_tx_count;
    tick(20000);
    assert(s_tx_count == before);
  }

  start_until_try(6);
  finish_tx();
  int const before = s_tx_count;
  cmd(GDFU_PROXY_CMD_ABORT, NULL, 0);
  gdfu_proxy_poll(++now);
  for (int n = 1; n <= (int) GDFU_MAX_RETRIES; ++n)
  {
    assert(s_tx_count == before + n && last_tx().type == GDFU_PKT_ABORT);
    finish_tx();
    tick(GDFU_ABORT_ACK_TIMEOUT_MS);
  }
  assert(status_byte() == GDFU_PROXY_STATUS_IDLE && last_error() == 0);
  tick(20000);
  assert(s_tx_count == before + (int) GDFU_MAX_RETRIES);
}

static void test_nack_during_start_reports_target_code(void)
{
  reset_all();
  inject_beacon(0xAABBCCDDu, 1);
  select_target(0xAABBCCDDu);
  cmd(GDFU_PROXY_CMD_START_DFU, NULL, 0);
  gdfu_proxy_poll(++now);
  gdfu_frame_t f = last_tx();
  finish_tx();
  inject(GDFU_PKT_NACK, 0xAABBCCDDu, f.session_id, f.sequence, GDFU_NACK_BUSY, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_ERROR && last_error() == GDFU_NACK_BUSY);
}

static void test_abort_while_negotiating_sends_rf_abort(void)
{
  reset_all();
  inject_beacon(0xAABBCCDDu, 1);
  select_target(0xAABBCCDDu);
  cmd(GDFU_PROXY_CMD_START_DFU, NULL, 0);
  gdfu_proxy_poll(++now);
  gdfu_frame_t start = last_tx();
  finish_tx();
  // START ACK arrives; now SET_TX_POWER is in flight.
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, start.session_id, start.sequence, 0, NULL, 0);
  assert(last_tx().type == GDFU_PKT_SET_TX_POWER);
  // User aborts: ABORT is always accepted and reaches the air.
  cmd(GDFU_PROXY_CMD_ABORT, NULL, 0);
  gdfu_proxy_poll(++now);
  gdfu_frame_t f = last_tx();
  assert(f.type == GDFU_PKT_ABORT && f.session_id == start.session_id);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, start.session_id, f.sequence, 0, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_IDLE && last_error() == 0);
  gdfu_proxy_status_t st;
  gdfu_proxy_status(&st);
  assert(st.status == GDFU_PROXY_STATUS_IDLE);
}

// Issue #52: a reply to a cancelled DATA/START/SET_TX_POWER frame echoes that
// frame's sequence; it must not pass for the ABORT's ACK.
static void test_abort_ignores_late_ack_of_cancelled_op(void)
{
  reset_all();
  uint64_t sid = bring_up_fast(true);
  uint8_t chunk[192] = {0};
  gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, 14);
  gdfu_proxy_poll(++now);
  gdfu_frame_t init = last_tx();
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, init.sequence, 14, NULL, 0);
  for (int i = 0; i < 4; ++i) gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  gdfu_proxy_poll(++now);
  uint32_t seqs[4];
  for (int i = 0; i < 4; ++i)
  {
    seqs[i] = last_tx().sequence;
    finish_tx();
  }
  // Burst on air, ACK pending. The user cancels.
  cmd(GDFU_PROXY_CMD_ABORT, NULL, 0);
  gdfu_proxy_poll(++now);
  gdfu_frame_t abort = last_tx();
  assert(abort.type == GDFU_PKT_ABORT && abort.session_id == sid);
  for (int i = 0; i < 4; ++i) assert(abort.sequence != seqs[i]);
  assert(abort.sequence != init.sequence);
  finish_tx();
  // Late DATA ACKs for any frame of the burst change nothing.
  for (int i = 0; i < 4; ++i)
  {
    inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, seqs[i], 14 + 192u * (uint32_t)(i + 1), NULL, 0);
    assert(status_byte() == GDFU_PROXY_STATUS_BUSY);
  }
  // The first ABORT was lost: it goes again after GDFU_ABORT_ACK_TIMEOUT_MS, same sequence.
  int before = s_tx_count;
  tick(GDFU_ABORT_ACK_TIMEOUT_MS + 1);
  assert(s_tx_count == before + 1);
  gdfu_frame_t retry = last_tx();
  assert(retry.type == GDFU_PKT_ABORT && retry.sequence == abort.sequence);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, retry.sequence, 0, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_IDLE && last_error() == 0);
  gdfu_proxy_status_t st;
  gdfu_proxy_status(&st);
  assert(st.queue_count == 0 && !st.flashing);
  // The whole ABORT budget fits inside the app's 5 s wait for IDLE.
  assert(GDFU_ABORT_ACK_TIMEOUT_MS * GDFU_MAX_RETRIES < 5000u);

  // ABORT during SET_TX_POWER: its late ACK does not end the ABORT; a session
  // NACK to the retry (target already closed) does.
  reset_all();
  inject_beacon(0xAABBCCDDu, 1);
  select_target(0xAABBCCDDu);
  cmd(GDFU_PROXY_CMD_START_DFU, NULL, 0);
  gdfu_proxy_poll(++now);
  gdfu_frame_t start = last_tx();
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, start.session_id, start.sequence, 0, NULL, 0);
  gdfu_frame_t power = last_tx();
  assert(power.type == GDFU_PKT_SET_TX_POWER);
  finish_tx();
  cmd(GDFU_PROXY_CMD_ABORT, NULL, 0);
  gdfu_proxy_poll(++now);
  abort = last_tx();
  assert(abort.type == GDFU_PKT_ABORT && abort.sequence != power.sequence && abort.sequence != start.sequence);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, start.session_id, power.sequence, 0, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_BUSY);
  inject(GDFU_PKT_NACK, 0xAABBCCDDu, start.session_id, abort.sequence, GDFU_NACK_SESSION, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_IDLE && last_error() == 0);
}

// The app does not wait for IDLE after a cancel, and its retry starts with
// another ABORT. That one must not end the first ABORT's retries early.
static void test_second_abort_keeps_aborting_over_rf(void)
{
  uint8_t const chain[2] = { GDFU_PROXY_CMD_ABORT, GDFU_PROXY_CMD_FINISH_DFU };
  for (int i = 0; i < 2; ++i)
  {
    reset_all();
    uint64_t sid = bring_up_streaming(192);
    cmd(chain[i], NULL, 0);
    gdfu_proxy_poll(++now);
    uint32_t const first = last_tx().sequence;
    finish_tx(); // lost: no reply
    cmd(GDFU_PROXY_CMD_ABORT, NULL, 0);
    gdfu_proxy_poll(++now);
    gdfu_frame_t f = last_tx();
    assert(f.type == GDFU_PKT_ABORT && f.session_id == sid && f.sequence != first);
    assert(status_byte() == GDFU_PROXY_STATUS_BUSY);
    finish_tx();
    inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 0, NULL, 0);
    assert(status_byte() == GDFU_PROXY_STATUS_IDLE && last_error() == 0);
  }
}

static void test_disconnect_with_queued_data_aborts_over_rf(void)
{
  reset_all();
  uint64_t sid = bring_up_streaming(8 * 192);
  uint8_t chunk[192] = {0};
  for (int i = 0; i < 8; ++i) gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  gdfu_proxy_poll(++now);
  assert(last_tx().type == GDFU_PKT_DATA);
  finish_tx();

  gdfu_proxy_disconnect();
  gdfu_proxy_poll(++now);
  gdfu_frame_t f = last_tx();
  assert(f.type == GDFU_PKT_ABORT && f.session_id == sid);
  finish_tx();
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, sid, f.sequence, 0, NULL, 0);
  gdfu_proxy_status_t st;
  gdfu_proxy_status(&st);
  assert(st.queue_count == 0 && st.confirmed_bytes == 0 && st.status == GDFU_PROXY_STATUS_IDLE);
  tick(1);
  assert(s_rx_active); // back to beacon listening
}

static void test_session_expiry_during_streaming(void)
{
  reset_all();
  bring_up_streaming(0);
  tick(GDFU_PROXY_SESSION_TIMEOUT_MS + 1);
  assert(status_byte() == GDFU_PROXY_STATUS_ERROR && last_error() == 4);
}

static void test_config_write_during_session_is_busy(void)
{
  reset_all();
  bring_up_streaming(0);
  int calls = s_configure_calls;
  uint8_t p2 = 2;
  gdfu_proxy_write(GDFU_CHAR_RADIO_CONFIG, &p2, 1);
  assert(s_configure_calls == calls && s_profile == 1);
  assert(status_byte() == GDFU_PROXY_STATUS_BUSY);
  uint8_t pw = 12;
  gdfu_proxy_write(GDFU_CHAR_TX_POWER, &pw, 1);
  assert(s_configure_calls == calls && s_power == 10);
}

static void test_status_reports_flashing_and_rf_busy(void)
{
  reset_all();
  bring_up_streaming(8 * 192);
  uint8_t chunk[192] = {0};
  for (int i = 0; i < 8; ++i) gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizeof(chunk));
  gdfu_proxy_status_t st;
  gdfu_proxy_status(&st);
  assert(st.status == GDFU_PROXY_STATUS_BUSY && st.flashing); // full queue is still flashing
  assert(!st.rf_busy);
  gdfu_proxy_poll(++now); // DATA goes on air
  gdfu_proxy_status(&st);
  assert(st.rf_busy); // screen must not block the ACK window
  finish_tx();
  gdfu_proxy_status(&st);
  assert(st.rf_busy); // waiting for the ACK
  inject(GDFU_PKT_ACK, 0xAABBCCDDu, last_tx().session_id, last_tx().sequence, 192, NULL, 0);
  gdfu_proxy_status(&st);
  assert(!st.rf_busy && st.flashing);
}

static void test_clock_wrap_keeps_timeouts_working(void)
{
  reset_all();
  now = 0xFFFFFFFFu - 5000u;
  inject_beacon(0xAABBCCDDu, 1);
  tick(10000); // crosses zero
  uint8_t disc[GDFU_PROXY_DISCOVERY_MAX_LEN];
  assert(gdfu_proxy_read(GDFU_CHAR_DISCOVERY, disc, sizeof(disc)) > 1 && disc[0] == 1);
  tick(6000);
  assert(gdfu_proxy_read(GDFU_CHAR_DISCOVERY, disc, sizeof(disc)) == 1 && disc[0] == 0);
}

static void test_reboot_to_app_only_when_idle(void)
{
  reset_all();
  uint8_t cmd = GDFU_PROXY_CMD_REBOOT_TO_APP;
  bring_up_streaming(0);
  gdfu_proxy_write(GDFU_CHAR_COMMAND, &cmd, 1);
  assert(!gdfu_proxy_reboot_requested());
  assert(status_byte() == GDFU_PROXY_STATUS_BUSY);

  reset_all();
  assert(!gdfu_proxy_reboot_requested());
  int tx = s_tx_count;
  gdfu_proxy_write(GDFU_CHAR_COMMAND, &cmd, 1);
  assert(gdfu_proxy_reboot_requested());
  gdfu_proxy_poll(++now);
  assert(s_tx_count == tx); // nothing goes on air

  // While the reboot is pending every command and config write is refused: an
  // update started now would be cut off by the reset.
  inject_beacon(0xAABBCCDDu, 1);
  gdfu_proxy_poll(++now);
  uint8_t start[17] = { GDFU_PROXY_CMD_START_DFU, 4 };
  gdfu_proxy_write(GDFU_CHAR_COMMAND, start, sizeof(start));
  gdfu_proxy_poll(++now);
  assert(s_tx_count == tx && status_byte() == GDFU_PROXY_STATUS_BUSY);
  uint8_t profile = 2, power = 14;
  gdfu_proxy_write(GDFU_CHAR_RADIO_CONFIG, &profile, 1);
  assert(status_byte() == GDFU_PROXY_STATUS_BUSY);
  gdfu_proxy_write(GDFU_CHAR_TX_POWER, &power, 1);
  assert(status_byte() == GDFU_PROXY_STATUS_BUSY);
  uint8_t rc[18];
  assert(gdfu_proxy_read(GDFU_CHAR_RADIO_CONFIG, rc, sizeof(rc)) == 18 && rc[0] == 1);
  assert(gdfu_proxy_reboot_requested());

  reset_all();
  assert(!gdfu_proxy_reboot_requested()); // a fresh start forgets the request
}

// Break the receiver from idle. Listening resumes right after the beacon, so
// that restart is already the first failure.
static void break_receiver(void)
{
  s_rx_start_rc = GDFU_RADIO_ERROR;
  inject_beacon(0xAABBCCDDu, 1);
  assert(!s_rx_active);
}

static void test_idle_rx_failures_reinit_radio(void)
{
  reset_all();
  uint8_t profile = 2, power = 14;
  gdfu_proxy_write(GDFU_CHAR_RADIO_CONFIG, &profile, 1);
  gdfu_proxy_write(GDFU_CHAR_TX_POWER, &power, 1);
  gdfu_proxy_poll(++now);
  assert(s_rx_active);

  int calls = s_configure_calls;
  break_receiver();
  tick(48);
  assert(s_configure_calls == calls); // 49 failures
  s_profile = s_power = 0;
  tick(1);
  assert(s_configure_calls == calls + 1); // the 50th
  assert(s_profile == 2 && s_power == 14);
  tick(49);
  assert(s_configure_calls == calls + 1); // the count starts again
  tick(1);
  assert(s_configure_calls == calls + 2);

  // A successful start from the idle poll clears the count.
  tick(49);
  s_rx_start_rc = 0;
  tick(1);
  assert(s_rx_active);
  break_receiver();
  tick(48);
  assert(s_configure_calls == calls + 2);

  // So does the restart after a received frame.
  s_rx_start_rc = 0;
  tick(1);
  inject_beacon(0xAABBCCDDu, 1);
  break_receiver();
  tick(48);
  assert(s_configure_calls == calls + 2);

  // If the reinit fails, the radio stays off until the app resets it.
  s_configure_rc = -1;
  tick(1);
  assert(s_configure_calls == calls + 3);
  s_configure_rc = 0;
  s_rx_start_rc = 0;
  int starts = s_rx_start_calls;
  tick(200);
  assert(s_configure_calls == calls + 3 && s_rx_start_calls == starts);
  cmd(GDFU_PROXY_CMD_RESET_RADIO, NULL, 0);
  tick(2);
  assert(s_rx_active);

  profile = 1;
  power = 10;
  gdfu_proxy_write(GDFU_CHAR_RADIO_CONFIG, &profile, 1);
  gdfu_proxy_write(GDFU_CHAR_TX_POWER, &power, 1);
}

// A radio that fails while the receiver runs keeps DIO1 low, so rx_poll never
// reports it.
static void test_radio_failure_while_listening_reinits_radio(void)
{
  reset_all();
  gdfu_proxy_poll(++now);
  assert(s_rx_active);
  int calls = s_configure_calls, starts = s_rx_start_calls;

  // A healthy radio is only read, once a second, and never while beacons arrive.
  s_health_checks = 0;
  tick(10000);
  assert(s_health_checks == 10);
  assert(s_configure_calls == calls && s_rx_start_calls == starts);
  s_health_checks = 0;
  for (int i = 0; i < 10; ++i)
  {
    inject_beacon(0xAABBCCDDu, 1);
    tick(900);
  }
  assert(s_health_checks == 0);

  s_radio_dead = true;
  s_rx_active = false;
  tick(100);
  assert(s_configure_calls == calls + 1);
  s_radio_dead = false;
  tick(1);
  assert(s_rx_active);
  tick(5000);
  assert(s_configure_calls == calls + 1);

  // An RF operation owns the radio: no check until the receiver is idle again.
  select_target(0xAABBCCDDu);
  cmd(GDFU_PROXY_CMD_START_DFU, NULL, 0);
  tick(1);
  assert(s_tx_active);
  s_health_checks = 0;
  tick(5000);
  assert(s_health_checks == 0);
  reset_all();
}

// ---- authenticated transfer: the proxy only relays (docs/PROTOCOL_AUTH.md) ------
#define KEYED 0xAABBCCDDu
static void inject_auth_beacon(uint32_t target, uint8_t first) // challenge and fingerprint: first, first+1, ...
{
  uint8_t p[22] = { 1, GDFU_CAP_FAST_LINK | GDFU_CAP_AUTH };
  for (uint8_t i = 0; i < 20u; ++i) p[2 + i] = (uint8_t)(first + i);
  inject(GDFU_PKT_BEACON, target, 0, 0, 0, p, sizeof(p));
}
static void expect_target_auth(uint32_t target, uint8_t caps, uint8_t first) // first 0: zero challenge and fingerprint
{
  uint8_t v[GDFU_TARGET_AUTH_SIZE + 1u];
  assert(GDFU_TARGET_AUTH_SIZE == 25u);
  assert(gdfu_proxy_read(GDFU_CHAR_TARGET_AUTH, v, sizeof(v)) == GDFU_TARGET_AUTH_SIZE);
  assert(be32(v) == target && v[4] == caps);
  for (uint8_t i = 0; i < 20u; ++i) assert(v[5 + i] == (first ? (uint8_t)(first + i) : 0u));
}

static void test_discovery_with_16_targets(void)
{
  reset_all();
  for (uint32_t i = 0; i < 16u; ++i)
  {
    uint8_t const beacon[2] = { (uint8_t)(i + 1u), GDFU_CAP_FAST_LINK };
    if (i % 2u) inject_auth_beacon(0x100u + i, 0x10);
    else inject(GDFU_PKT_BEACON, 0x100u + i, 0, 0, 0, beacon, 2);
  }
  uint8_t disc[GDFU_PROXY_DISCOVERY_MAX_LEN + 1u];
  assert(gdfu_proxy_read(GDFU_CHAR_DISCOVERY, disc, GDFU_PROXY_DISCOVERY_MAX_LEN) == 161u);
  assert(disc[0] == 16);
  for (uint32_t i = 0; i < 16u; ++i)
  {
    assert(be32(&disc[1 + 8 * i]) == 0x100u + i);
    assert(disc[1 + 128 + i] == (i % 2u ? 1u : i + 1u));                       // board IDs, where released apps read them
    assert(disc[1 + 144 + i] == (i % 2u ? GDFU_CAP_FAST_LINK | GDFU_CAP_AUTH : GDFU_CAP_FAST_LINK));
  }
  // A smaller buffer drops whole targets, never part of a trailer.
  assert(gdfu_proxy_read(GDFU_CHAR_DISCOVERY, disc, 160u) == 151u && disc[0] == 15);
}

static void test_target_auth_follows_the_selection(void)
{
  reset_all();
  expect_target_auth(0, 0, 0);
  uint8_t small[GDFU_TARGET_AUTH_SIZE - 1u];
  assert(gdfu_proxy_read(GDFU_CHAR_TARGET_AUTH, small, sizeof(small)) == 0u);
  inject_auth_beacon(KEYED, 0x10);
  uint8_t const plain[2] = { 1, GDFU_CAP_FAST_LINK };
  inject(GDFU_PKT_BEACON, 0x01020304u, 0, 0, 0, plain, 2); // released target
  expect_target_auth(0, 0, 0);
  select_target(KEYED);
  expect_target_auth(KEYED, 0x03, 0x10);
  inject_auth_beacon(KEYED, 0x50);
  expect_target_auth(KEYED, 0x03, 0x50);
  select_target(0x01020304u);
  expect_target_auth(0x01020304u, GDFU_CAP_FAST_LINK, 0);

  // Selection cleared by ABORT.
  select_target(KEYED);
  cmd(GDFU_PROXY_CMD_ABORT, NULL, 0);
  gdfu_proxy_poll(++now);
  finish_tx();
  inject(GDFU_PKT_NACK, KEYED, last_tx().session_id, last_tx().sequence, GDFU_NACK_SESSION, NULL, 0);
  expect_target_auth(0, 0, 0);

  // The entry of the selected target expires, then comes back.
  inject_auth_beacon(KEYED, 0x60);
  select_target(KEYED);
  tick(GDFU_PROXY_DISCOVERY_TTL_MS);
  expect_target_auth(KEYED, 0x03, 0x60);
  tick(5); // test_gdfu_proxy_state.c checks the exact limit
  expect_target_auth(0, 0, 0);
  inject_auth_beacon(KEYED, 0x70);
  expect_target_auth(KEYED, 0x03, 0x70);
}

static uint64_t start_sealed(const uint8_t *start)
{
  inject_auth_beacon(KEYED, 0x10);
  select_target(KEYED);
  cmd(GDFU_PROXY_CMD_START_DFU, start, 36);
  gdfu_proxy_poll(++now);
  gdfu_frame_t const f = last_tx();
  assert(f.type == GDFU_PKT_START && f.length == 36 && memcmp(f.payload, start, 36) == 0);
  finish_tx();
  return f.session_id;
}

static void test_sealed_payloads_go_out_unchanged(void)
{
  reset_all();
  uint8_t start[36] = { 4 }, chunk[192];
  for (uint8_t i = 16; i < 36; ++i) start[i] = (uint8_t)(0xE0 + i);
  uint64_t const sid = start_sealed(start);
  inject(GDFU_PKT_ACK, KEYED, sid, 0, 0, NULL, 0);
  gdfu_frame_t f = last_tx();
  // The proxy offers only the fast link, never the target's auth bit.
  assert(f.type == GDFU_PKT_SET_TX_POWER && f.length == 2 && f.payload[1] == GDFU_CAP_FAST_LINK);
  finish_tx();
  uint8_t const agreed = GDFU_CAP_FAST_LINK;
  inject(GDFU_PKT_ACK, KEYED, sid, f.sequence, 0, &agreed, 1);
  assert(status_byte() == GDFU_PROXY_STATUS_STREAMING);
  uint32_t offset = 0;
  uint16_t const sizes[2] = { 22, 192 };
  for (int n = 0; n < 2; ++n)
  {
    for (int i = 0; i < 192; ++i) chunk[i] = (uint8_t)(i * 5 + n);
    gdfu_proxy_write(GDFU_CHAR_DATA_STREAM, chunk, sizes[n]);
    gdfu_proxy_poll(++now);
    f = last_tx();
    assert(f.type == GDFU_PKT_DATA && f.offset == offset && f.length == sizes[n] && memcmp(f.payload, chunk, sizes[n]) == 0);
    finish_tx();
    offset += sizes[n];
    inject(GDFU_PKT_ACK, KEYED, sid, f.sequence, offset, NULL, 0);
    assert(confirmed() == offset);
  }

  // The target answers ABORT with NACK 16: idle at once, selection gone.
  cmd(GDFU_PROXY_CMD_ABORT, NULL, 0);
  gdfu_proxy_poll(++now);
  f = last_tx();
  assert(f.type == GDFU_PKT_ABORT);
  finish_tx();
  inject(GDFU_PKT_NACK, KEYED, sid, f.sequence, GDFU_NACK_AUTH, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_IDLE && last_error() == 0);
  expect_target_auth(0, 0, 0);
}

static void test_auth_nack_to_start_is_reported(void)
{
  reset_all();
  uint8_t const start[36] = { 4 };
  uint64_t const sid = start_sealed(start);
  inject(GDFU_PKT_NACK, KEYED, sid, 0, GDFU_NACK_AUTH, NULL, 0);
  assert(status_byte() == GDFU_PROXY_STATUS_ERROR && last_error() == 16);
  expect_target_auth(0, 0, 0); // failure clears the selection
}

int main(void)
{
#if GDFU_PROFILE_MIN == 2
  // A board without 433 MHz starts on 868 MHz and keeps its radio when the app asks for 433.
  uint8_t const p433 = 1u;
  uint8_t cfg[18];
  gdfu_proxy_start();
  gdfu_proxy_write(GDFU_CHAR_RADIO_CONFIG, &p433, 1);
  assert(s_profile == 2u && s_configure_calls == 1);
  assert(gdfu_proxy_read(GDFU_CHAR_RADIO_CONFIG, cfg, sizeof(cfg)) == 18 && cfg[0] == 2u);
  assert(gdfu_proxy_read(GDFU_CHAR_VERSION_CAPS, cfg, sizeof(cfg)) == 8 && cfg[5] == 0x06); // profiles mask
  puts("gdfu_proxy 868/915 board ok");
  return 0;
#endif
  test_reads_match_contract();
  test_discovery_entries_and_ttl();
  test_rejected_inputs_change_nothing();
  test_happy_path_streams_and_finishes();
  test_finish_forwards_nonzero_flags();
  test_queue_backpressure();
  test_data_retries_fast_then_errors();
  test_legacy_target_gets_single_frames();
  test_fast_link_bursts_with_one_ack();
  test_fast_link_ack_outside_burst_aborts();
  test_start_timeout_retries_and_reports();
  test_start_is_answered_on_any_try();
  test_power_and_finish_go_out_each_second();
  test_start_that_collides_with_the_ack_goes_on();
  test_nack_and_abort_end_the_start_tries();
  test_nack_during_start_reports_target_code();
  test_abort_while_negotiating_sends_rf_abort();
  test_abort_ignores_late_ack_of_cancelled_op();
  test_second_abort_keeps_aborting_over_rf();
  test_disconnect_with_queued_data_aborts_over_rf();
  test_session_expiry_during_streaming();
  test_config_write_during_session_is_busy();
  test_clock_wrap_keeps_timeouts_working();
  test_status_reports_flashing_and_rf_busy();
  test_reboot_to_app_only_when_idle();
  test_idle_rx_failures_reinit_radio();
  test_radio_failure_while_listening_reinits_radio();
  test_discovery_with_16_targets();
  test_target_auth_follows_the_selection();
  test_sealed_payloads_go_out_unchanged();
  test_auth_nack_to_start_is_reported();
  puts("gdfu_proxy ok");
  return 0;
}
