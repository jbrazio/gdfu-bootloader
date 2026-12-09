#include <assert.h>

#include "gdfu_state.h"

int main(void)
{
  gdfu_session_t session;
  gdfu_data_result_t data;

  gdfu_session_init(&session, 0x01020304u);
  assert(gdfu_session_advertise(&session) == GDFU_OK);
  assert(gdfu_session_accept(&session, 0x01020305u, GDFU_PROFILE, 1u) == GDFU_ERR_TARGET);
  assert(gdfu_session_accept(&session, 0x01020304u, GDFU_PROFILE, 1u) == GDFU_OK);
  // A START while a session is open is a state error (NACKed as "busy"), not a profile one.
  assert(gdfu_session_accept(&session, 0x01020304u, GDFU_PROFILE, 2u) == GDFU_ERR_STATE);

  data = gdfu_session_data(&session, 2u, 0u, 0u, 16u);
  assert(data.result == GDFU_ERR_SESSION);
  data = gdfu_session_data(&session, 1u, 0u, 0u, 16u);
  assert(data.result == GDFU_OK);
  assert(data.confirmed_offset == 16u);
  data = gdfu_session_data(&session, 1u, 0u, 0u, 16u);
  assert(data.result == GDFU_OK);
  assert(data.duplicate);
  assert(data.confirmed_offset == 16u);
  data = gdfu_session_data(&session, 1u, 1u, 32u, 16u);
  assert(data.result == GDFU_ERR_OFFSET);

  assert(!gdfu_tx_power_valid(9u));
  assert(gdfu_tx_power_valid(10u));
  assert(gdfu_tx_power_valid(22u));
  assert(!gdfu_tx_power_valid(23u));
  assert(gdfu_session_active(&session, 1u));
  assert(!gdfu_session_active(&session, 2u));

  gdfu_session_recover(&session);
  assert(session.state == GDFU_STATE_IDLE);
  assert(session.confirmed_offset == 0u);
  // Hundreds of short receive returns do not consume a 30-second window.
  for (uint32_t elapsed = 0; elapsed < 1000; ++elapsed)
    assert(!gdfu_session_idle_expired(100u + elapsed, 100u));
  assert(!gdfu_session_idle_expired(30099u, 100u));
  assert(gdfu_session_idle_expired(30100u, 100u));
  // Resetting the last-activity timestamp starts a fresh window.
  assert(!gdfu_session_idle_expired(30100u, 30000u));
  // The clock may wrap while a session is idle.
  uint32_t const near_wrap = UINT32_MAX - 100u;
  assert(!gdfu_session_idle_expired(near_wrap + 29999u, near_wrap));
  assert(gdfu_session_idle_expired(near_wrap + 30000u, near_wrap));
  return 0;
}
