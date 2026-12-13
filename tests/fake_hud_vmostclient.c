// Host-only stand-in for libvmostclient with a HUDTerminal 82/00 and a Vehicle
// 05/00 behind it, for f54-most-probe's registry/vehicle/timing/palette modes.
// Every Packetizer call is answered with ResultAck on flush; fill colour
// FAKE_HUD_REFUSE_COLOUR (if set) is answered with ErrorAck.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef void (*callback_t)(void*, void*);
struct msg {
  uint16_t address;
  uint8_t fblock, instance;
  uint16_t function, reserved;
  uint32_t operation;
  uint16_t length, reserved2;
  const uint8_t* data;
  uint32_t channel;
};
struct event { struct msg m; uint8_t bytes[16]; };
static callback_t callback;
static void* user;
static int fds[2] = {-1, -1};
static struct event queue[512], held[512];
static int queued, holding;

static void push(struct event* list, int* n, uint8_t fb, uint16_t fkt, uint32_t op,
                 const uint8_t* data, uint16_t len) {
  if (*n >= 512) return;
  struct event* e = &list[(*n)++];
  memset(e, 0, sizeof(*e));
  e->m.address = fb == 0x82 ? 0x0101 : 0x0100;
  e->m.fblock = fb; e->m.function = fkt; e->m.operation = op; e->m.length = len;
  memcpy(e->bytes, data, len);
  if (list == queue && write(fds[1], "x", 1) != 1) abort();
}

int vmostConnect(callback_t cb, void* context, int flags) {
  (void)flags;
  callback = cb; user = context;
  return pipe(fds);
}
int vmostFblockShadowRegister(uint8_t fblock, uint8_t instance) {
  (void)instance;
  static const uint8_t rpm[] = {0x0c, 0x80};
  if (fblock == 0x05) for (int i = 0; i < 5; ++i) push(queue, &queued, 0x05, 0xcd0, 0xc, rpm, 2);
  return 0;
}
int vmostFblockShadowDeregister(uint8_t fblock, uint8_t instance) {
  (void)fblock; (void)instance;
  return 0;
}
int vmostFileDescriptorGet(int* fd) { *fd = fds[0]; return 0; }
int vmostMostMsgSend(void* raw) {
  const struct msg* m = raw;
  static const uint8_t registry[] = {0x01, 0x00, 0x02, 0x00, 0x01, 0x01, 0x82, 0x00,
                                     0x01, 0x00, 0x05, 0x00};
  static const uint8_t two[] = {0x00, 0x05};
  if (m->fblock == 0x02) {
    push(queue, &queued, 0x02, m->function, 0xc, registry, sizeof(registry));
  } else if (m->channel == 2) {
    const char* refuse = getenv("FAKE_HUD_REFUSE_COLOUR");
    const int bad = refuse != NULL && m->function == 0x21b && m->length >= 3 &&
                    m->data[2] == atoi(refuse);
    push(held, &holding, m->fblock, m->function, bad ? 0xf : 0xd, m->data, 2);  // answer = handle
  } else if (m->operation == 1) {
    push(queue, &queued, m->fblock, m->function, 0xc, two, 2);
  }
  return 0;
}
int vmostMostPacketizerFlush(uint16_t a, uint8_t fb, uint8_t inst, uint16_t fkt, uint32_t op) {
  (void)a; (void)fb; (void)inst; (void)fkt; (void)op;
  if (getenv("FAKE_HUD_NO_ACKS") != NULL) holding = 0;  // a HUD that only gives RxComplete
  for (int i = 0; i < holding; ++i)
    push(queue, &queued, held[i].m.fblock, held[i].m.function, held[i].m.operation, held[i].bytes, held[i].m.length);
  holding = 0;
  static const uint8_t none[1] = {0};
  push(queue, &queued, 0xf1, 0x005, 0xc, none, 0);  // Packetizer RxComplete
  return 0;
}
int vmostProcessMessages(void) {
  char drain[512];
  const int n = queued;
  if (n > 0 && read(fds[0], drain, (size_t)n) < 0) return -1;
  queued = 0;
  for (int i = 0; i < n; ++i) {
    queue[i].m.data = queue[i].bytes;
    callback(&queue[i].m, user);
  }
  return 0;
}
int vmostDisconnect(void) { close(fds[0]); close(fds[1]); return 0; }
