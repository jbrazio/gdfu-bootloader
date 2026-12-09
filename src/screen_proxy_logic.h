#ifndef SCREEN_PROXY_LOGIC_H
#define SCREEN_PROXY_LOGIC_H

// Host-testable arithmetic for the proxy status page (screen.c draws it).
#include <stdbool.h>
#include <stdint.h>

#define SCREEN_PROXY_IDLE_REDRAW_MS 100u
#define SCREEN_PROXY_STREAMING_REDRAW_MS 2000u

static inline uint32_t screen_proxy_progress_px(uint32_t confirmed, uint32_t total, uint32_t width_px)
{
  if (total == 0u) return 0u;
  if (confirmed >= total) return width_px;
  return (uint32_t)(((uint64_t) confirmed * width_px) / total);
}

static inline bool screen_proxy_should_redraw(bool dirty, bool streaming, uint32_t last_ms, uint32_t now_ms)
{
  if (!dirty) return false;
  uint32_t const interval = streaming ? SCREEN_PROXY_STREAMING_REDRAW_MS : SCREEN_PROXY_IDLE_REDRAW_MS;
  return (uint32_t)(now_ms - last_ms) >= interval;
}

#endif
