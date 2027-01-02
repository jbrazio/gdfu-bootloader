#include "dfu_transport_radio.h"

#include <stdbool.h>
#include <string.h>

#include "app_error.h"
#include "boards.h"
#include "bootloader.h"
#include "dfu.h"
#include "dfu_init.h"
#include "dfu_transport.h"
#include "dfu_types.h"
#include "gdfu_auth.h"
#include "gdfu_frame.h"
#include "gdfu_radio_hal.h"
#include "gdfu_state.h"
#include "nrf_delay.h"
#include "nrf_error.h"
#include "nrf_ficr.h"
#include "nrf_nvic.h"
#include "nrf_wdt.h"

extern uint32_t board_millis(void);

static gdfu_session_t m_session;
static bool m_done = false;
// Fast link agreed in SET_TX_POWER: DATA replies skip the TCXO restart and the
// proxy may send several DATA frames per ACK. Cleared with the session.
static bool m_fast = false;
// Fast link: a DATA frame with MORE that fails in flash cannot be answered
// (the proxy is still sending the burst and would miss the NACK). The error
// waits here for the burst's last frame, and the rest of the burst is dropped.
// 0 = none. Cleared with the session.
static gdfu_nack_code_t m_burst_fail = 0;
static dfu_start_packet_t m_start_packet;
static uint32_t m_last_beacon_ms;

// Authenticated transfer (docs/PROTOCOL_AUTH.md). Everything below is used only
// when the target holds a key; without one the transport works as it always did.
#define SEALED_START_LEN 36u
#define START_FLAG_FORCE_BL 0x01u // activate a bootloader without the required markers
static gdfu_auth_slot_t m_auth;    // device key, read once on entry
static gdfu_auth_keys_t m_keys;    // keys of the open session, zero otherwise
static uint8_t m_challenge[GDFU_AUTH_CHALLENGE_LEN];
static uint32_t m_challenge_ms;
static bool m_force_bl;            // START_FLAG_FORCE_BL of the open session
static uint32_t m_image_received;  // plain image bytes written in this session

static bool has_key(void) { return m_auth.state != GDFU_AUTH_NO_KEY; }

static void dfu_cb_handler(uint32_t packet, uint32_t result, uint8_t *p_data)
{
  (void)packet;
  (void)p_data;
  APP_ERROR_CHECK(result);
}

static uint32_t get_target_id(void)
{
  /* Stable per-device ID = low 32 bits of the BLE MAC (FICR DEVICEADDR[0]),
   * so it reads as the last 4 MAC bytes in scanners. It must survive the post-FINISH
   * reboot so the app can tell "booted the new application" (beacon gone)
   * from "fell back into the bootloader" (beacon returns with same ID).
   * Deliberate privacy trade-off (requested): the beacon is linkable to the
   * BLE MAC. Upgrade path if unlinkability is ever needed: generate one
   * random value, persist it in a spare UICR word on first boot and return
   * that instead (mind UICR words the MBR/bootloader settings already use). */
  uint32_t mac_lo = NRF_FICR->DEVICEADDR[0];
  return (mac_lo == 0u) ? 0x01020304u : mac_lo;
}

#define GDFU_STR_(x) #x
#define GDFU_STR(x) GDFU_STR_(x)
// Only GFSK builds link this transport, so only they carry the marker; board
// and profile in it keep the beacon ID and RF settings across an update.
static const char m_bl_marker[] =
    "GDFU-RF:b" GDFU_STR(GDFU_BOARD_ID) ":p" GDFU_STR(GDFU_PROFILE);

// This build enforces device keys. The firmware looks for it too.
static const char m_auth_marker[] = "GDFU-AUTH1";

static bool bootloader_image_contains(const char *marker, size_t len)
{
  // Single bank: the bootloader follows the SoftDevice in bank 0.
  uint8_t const *bl = (uint8_t const *)(DFU_BANK_0_REGION_START + m_start_packet.sd_image_size);
  for (uint32_t i = 0; i + len <= m_start_packet.bl_image_size; i++)
  {
    if (memcmp(bl + i, marker, len) == 0)
    {
      return true;
    }
  }
  return false;
}

// A received bootloader must be a GFSK build for this board and RF profile,
// or the target could never be reached over radio again. If this target has a
// key, the new bootloader must enforce it too.
// ponytail: plain marker match, not a signature; the key authenticates the
// sender, and without one any sender can put the text in an image.
static bool bootloader_image_compatible(void)
{
  if (m_start_packet.bl_image_size == 0u)
  {
    return true;
  }
  // sizeof includes the NUL: "p1" must not match "p12".
  return bootloader_image_contains(m_bl_marker, sizeof(m_bl_marker)) &&
         (!has_key() || bootloader_image_contains(m_auth_marker, sizeof(m_auth_marker)));
}

static uint32_t process_start_payload(const uint8_t *payload, uint16_t length)
{
  if (length != sizeof(dfu_start_packet_t))
  {
    return NRF_ERROR_INVALID_LENGTH;
  }
  memcpy(&m_start_packet, payload, sizeof(m_start_packet));

  // Application alone, or SoftDevice with or without bootloader (no app). Reject
  // every other mode before dfu_start_pkt_handle() reaches the shared erase path.
  uint8_t const mode = m_start_packet.dfu_update_mode;
  bool const app_only = (mode == DFU_UPDATE_APP);
  bool const sd_bl = (mode != 0u) && ((mode & ~(DFU_UPDATE_SD | DFU_UPDATE_BL)) == 0u);
  if (!app_only && !sd_bl)
  {
    return NRF_ERROR_NOT_SUPPORTED;
  }
  // A bootloader-only image is staged after the application for USB serial DFU.
  // Over radio the marker check and the FINISH ACK assume bank 0, so the app
  // sends the SoftDevice package (_s140) instead; refuse _nosd before any erase.
  bool const bl_only = (mode == DFU_UPDATE_BL);
  if (bl_only)
  {
    return NRF_ERROR_NOT_SUPPORTED;
  }

  // Bound each size first so the core's three-way sum cannot wrap.
  if (m_start_packet.sd_image_size > DFU_IMAGE_MAX_SIZE_FULL ||
      m_start_packet.bl_image_size > DFU_BL_IMAGE_MAX_SIZE ||
      m_start_packet.app_image_size > DFU_IMAGE_MAX_SIZE_FULL ||
      (sd_bl && m_start_packet.app_image_size != 0u) ||
      ((mode & DFU_UPDATE_SD) != 0u) != (m_start_packet.sd_image_size != 0u) ||
      ((mode & DFU_UPDATE_BL) != 0u) != (m_start_packet.bl_image_size != 0u))
  {
    return NRF_ERROR_DATA_SIZE;
  }

  dfu_update_packet_t pkt;
  memset(&pkt, 0, sizeof(pkt));
  pkt.packet_type = START_PACKET;
  pkt.params.start_packet = &m_start_packet;
  return dfu_start_pkt_handle(&pkt);
}

static uint32_t process_init_payload(const uint8_t *payload, uint16_t length)
{
  uint32_t aligned[(GDFU_MAX_PAYLOAD + 3) / 4];
  memset(aligned, 0, sizeof(aligned));
  memcpy(aligned, payload, length);

  dfu_update_packet_t pkt;
  memset(&pkt, 0, sizeof(pkt));
  pkt.packet_type = INIT_PACKET;
  pkt.params.data_packet.packet_length = (length + 3) / sizeof(uint32_t);
  pkt.params.data_packet.p_data_packet = aligned;

  uint32_t err = dfu_init_pkt_handle(&pkt);
  if (err != NRF_SUCCESS)
  {
    return err;
  }
  return dfu_init_pkt_complete();
}

static uint32_t process_data_payload(const uint8_t *payload, uint16_t length)
{
  if ((length % sizeof(uint32_t)) != 0u)
  {
    return NRF_ERROR_INVALID_LENGTH;
  }

  uint32_t aligned[(GDFU_MAX_PAYLOAD + 3) / 4];
  memcpy(aligned, payload, length);

  dfu_update_packet_t pkt;
  memset(&pkt, 0, sizeof(pkt));
  pkt.packet_type = DATA_PACKET;
  pkt.params.data_packet.packet_length = length / sizeof(uint32_t);
  pkt.params.data_packet.p_data_packet = aligned;
  return dfu_data_pkt_handle(&pkt);
}

// fast: answer without the TCXO restart; only for DATA in a fast-link session.
static void send_reply(const gdfu_frame_t *rx, gdfu_packet_type_t type, uint32_t offset,
                       const uint8_t *payload, uint16_t length, bool fast)
{
  gdfu_frame_t tx;
  memset(&tx, 0, sizeof(tx));
  tx.type = type;
  tx.profile = GDFU_PROFILE;
  tx.target_id = rx->target_id;
  tx.session_id = rx->session_id;
  tx.sequence = rx->sequence;
  tx.offset = offset;
  tx.length = length;
  if (length > 0u)
  {
    memcpy(tx.payload, payload, length);
  }

  uint8_t raw[GDFU_MAX_FRAME_SIZE];
  size_t len = 0;
  if (gdfu_frame_encode(&tx, raw, sizeof(raw), &len))
  {
    gdfu_radio_send_ex(raw, len, GDFU_DATA_ACK_TIMEOUT_MS, fast);
  }
}

static void send_ack(const gdfu_frame_t *rx, uint32_t confirmed_offset)
{
  send_reply(rx, GDFU_PKT_ACK, confirmed_offset, NULL, 0u, false);
}

static void send_nack(const gdfu_frame_t *rx, gdfu_nack_code_t code)
{
  send_reply(rx, GDFU_PKT_NACK, code, NULL, 0u, false);
}

static void finish_ack_window(const gdfu_frame_t *finish, uint32_t confirmed_offset)
{
  uint32_t remaining_ms = GDFU_FINISH_ACK_WINDOW_MS;
  while (remaining_ms > 0u)
  {
    uint8_t rx_raw[GDFU_MAX_FRAME_SIZE];
    size_t rx_len = 0;
    uint32_t const started_ms = board_millis();
    int rc = gdfu_radio_recv(rx_raw, sizeof(rx_raw), &rx_len, remaining_ms);
    uint32_t const elapsed_ms = board_millis() - started_ms;
    if (elapsed_ms >= remaining_ms)
    {
      return;
    }
    remaining_ms -= elapsed_ms;
    if (rc != 0 || rx_len == 0u)
    {
      continue;
    }

    gdfu_frame_t retry;
    if (gdfu_frame_decode(rx_raw, rx_len, &retry) &&
        retry.type == GDFU_PKT_FINISH &&
        retry.target_id == finish->target_id &&
        retry.session_id == finish->session_id &&
        retry.sequence == finish->sequence)
    {
      send_ack(&retry, confirmed_offset);
    }
  }
}

static void new_challenge(void)
{
  if (has_key())
  {
    gdfu_port_random(m_challenge, sizeof(m_challenge));
    m_challenge_ms = board_millis();
  }
}

// Only while advertising: the challenge never changes while a session is open.
static void expire_challenge(void)
{
  if ((board_millis() - m_challenge_ms) >= GDFU_CHALLENGE_LIFETIME_MS)
  {
    new_challenge();
  }
}

// START on an advertising target with a key. Changes nothing but m_keys and
// m_force_bl. The tag does not cover the header, so a wrong profile or session
// ID is refused here, before it can have any effect.
static bool start_authentic(const gdfu_frame_t *frame)
{
  uint8_t const *const p = frame->payload;
  expire_challenge();
  if (m_auth.state != GDFU_AUTH_ACTIVE || frame->length != SEALED_START_LEN ||
      frame->profile != GDFU_PROFILE || frame->session_id == 0u ||
      (p[16] & (uint8_t)~START_FLAG_FORCE_BL) != 0u || (p[17] | p[18] | p[19]) != 0u)
  {
    return false;
  }
  gdfu_auth_derive(m_auth.key, m_challenge, &p[20], m_session.target_id, &m_keys);
  if (!gdfu_auth_check(&m_keys, GDFU_PKT_START, 0u, p, SEALED_START_LEN))
  {
    gdfu_auth_wipe(&m_keys);
    return false;
  }
  m_force_bl = (p[16] & START_FLAG_FORCE_BL) != 0u;
  return true;
}

static bool image_complete(void)
{
  // >=: the sender pads the last chunk to a multiple of 4.
  return m_image_received >= m_start_packet.sd_image_size + m_start_packet.bl_image_size + m_start_packet.app_image_size;
}

static void recover_session(void)
{
  /* Session overrides are volatile: every recovery returns to compiled power. */
  if (gdfu_radio_set_tx_power(GDFU_DEFAULT_TX_POWER_DBM) != 0)
  {
    /* A failed SPI write must not leave the raised session power latched:
     * a full radio init reapplies the compiled default. */
    (void)gdfu_radio_init();
  }
  m_fast = false;
  m_burst_fail = 0;
  gdfu_auth_wipe(&m_keys);
  new_challenge();
  gdfu_session_recover(&m_session);
  gdfu_session_advertise(&m_session);
  m_last_beacon_ms = board_millis() - GDFU_BEACON_INTERVAL_MS; // beacon at once
}

static void send_beacon(uint32_t target_id)
{
  gdfu_frame_t tx;
  memset(&tx, 0, sizeof(tx));
  tx.type = GDFU_PKT_BEACON;
  tx.profile = GDFU_PROFILE;
  tx.target_id = target_id;
  tx.sequence = 0u;
  tx.offset = 0u;
  tx.length = 2u;
  tx.payload[0] = GDFU_BOARD_ID;
  tx.payload[1] = GDFU_CAP_FAST_LINK | GDFU_CAP_AUTH_SUPPORTED;
  if (has_key())
  {
    tx.length = 22u;
    tx.payload[1] |= GDFU_CAP_AUTH;
    memcpy(&tx.payload[2], m_challenge, sizeof(m_challenge));
    memcpy(&tx.payload[18], m_auth.fingerprint, sizeof(m_auth.fingerprint)); // zero when locked
  }

  uint8_t raw[GDFU_MAX_FRAME_SIZE];
  size_t len = 0;
  if (gdfu_frame_encode(&tx, raw, sizeof(raw), &len))
  {
    gdfu_radio_send(raw, len, 100);
  }
}

uint32_t dfu_transport_radio_update_start(void)
{
  if (gdfu_radio_init() != 0)
  {
    return NRF_ERROR_INTERNAL;
  }

  uint32_t target_id = get_target_id();
  gdfu_session_init(&m_session, target_id);
  gdfu_session_advertise(&m_session);
  dfu_register_callback(dfu_cb_handler);
  m_done = false;
  gdfu_auth_select((const uint32_t *)NRF_UICR->CUSTOMER, &m_auth);
  new_challenge();

  uint8_t rx_raw[GDFU_MAX_FRAME_SIZE];
  uint32_t last_session_ms = 0; // last frame of the open session; set on START

  // An accepted START is the point of no return: it erases the app slot. Before
  // it, also after a refused START, an idle target can safely go back to the app.
  uint32_t const entered_ms = board_millis();
  m_last_beacon_ms = entered_ms - GDFU_BEACON_INTERVAL_MS; // beacon at once
  bool upload_attempted = false;

  bool led_advertising = true; // main.c set STATE_GFSK_ADVERTISING before entry
  while (!m_done)
  {
    // Feed the watchdog in case the application enabled it: it keeps running
    // through a soft reset and cannot be stopped.
    if (nrf_wdt_started(NRF_WDT))
    {
      for (uint8_t i = 0; i < 8; i++) nrf_wdt_reload_request_set(NRF_WDT, i);
    }

    // Idle clock: time since the last frame of this session, so other traffic
    // on the channel can neither end a session early nor keep it open. Checked
    // before the receive window, never between a received frame and its handling.
    if (m_session.state == GDFU_STATE_RECEIVING &&
        (board_millis() - last_session_ms) >= GDFU_SESSION_TIMEOUT_MS)
    {
      recover_session();
    }

    bool const advertising = (m_session.state == GDFU_STATE_ADVERTISING);
    if (advertising && !upload_attempted &&
        (board_millis() - entered_ms) >= GDFU_IDLE_TIMEOUT_MS &&
        bootloader_app_is_valid())
    {
      gdfu_radio_sleep();
      NRF_POWER->GPREGRET = DFU_MAGIC_SKIP;
      NVIC_SystemReset();
    }
    if (advertising != led_advertising)
    {
      // Beacon blink only while idling for a connection; otherwise stock LED.
      led_advertising = advertising;
      led_state(advertising ? STATE_GFSK_ADVERTISING : STATE_BLE_DISCONNECTED);
    }
    uint32_t timeout_ms = GDFU_DATA_ACK_TIMEOUT_MS;
    if (advertising)
    {
      if (has_key())
      {
        expire_challenge();
      }
      // Beacon on the interval only, never in answer to a received frame: it
      // would collide with the reply of the target that frame was for.
      // One clock read, so the time left stays in 1..GDFU_BEACON_INTERVAL_MS.
      uint32_t const now_ms = board_millis();
      if (now_ms - m_last_beacon_ms >= GDFU_BEACON_INTERVAL_MS)
      {
        m_last_beacon_ms = now_ms;
        send_beacon(target_id);
      }
      timeout_ms = GDFU_BEACON_INTERVAL_MS - (now_ms - m_last_beacon_ms);
    }

    size_t rx_len = 0;
    int rc = gdfu_radio_recv(rx_raw, sizeof(rx_raw), &rx_len, timeout_ms);

    if (rc != 0 || rx_len == 0)
    {
      continue;
    }

    gdfu_frame_t frame;
    if (!gdfu_frame_decode(rx_raw, rx_len, &frame))
    {
      continue;
    }

    // Not for us (other devices' beacons, START/DATA/FINISH for another
    // target): stay silent. A NACK echoes the frame's target_id/session_id,
    // so the proxy would take it as that other device's answer.
    if (frame.target_id != target_id)
    {
      continue;
    }

    if (frame.type == GDFU_PKT_START)
    {
      // Every state but an open session, which cannot start another one below.
      if (has_key() && m_session.state != GDFU_STATE_RECEIVING && !start_authentic(&frame))
      {
        send_nack(&frame, GDFU_NACK_AUTH);
        continue;
      }
      // Retried START for the session we already opened (our ACK was lost):
      // re-ACK instead of reporting BUSY and killing a transfer that started.
      if (m_session.state == GDFU_STATE_RECEIVING && m_session.session_id != 0u &&
          frame.session_id == m_session.session_id)
      {
        send_ack(&frame, m_session.confirmed_offset);
        if (!has_key())
        {
          last_session_ms = board_millis();
        }
        continue;
      }
      // A proxy reset loses its session but leaves this single-bank DFU core
      // in RX_DATA/RDY after an incomplete transfer. A new START at byte zero
      // is a fresh transaction, so reset the volatile core before validating
      // it. Only do this while advertising: START during an active session is
      // rejected below and cannot discard in-progress state.
      if (m_session.state == GDFU_STATE_ADVERTISING)
      {
        uint32_t const reset_err = dfu_init();
        if (reset_err != NRF_SUCCESS)
        {
          // dfu_init() fails only in flash storage setup; don't leak the raw
          // NRF_ERROR_* value into the NACK code space.
          send_nack(&frame, GDFU_NACK_FLASH);
          recover_session();
          continue;
        }
      }
      gdfu_result_t const accept_res =
          gdfu_session_accept(&m_session, frame.target_id, frame.profile, frame.session_id);
      if (accept_res != GDFU_OK)
      {
        send_nack(&frame, accept_res == GDFU_ERR_STATE ? GDFU_NACK_BUSY : GDFU_NACK_PROFILE);
        continue;
      }
      uint16_t const start_len = has_key() ? (uint16_t)sizeof(dfu_start_packet_t) : frame.length;
      if (process_start_payload(frame.payload, start_len) != NRF_SUCCESS)
      {
        send_nack(&frame, GDFU_NACK_IMAGE_META);
        recover_session();
        continue;
      }
      upload_attempted = true;
      m_fast = false;
      m_image_received = 0u;
      send_ack(&frame, 0u);
      last_session_ms = board_millis();
      continue;
    }

    if (frame.session_id != m_session.session_id || m_session.session_id == 0u)
    {
      send_nack(&frame, GDFU_NACK_SESSION);
      continue;
    }

    // Valid session traffic: any frame carrying our session ID restarts the
    // idle clock (whether or not the command itself validates). With a key
    // only DATA that advances the offset does, further down: anyone can send
    // the other frames.
    if (!has_key())
    {
      last_session_ms = board_millis();
    }

    if (frame.type == GDFU_PKT_SET_TX_POWER)
    {
      if (!gdfu_session_active(&m_session, frame.session_id))
      {
        send_nack(&frame, GDFU_NACK_SESSION);
        continue;
      }
      // Not authenticated, so with a key it counts only until DATA starts.
      if (has_key() && m_session.confirmed_offset != 0u)
      {
        send_nack(&frame, GDFU_NACK_SEQUENCE);
        continue;
      }
      // [dBm] or [dBm][capabilities]; the second byte comes only from a
      // proxy that saw GDFU_CAP_FAST_LINK in our beacon.
      if (frame.length < 1u || frame.length > 2u || !gdfu_tx_power_valid(frame.payload[0]))
      {
        send_nack(&frame, GDFU_NACK_MALFORMED);
        continue;
      }
      if (gdfu_radio_set_tx_power(frame.payload[0]) != 0)
      {
        send_nack(&frame, GDFU_NACK_RADIO);
        continue;
      }
      if (frame.length == 2u)
      {
        // Echo the capabilities we take on. This ACK still uses the old
        // timing: the proxy switches only once it has it.
        uint8_t const agreed = frame.payload[1] & GDFU_CAP_FAST_LINK;
        send_reply(&frame, GDFU_PKT_ACK, m_session.confirmed_offset, &agreed, 1u, false);
        m_fast = agreed != 0u;
      }
      else
      {
        send_ack(&frame, m_session.confirmed_offset);
        m_fast = false;
      }
      continue;
    }

    if (frame.type == GDFU_PKT_DATA)
    {
      uint16_t plain_len = frame.length;
      if (has_key())
      {
        // A bad tag is a frame that never arrived: no reply, no state change.
        if (!gdfu_auth_check(&m_keys, GDFU_PKT_DATA, frame.offset, frame.payload, frame.length))
        {
          continue;
        }
        plain_len = (uint16_t)(frame.length - GDFU_AUTH_TAG_LEN);
      }
      // Fast link: MORE means another DATA frame is already on its way, so
      // stay silent and keep listening; the burst's last frame gets one ACK
      // carrying the confirmed offset.
      bool const more = m_fast && (frame.flags & GDFU_FLAG_MORE) != 0u;
      if (m_burst_fail != 0)
      {
        // Earlier frame of this burst failed: nothing more goes to flash.
        // The burst's last frame (or its retry, sent alone) carries the answer.
        if (more)
        {
          continue;
        }
        send_reply(&frame, GDFU_PKT_NACK, m_burst_fail, NULL, 0u, m_fast);
        recover_session();
        continue;
      }
      uint32_t const confirmed_offset = m_session.confirmed_offset;
      gdfu_data_result_t data_res = gdfu_session_data(&m_session, frame.session_id,
                                                      frame.sequence, frame.offset,
                                                      frame.length);
      if (data_res.result != GDFU_OK)
      {
        if (more)
        {
          continue;
        }
        if (m_fast && data_res.result == GDFU_ERR_OFFSET)
        {
          // An earlier frame of the burst was lost: report how far we got
          // and the proxy resends from there.
          send_reply(&frame, GDFU_PKT_ACK, m_session.confirmed_offset, NULL, 0u, true);
          continue;
        }
        send_reply(&frame, GDFU_PKT_NACK, GDFU_NACK_SEQUENCE, NULL, 0u, m_fast);
        continue;
      }
      if (!data_res.duplicate)
      {
        last_session_ms = board_millis();
        if (has_key())
        {
          gdfu_auth_crypt(&m_keys, frame.offset, frame.payload, plain_len);
        }
        uint32_t dfu_err;
        if (confirmed_offset == 0u && frame.offset == 0u)
        {
          /* First DATA frame carries the init packet (device metadata + CRC16). */
          dfu_err = process_init_payload(frame.payload, plain_len);
          if (dfu_err != NRF_SUCCESS)
          {
            send_reply(&frame, GDFU_PKT_NACK, GDFU_NACK_FLASH, NULL, 0u, m_fast);
            recover_session();
            continue;
          }
        }
        else
        {
          dfu_err = process_data_payload(frame.payload, plain_len);
          if (dfu_err != NRF_SUCCESS && dfu_err != NRF_ERROR_INVALID_LENGTH)
          {
            if (more)
            {
              m_burst_fail = GDFU_NACK_FLASH;
              continue;
            }
            send_reply(&frame, GDFU_PKT_NACK, GDFU_NACK_FLASH, NULL, 0u, m_fast);
            recover_session();
            continue;
          }
          if ((plain_len % sizeof(uint32_t)) == 0u) // else process_data_payload() wrote nothing
          {
            m_image_received += plain_len;
          }
        }
      }
      if (!more)
      {
        send_reply(&frame, GDFU_PKT_ACK, data_res.confirmed_offset, NULL, 0u, m_fast);
      }
      continue;
    }

    if (frame.type == GDFU_PKT_FINISH)
    {
      if (has_key() && !image_complete())
      {
        send_nack(&frame, GDFU_NACK_SEQUENCE);
        continue;
      }
      // With a key the authenticated START decides; this frame is not authenticated.
      bool const force_bl = has_key() ? m_force_bl
                                      : frame.length == 1u && (frame.payload[0] & GDFU_FINISH_FORCE_BL);
      // Always validate (CRC16 + SDK state to WAIT_4_ACTIVATE); force skips only the marker.
      bool const valid = dfu_image_validate() == NRF_SUCCESS;
      if (valid && !force_bl && !bootloader_image_compatible())
      {
        // CRC is fine, but the image would cost this target its radio DFU.
        // The proxy may override with GDFU_FINISH_FORCE_BL (user-confirmed downgrade).
        send_nack(&frame, GDFU_NACK_BL_INCOMPATIBLE);
        recover_session();
      }
      else if (dfu_image_activate() == NRF_SUCCESS)
      {
        gdfu_auth_wipe(&m_keys);
        send_ack(&frame, m_session.confirmed_offset);
        finish_ack_window(&frame, m_session.confirmed_offset);
        m_done = true;
      }
      else
      {
        send_nack(&frame, GDFU_NACK_IMAGE_CRC);
        recover_session();
      }
      continue;
    }

    if (frame.type == GDFU_PKT_ABORT)
    {
      if (has_key())
      {
        // Anyone can send it. The NACK lets the proxy go idle; the idle clock
        // ends the session here.
        send_nack(&frame, GDFU_NACK_AUTH);
        continue;
      }
      send_ack(&frame, 0u);
      recover_session();
      continue;
    }
  }

  gdfu_radio_sleep();
  NVIC_SystemReset();
  return NRF_SUCCESS;
}

uint32_t dfu_transport_radio_close(void)
{
  gdfu_radio_sleep();
  return NRF_SUCCESS;
}
