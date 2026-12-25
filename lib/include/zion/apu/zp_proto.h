/**
 * @file zp_proto.h
 * @brief Shared versioned framing header for the Zion APU <-> RPU IPC benchmark app.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 *
 * This file is duplicated byte-for-byte in Zion-APU and Zion-RPU. The frame layout is
 * endian-neutral (little-endian on the wire) and carries type, sequence, length and a
 * CRC32 over the header (crc field zeroed) plus payload.
 */
#ifndef ZION_ZP_PROTO_H
#define ZION_ZP_PROTO_H

#include <stddef.h>
#include <stdint.h>

// clang-format off

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __cplusplus
#define ZP_NULL nullptr
#else
#define ZP_NULL NULL
#endif

#define ZP_MAGIC 0x5A503031u /* "ZP01" */
#define ZP_VERSION 1u
#define ZP_HDR_SIZE 28u
#define ZP_MAX_PAYLOAD 4096u
#define ZP_REASON_MAX 160u
#define ZP_ENDPOINT_NAME "zion-bench"
/* RPMsg endpoint address for the benchmark service. TODO(verify) on target with rpmsg_char/OpenAMP. */
#define ZP_RPU_EPT_ADDR 1026u
#define ZP_APU_EPT_ADDR 0xFFFFFFFFu /* RPMSG_ADDR_ANY: let the kernel assign */

enum zp_msg_type {
    ZP_MSG_HELLO = 1,
    ZP_MSG_HELLO_ACK = 2,
    ZP_MSG_START = 3,
    ZP_MSG_START_ACK = 4,
    ZP_MSG_DATA = 5,
    ZP_MSG_DATA_ACK = 6,
    ZP_MSG_END = 7,
    ZP_MSG_END_ACK = 8,
    ZP_MSG_RESULT = 9,
    ZP_MSG_ABORT = 10,
    ZP_MSG_PING = 11,
    ZP_MSG_PONG = 12
};

/* Method IDs follow the task list order. */
enum zp_method_id {
    ZP_METHOD_IPI_IRQ = 1,
    ZP_METHOD_IPI_POLL = 2,
    ZP_METHOD_IPI_MSG = 3,
    ZP_METHOD_OCM = 4,
    ZP_METHOD_TCM = 5,
    ZP_METHOD_DDR = 6,
    ZP_METHOD_RPMSG = 7,
    ZP_METHOD_LIBMETAL = 8,
    ZP_METHOD_BRAM = 9,
    ZP_METHOD_AXI_MAILBOX = 10,
    ZP_METHOD_AXIS_FIFO = 11,
    ZP_METHOD_AXI_DMA = 12,
    ZP_METHOD_COUNT = 12
};

enum zp_direction {
    ZP_DIR_APU2RPU = 0,
    ZP_DIR_RPU2APU = 1,
    ZP_DIR_BOTH = 2
};

enum zp_test_kind {
    ZP_TEST_SEND = 0,
    ZP_TEST_PING = 1,
    ZP_TEST_STREAM = 2,
    ZP_TEST_BENCH = 3,
    ZP_TEST_STRESS = 4
};

enum zp_flags {
    ZP_FLAG_NONE = 0,
    ZP_FLAG_IRQ = 1u << 0,
    ZP_FLAG_POLLED = 1u << 1,
    ZP_FLAG_DOORBELL = 1u << 2
};

enum zp_status {
    ZP_OK = 0,
    ZP_ERR_ARG = -1,
    ZP_ERR_CRC = -2,
    ZP_ERR_VERSION = -3,
    ZP_ERR_BOUNDS = -4,
    ZP_ERR_UNAVAILABLE = -5,
    ZP_ERR_TIMEOUT = -6,
    ZP_ERR_IO = -7,
    ZP_ERR_STATE = -8,
    ZP_ERR_BUSY = -9,
    ZP_ERR_CORRUPT = -10
};

/* On-wire header (also used as an in-memory value; fields are host-endian here and are
 * serialized little-endian by zp_hdr_serialize/parse). */
typedef struct {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint16_t flags;
    uint16_t method;
    uint16_t reserved;
    uint32_t seq;
    uint32_t session;
    uint32_t len;
    uint32_t crc32;
} zp_hdr_t;

typedef struct {
    uint8_t role;
    uint8_t reserved[3];
    uint32_t version;
} zp_hello_t;

typedef struct {
    uint32_t test;
    uint32_t method;
    uint32_t size;
    uint32_t count;
    uint32_t rate_pps;
    uint32_t direction;
    uint32_t timeout_ms;
    uint32_t flags;
} zp_start_t;

typedef struct {
    int32_t result;
    uint32_t max_payload;
    char reason[ZP_REASON_MAX];
} zp_start_ack_t;

typedef struct {
    uint32_t sent;
    uint32_t received;
    uint32_t lost;
    uint32_t corrupted;
    uint32_t timeouts;
    int32_t last_result;
    uint64_t bytes;
    uint64_t duration_us;
    uint64_t min_us;
    uint64_t avg_us;
    uint64_t p99_us;
    uint64_t max_us;
} zp_result_t;


/* Shared-memory ring used by the shared-memory methods (OCM/TCM/DDR/IPI ring/libmetal).
 * 32 slots per direction, each slot carries one complete wire frame. */
#define ZP_SHM_SLOTS 32u
#define ZP_SHM_FRAME_MAX (ZP_MAX_PAYLOAD + ZP_HDR_SIZE)
typedef struct {
    uint32_t len;
    uint32_t reserved;
    uint8_t data[ZP_SHM_FRAME_MAX];
} zp_shm_slot_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t method;
    uint32_t reserved;
    volatile uint32_t a2r_head;
    volatile uint32_t a2r_tail;
    volatile uint32_t r2a_head;
    volatile uint32_t r2a_tail;
    uint32_t pad[8];
    zp_shm_slot_t slots[2][ZP_SHM_SLOTS];
} zp_shm_t;

#define ZP_SHM_MAGIC 0x5A53484Du
#define ZP_SHM_REGION_SIZE (sizeof(zp_shm_t))

static inline void zp_barrier(void)
{
#if defined(__GNUC__) || defined(__clang__)
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static inline void zp_shm_init(zp_shm_t *s, uint32_t method)
{
    uint32_t i;
    // cppcheck-suppress cstyleCast
    uint8_t *p = (uint8_t *)s;
    for (i = 0; i < sizeof(*s); ++i) {
        p[i] = 0;
    }
    s->magic = ZP_SHM_MAGIC;
    s->version = ZP_VERSION;
    s->method = method;
    zp_barrier();
}

/** Push one complete frame into direction 0 (a2r) or 1 (r2a). Returns 0 or -1 when full. */
static inline int zp_shm_push(zp_shm_t *s, int dir, const uint8_t *frame, uint32_t len)
{
    const volatile uint32_t *const head = (dir == 0) ? &s->a2r_head : &s->r2a_head;
    volatile uint32_t *const tail = (dir == 0) ? &s->a2r_tail : &s->r2a_tail;
    uint32_t t = *tail;
    uint32_t h = *head;
    uint32_t idx;
    zp_shm_slot_t *slot;
    if (len == 0u || len > ZP_SHM_FRAME_MAX || (uint32_t)(t - h) >= ZP_SHM_SLOTS) {
        return -1;
    }
    idx = t % ZP_SHM_SLOTS;
    slot = &s->slots[dir][idx];
    slot->len = len;
    {
        uint32_t i;
        for (i = 0; i < len; ++i) {
            slot->data[i] = frame[i];
        }
    }
    zp_barrier();
    *tail = t + 1u;
    zp_barrier();
    return 0;
}

/** Pop one frame from direction 0/1. Returns frame length, 0 when empty, -1 on bad slot. */
static inline int zp_shm_pop(zp_shm_t *s, int dir, uint8_t *frame, uint32_t cap)
{
    volatile uint32_t *const head = (dir == 0) ? &s->a2r_head : &s->r2a_head;
    const volatile uint32_t *const tail = (dir == 0) ? &s->a2r_tail : &s->r2a_tail;
    uint32_t h = *head;
    uint32_t idx;
    zp_shm_slot_t *slot;
    uint32_t len;
    uint32_t i;
    if (*tail == h) {
        return 0;
    }
    idx = h % ZP_SHM_SLOTS;
    slot = &s->slots[dir][idx];
    len = slot->len;
    if (len == 0u || len > ZP_SHM_FRAME_MAX || len > cap) {
        *head = h + 1u;
        zp_barrier();
        return -1;
    }
    for (i = 0; i < len; ++i) {
        frame[i] = slot->data[i];
    }
    zp_barrier();
    *head = h + 1u;
    zp_barrier();
    return (int)len;
}

static inline uint32_t zp_get_le32(const uint8_t *p)
{
    return ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint16_t zp_get_le16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0]) | ((uint16_t)p[1] << 8));
}

static inline void zp_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline void zp_put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline uint32_t zp_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    size_t i;
    crc = ~crc;
    for (i = 0; i < len; ++i) {
        unsigned b;
        crc ^= data[i];
        for (b = 0; b < 8; ++b) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
        }
    }
    return ~crc;
}

static inline uint32_t zp_crc32(const uint8_t *data, size_t len)
{
    return zp_crc32_update(0u, data, len);
}

static inline void zp_hdr_serialize(const zp_hdr_t *h, uint8_t *out)
{
    zp_put_le32(out + 0, h->magic);
    out[4] = h->version;
    out[5] = h->type;
    zp_put_le16(out + 6, h->flags);
    zp_put_le16(out + 8, h->method);
    zp_put_le16(out + 10, h->reserved);
    zp_put_le32(out + 12, h->seq);
    zp_put_le32(out + 16, h->session);
    zp_put_le32(out + 20, h->len);
    zp_put_le32(out + 24, h->crc32);
}

static inline int zp_hdr_parse(const uint8_t *in, zp_hdr_t *h)
{
    h->magic = zp_get_le32(in + 0);
    h->version = in[4];
    h->type = in[5];
    h->flags = zp_get_le16(in + 6);
    h->method = zp_get_le16(in + 8);
    h->reserved = zp_get_le16(in + 10);
    h->seq = zp_get_le32(in + 12);
    h->session = zp_get_le32(in + 16);
    h->len = zp_get_le32(in + 20);
    h->crc32 = zp_get_le32(in + 24);
    if (h->magic != ZP_MAGIC) {
        return ZP_ERR_ARG;
    }
    if (h->version != ZP_VERSION) {
        return ZP_ERR_VERSION;
    }
    if (h->len > ZP_MAX_PAYLOAD) {
        return ZP_ERR_BOUNDS;
    }
    return ZP_OK;
}

/** Compute the CRC over a serialized header (with crc zeroed) and payload. */
static inline uint32_t zp_frame_crc(const uint8_t *hdr_bytes, const uint8_t *payload, uint32_t len)
{
    uint8_t tmp[ZP_HDR_SIZE];
    uint32_t crc;
    size_t i;
    for (i = 0; i < ZP_HDR_SIZE; ++i) {
        tmp[i] = hdr_bytes[i];
    }
    zp_put_le32(tmp + 24, 0u);
    crc = zp_crc32(tmp, ZP_HDR_SIZE);
    if (len != 0u && payload != ZP_NULL) {
        crc = zp_crc32_update(crc, payload, len);
    }
    return crc;
}

/**
 * Build one wire frame. @p out must hold ZP_HDR_SIZE + len bytes.
 * @return frame size, or a negative zp_status.
 */
static inline int zp_frame_encode(uint8_t type, uint16_t method, uint16_t flags, uint32_t seq, uint32_t session,
                                  const void *payload, uint32_t len, uint8_t *out, size_t cap)
{
    zp_hdr_t h;
    if (out == ZP_NULL || len > ZP_MAX_PAYLOAD || cap < (size_t)ZP_HDR_SIZE + len) {
        return ZP_ERR_BOUNDS;
    }
    if (len != 0u && payload == ZP_NULL) {
        return ZP_ERR_ARG;
    }
    h.magic = ZP_MAGIC;
    h.version = ZP_VERSION;
    h.type = type;
    h.flags = flags;
    h.method = method;
    h.reserved = 0u;
    h.seq = seq;
    h.session = session;
    h.len = len;
    h.crc32 = 0u;
    zp_hdr_serialize(&h, out);
    if (len != 0u) {
        // cppcheck-suppress cstyleCast
        const uint8_t *p = (const uint8_t *)payload;
        uint32_t i;
        for (i = 0; i < len; ++i) {
            out[ZP_HDR_SIZE + i] = p[i];
        }
    }
    h.crc32 = zp_frame_crc(out, out + ZP_HDR_SIZE, len);
    zp_put_le32(out + 24, h.crc32);
    return (int)((size_t)ZP_HDR_SIZE + len);
}

/**
 * Parse and validate one wire frame. On success hdr and payload (pointer into buf)
 * are filled and 0 is returned. On failure a negative zp_status is returned.
 */
static inline int zp_frame_decode(const uint8_t *buf, size_t len, zp_hdr_t *hdr, const uint8_t **payload)
{
    int rc;
    uint32_t crc;
    if (buf == ZP_NULL || hdr == ZP_NULL || len < ZP_HDR_SIZE) {
        return ZP_ERR_BOUNDS;
    }
    rc = zp_hdr_parse(buf, hdr);
    if (rc != ZP_OK) {
        return rc;
    }
    if ((size_t)hdr->len + ZP_HDR_SIZE > len) {
        return ZP_ERR_BOUNDS;
    }
    crc = zp_frame_crc(buf, buf + ZP_HDR_SIZE, hdr->len);
    if (crc != hdr->crc32) {
        return ZP_ERR_CRC;
    }
    if (payload != ZP_NULL) {
        *payload = buf + ZP_HDR_SIZE;
    }
    return ZP_OK;
}

static inline const char *zp_method_name(uint32_t method)
{
    switch (method) {
    case ZP_METHOD_IPI_IRQ:
        return "ipi-irq";
    case ZP_METHOD_IPI_POLL:
        return "ipi-poll";
    case ZP_METHOD_IPI_MSG:
        return "ipi-msg";
    case ZP_METHOD_OCM:
        return "ocm";
    case ZP_METHOD_TCM:
        return "tcm";
    case ZP_METHOD_DDR:
        return "ddr";
    case ZP_METHOD_RPMSG:
        return "rpmsg";
    case ZP_METHOD_LIBMETAL:
        return "libmetal";
    case ZP_METHOD_BRAM:
        return "bram";
    case ZP_METHOD_AXI_MAILBOX:
        return "axi-mailbox";
    case ZP_METHOD_AXIS_FIFO:
        return "axis-fifo";
    case ZP_METHOD_AXI_DMA:
        return "axi-dma";
    default:
        return "unknown";
    }
}

static inline const char *zp_result_name(int32_t result)
{
    switch (result) {
    case ZP_OK:
        return "ok";
    case ZP_ERR_ARG:
        return "bad-argument";
    case ZP_ERR_CRC:
        return "crc-mismatch";
    case ZP_ERR_VERSION:
        return "version-mismatch";
    case ZP_ERR_BOUNDS:
        return "bounds-error";
    case ZP_ERR_UNAVAILABLE:
        return "unavailable";
    case ZP_ERR_TIMEOUT:
        return "timeout";
    case ZP_ERR_IO:
        return "io-error";
    case ZP_ERR_STATE:
        return "bad-state";
    case ZP_ERR_BUSY:
        return "busy";
    case ZP_ERR_CORRUPT:
        return "corrupted";
    default:
        return "unknown";
    }
}

#ifdef __cplusplus
}
#endif
#endif /* ZION_ZP_PROTO_H */
// clang-format on
