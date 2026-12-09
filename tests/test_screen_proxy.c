#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "screen_proxy_logic.h"

int main(void)
{
  // Progress bar width in pixels for a 100 px bar.
  assert(screen_proxy_progress_px(0u, 0u, 100u) == 0u);        // unknown total → empty
  assert(screen_proxy_progress_px(50u, 100u, 100u) == 50u);
  assert(screen_proxy_progress_px(150u, 100u, 100u) == 100u);  // confirmed > total → full, no overflow
  assert(screen_proxy_progress_px(UINT32_MAX - 1u, UINT32_MAX, 100u) == 99u); // wide math, no wrap
  assert(screen_proxy_progress_px(1u, UINT32_MAX, 100u) == 0u);

  // Redraw throttle: dirty + 100 ms idle, 2000 ms while streaming; wraps.
  assert(!screen_proxy_should_redraw(false, false, 1000u, 0u));          // clean
  assert(!screen_proxy_should_redraw(true, false, 1000u, 1050u));        // too soon
  assert(screen_proxy_should_redraw(true, false, 1000u, 1100u));
  assert(!screen_proxy_should_redraw(true, true, 1000u, 2999u));
  assert(screen_proxy_should_redraw(true, true, 1000u, 3000u));
  assert(screen_proxy_should_redraw(true, false, UINT32_MAX - 10u, 95u)); // clock wrap
  puts("screen_proxy_logic ok");
  return 0;
}
