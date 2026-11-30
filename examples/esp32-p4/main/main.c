/* OrcStream v0.1 ESP32-P4 smoke test: codec roundtrip on device.
 * Covers all six IQ formats x three payload sizes (16 / 1152 / 4096 B),
 * split-feed reader framing, byte-flip CRC rejection, and a HELLO
 * encode/decode roundtrip. Prints per-stage FAIL lines and one final
 * verdict, repeated every 5 s so a late-attaching monitor still sees it. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "orcstream/orcstream.h"

static const uint8_t kFormats[6] = {
    ORCSTREAM_FORMAT_CU8, ORCSTREAM_FORMAT_CS8,
    ORCSTREAM_FORMAT_CS16_LE, ORCSTREAM_FORMAT_CS16_BE,
    ORCSTREAM_FORMAT_CF32_LE, ORCSTREAM_FORMAT_CF32_BE,
};
static const size_t kSizes[3] = { 16, 1152, 4096 };

static uint8_t payload[4096];
static uint8_t frame[64 + 4096];
static uint8_t bad_frame[64 + 4096];
static uint8_t hello_bytes[16];
static uint8_t storage[65600];

static void fill_payload(uint8_t *buf, size_t n, unsigned seed)
{
    size_t i;
    for (i = 0; i < n; i++) buf[i] = (uint8_t)((i * 37u + seed) & 0xffu);
}

/* Feed a whole frame through the reader until it is delivered or fails.
 * The reader completes at most one stage per feed call, so a single call
 * is never enough for a full frame: loop until OK / error / input out. */
static orcstream_status feed_all(orcstream_reader *reader, const uint8_t *data,
                                 size_t len, orcstream_packet *out, size_t *fed_total)
{
    size_t off = 0;
    int calls = 0;
    orcstream_status rc = ORCSTREAM_NEED_MORE;
    *fed_total = 0;
    while (rc == ORCSTREAM_NEED_MORE && calls < 16) {
        size_t fed = 0;
        if (off >= len) return ORCSTREAM_NEED_MORE;
        rc = orcstream_reader_feed(reader, data + off, len - off, &fed, out);
        *fed_total += fed;
        off += fed;
        calls++;
    }
    return rc;
}

void app_main(void)
{
    orcstream_packet p, q;
    orcstream_reader reader;
    orcstream_tracker tracker;
    orcstream_continuity cont;
    orcstream_hello hello, hello_back;
    size_t written = 0, consumed = 0, fed = 0, fed2 = 0;
    orcstream_status rc;
    int ok = 1;
    unsigned fi;
    size_t si;

    /* HELLO roundtrip (once). */
    memset(&hello, 0, sizeof(hello));
    hello.capabilities = ORCSTREAM_CAP_IQ_RX;
    hello.format_mask = 0x7eu; /* formats 1..6 */
    hello.max_payload = 1152;
    hello.max_streams = 1;
    rc = orcstream_hello_encode(hello_bytes, &hello);
    if (rc != ORCSTREAM_OK) { printf("ORCSTREAM P4: hello encode FAIL rc=%d\n", (int)rc); ok = 0; }
    memset(&p, 0, sizeof(p));
    p.type = ORCSTREAM_PACKET_HELLO;
    p.payload = hello_bytes;
    p.payload_len = 16;
    rc = orcstream_packet_encode(frame, sizeof(frame), &p, &written);
    if (rc != ORCSTREAM_OK || written != 80) { printf("ORCSTREAM P4: hello frame FAIL rc=%d written=%u\n", (int)rc, (unsigned)written); ok = 0; }
    rc = orcstream_packet_decode(frame, written, &q, &consumed);
    if (rc != ORCSTREAM_OK || consumed != 80) { printf("ORCSTREAM P4: hello decode FAIL rc=%d\n", (int)rc); ok = 0; }
    else {
        rc = orcstream_hello_decode(q.payload, q.payload_len, &hello_back);
        if (rc != ORCSTREAM_OK || hello_back.capabilities != hello.capabilities ||
            hello_back.format_mask != hello.format_mask ||
            hello_back.max_payload != hello.max_payload ||
            hello_back.max_streams != hello.max_streams) {
            printf("ORCSTREAM P4: hello payload FAIL rc=%d\n", (int)rc); ok = 0;
        }
    }

    for (fi = 0; fi < 6; fi++) {
        for (si = 0; si < 3; si++) {
            size_t n = kSizes[si];
            uint8_t fmt = kFormats[fi];
            size_t half;
            fill_payload(payload, n, (unsigned)(fi * 7u + si));
            memset(&p, 0, sizeof(p));
            p.type = ORCSTREAM_PACKET_IQ;
            p.format = fmt;
            p.stream_id = 1;
            p.sequence = 0;
            p.sample_index = 0;
            p.sample_rate_num = 2400000;
            p.sample_rate_den = 1;
            p.payload = payload;
            p.payload_len = (uint32_t)n;
            rc = orcstream_packet_encode(frame, sizeof(frame), &p, &written);
            if (rc != ORCSTREAM_OK || written != 64 + n) { printf("ORCSTREAM P4: encode FAIL fmt=%u size=%u rc=%d written=%u\n", fmt, (unsigned)n, (int)rc, (unsigned)written); ok = 0; continue; }
            rc = orcstream_packet_decode(frame, written, &q, &consumed);
            if (rc != ORCSTREAM_OK || consumed != written || memcmp(q.payload, payload, n) != 0) { printf("ORCSTREAM P4: decode FAIL fmt=%u size=%u rc=%d\n", fmt, (unsigned)n, (int)rc); ok = 0; continue; }
            /* Whole-frame reader feed (loops: one stage per call). */
            rc = orcstream_reader_init(&reader, storage, sizeof(storage));
            if (rc != ORCSTREAM_OK) { printf("ORCSTREAM P4: reader init FAIL\n"); ok = 0; continue; }
            rc = feed_all(&reader, frame, written, &q, &fed);
            if (rc != ORCSTREAM_OK || fed != written || memcmp(q.payload, payload, n) != 0) { printf("ORCSTREAM P4: reader FAIL fmt=%u size=%u rc=%d fed=%u\n", fmt, (unsigned)n, (int)rc, (unsigned)fed); ok = 0; continue; }
            orcstream_tracker_reset(&tracker);
            rc = orcstream_tracker_observe(&tracker, &q, &cont);
            if (rc != ORCSTREAM_OK || cont != ORCSTREAM_CONTINUITY_FIRST) { printf("ORCSTREAM P4: tracker FAIL fmt=%u size=%u rc=%d cont=%d\n", fmt, (unsigned)n, (int)rc, (int)cont); ok = 0; continue; }
            /* Split-feed: first half, then the rest. First call must report NEED_MORE. */
            rc = orcstream_reader_init(&reader, storage, sizeof(storage));
            if (rc != ORCSTREAM_OK) { printf("ORCSTREAM P4: reader init FAIL\n"); ok = 0; continue; }
            half = written / 2;
            rc = orcstream_reader_feed(&reader, frame, half, &fed, &q);
            if (rc != ORCSTREAM_NEED_MORE) { printf("ORCSTREAM P4: split-feed FAIL fmt=%u size=%u rc=%d (expected NEED_MORE)\n", fmt, (unsigned)n, (int)rc); ok = 0; continue; }
            rc = feed_all(&reader, frame + fed, written - fed, &q, &fed2);
            if (rc != ORCSTREAM_OK || fed + fed2 != written || memcmp(q.payload, payload, n) != 0) { printf("ORCSTREAM P4: split-feed FAIL fmt=%u size=%u rc=%d fed=%u\n", fmt, (unsigned)n, (int)rc, (unsigned)(fed + fed2)); ok = 0; continue; }
            /* Byte-flip CRC rejection (once per format, smallest size). */
            if (si == 0) {
                memcpy(bad_frame, frame, written);
                bad_frame[64] ^= 0xffu;
                rc = orcstream_packet_decode(bad_frame, written, &q, &consumed);
                if (rc != ORCSTREAM_BAD_CHECKSUM) { printf("ORCSTREAM P4: crc FAIL fmt=%u rc=%d (expected BAD_CHECKSUM)\n", fmt, (int)rc); ok = 0; }
                rc = orcstream_reader_init(&reader, storage, sizeof(storage));
                if (rc != ORCSTREAM_OK) { printf("ORCSTREAM P4: reader init FAIL\n"); ok = 0; }
                else {
                    rc = feed_all(&reader, bad_frame, written, &q, &fed);
                    if (rc != ORCSTREAM_BAD_CHECKSUM) { printf("ORCSTREAM P4: reader crc FAIL fmt=%u rc=%d (expected BAD_CHECKSUM)\n", fmt, (int)rc); ok = 0; }
                    orcstream_reader_reset(&reader);
                }
            }
        }
    }
    printf("ORCSTREAM P4: %s\n", ok ? "PASS" : "FAIL");
    while (1) { vTaskDelay(pdMS_TO_TICKS(5000)); printf("ORCSTREAM P4: %s\n", ok ? "PASS" : "FAIL"); }
}
