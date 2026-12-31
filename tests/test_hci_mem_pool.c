#include <assert.h>
#include <stdlib.h>
#include "sdk_common.h"
#include "hci_mem_pool.h"

static uint8_t *receive(void) {
  void *produced;
  uint8_t *extracted;
  uint32_t length;
  if (hci_mem_pool_rx_produce(20, &produced) != NRF_SUCCESS) return NULL;
  assert(hci_mem_pool_rx_data_size_set(20) == NRF_SUCCESS);
  assert(hci_mem_pool_rx_extract(&extracted, &length) == NRF_SUCCESS);
  assert(extracted == produced && length == 20);
  return extracted;
}

int main(void) {
  // Releasing the second buffer before the first must not free the third.
  hci_mem_pool_open();
  uint8_t *a = receive(), *b = receive(), *c = receive();
  assert(hci_mem_pool_rx_consume(b) == NRF_SUCCESS);
  assert(hci_mem_pool_rx_consume(a) == NRF_SUCCESS);
  assert(hci_mem_pool_rx_consume(c) == NRF_SUCCESS);

  // Any release order: a buffer is reusable once it and all older ones are released.
  hci_mem_pool_open();
  uint8_t *held[HCI_RX_BUF_QUEUE_SIZE]; // oldest first, NULL once released
  unsigned count = 0;
  srand(1);
  for (int step = 0; step < 100000; step++) {
    if (rand() % 2) {
      uint8_t *buffer = receive();
      assert((buffer == NULL) == (count == HCI_RX_BUF_QUEUE_SIZE));
      if (buffer) held[count++] = buffer;
    } else if (count) {
      unsigned pick = (unsigned)rand() % count;
      if (!held[pick]) continue;
      assert(hci_mem_pool_rx_consume(held[pick]) == NRF_SUCCESS);
      held[pick] = NULL;
      unsigned done = 0;
      while (done < count && !held[done]) done++;
      for (unsigned i = done; i < count; i++) held[i - done] = held[i];
      count -= done;
    }
  }
  return 0;
}
