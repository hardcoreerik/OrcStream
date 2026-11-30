/* OrcStream v0.1 ESP32-P4 smoke test: encode/decode roundtrip on device.
 *
 * Covers all six IQ formats at several payload sizes, split-feed delivery
 * through the streaming reader, HELLO, CRC rejection, tracker continuity
 * (FIRST / OK / GAP), and the zero-payload end-of-stream frame.
 *
 * The reader advances one stage per call (see orcstream.h): a single feed of
 * a complete frame with payload returns ORCSTREAM_NEED_MORE after consuming
 * exactly the 64 header bytes, so every frame here is fed in a loop until
 * ORCSTREAM_OK. NEED_MORE is normal flow, not an error.
 */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "orcstream/orcstream.h"

static uint8_t payload[65536];
static uint8_t frame[ORCSTREAM_MAX_FRAME];
static uint8_t storage[ORCSTREAM_MAX_FRAME];
static int ok = 1;

static void fail(const char *what, int rc)
{
    printf("ORCSTREAM P4: FAIL %s rc=%d (%s)\n", what, rc,
           orcstream_status_string((orcstream_status)rc));
    ok = 0;
}

static const char *format_name(uint8_t format)
{
    switch (format) {
    case ORCSTREAM_FORMAT_CU8: return "CU8";
    case ORCSTREAM_FORMAT_CS8: return "CS8";
    case ORCSTREAM_FORMAT_CS16_LE: return "CS16_LE";
    case ORCSTREAM_FORMAT_CS16_BE: return "CS16_BE";
    case ORCSTREAM_FORMAT_CF32_LE: return "CF32_LE";
    case ORCSTREAM_FORMAT_CF32_BE: return "CF32_BE";
    default: return "?";
    }
}

static void fill_payload(size_t len, uint8_t seed)
{
    size_t i;
    for (i = 0; i < len; i++) payload[i] = (uint8_t)(i * 17 + seed);
}

/* Feed a whole frame in chunks of at most chunk_size bytes. Returns the
 * reader's final status (ORCSTREAM_OK on success). Accumulates the total
 * bytes consumed and the number of feed calls made. */
static orcstream_status feed_frame(orcstream_reader *reader,
                                   const uint8_t *data, size_t len,
                                   size_t chunk_size, orcstream_packet *out,
                                   size_t *total_fed, size_t *calls)
{
    size_t offset = 0;
    orcstream_status rc = ORCSTREAM_NEED_MORE;
    *total_fed = 0;
    *calls = 0;
    while (offset < len) {
        size_t n = len - offset;
        size_t fed = 0;
        if (n > chunk_size) n = chunk_size;
        rc = orcstream_reader_feed(reader, data + offset, n, &fed, out);
        (*calls)++;
        offset += fed;
        *total_fed += fed;
        if (rc == ORCSTREAM_OK) break;
        if (rc != ORCSTREAM_NEED_MORE) break;
        if (fed == 0) return ORCSTREAM_BAD_ARGUMENT; /* no progress */
    }
    return rc;
}

/* P1-2 regression: feeding a complete frame with payload in ONE call must
 * return NEED_MORE after consuming exactly the 64 header bytes (the reader
 * completes one stage per call). The remaining bytes then complete it. */
static void check_first_feed_needs_more(orcstream_reader *reader,
                                        const uint8_t *data, size_t len,
                                        orcstream_packet *out)
{
    size_t fed = 0;
    orcstream_status rc;
    size_t total_fed = 0, calls = 0;

    orcstream_reader_reset(reader);
    rc = orcstream_reader_feed(reader, data, len, &fed, out);
    if (rc != ORCSTREAM_NEED_MORE || fed != ORCSTREAM_HEADER_SIZE) {
        printf("ORCSTREAM P4: FAIL first feed: expected NEED_MORE fed=64, "
               "got rc=%d fed=%u\n", (int)rc, (unsigned)fed);
        ok = 0;
        return;
    }
    rc = feed_frame(reader, data + fed, len - fed, len, out,
                    &total_fed, &calls);
    if (rc != ORCSTREAM_OK || total_fed + fed != len) {
        fail("first-feed remainder", (int)rc);
    }
}

/* Encode one IQ packet, verify packet_decode, then verify the streaming
 * reader delivers the same packet when fed in chunks. Tracker must report
 * the expected continuity for a first packet of a fresh tracker. */
static void check_iq_case(uint8_t format, size_t payload_len,
                          uint64_t sequence, uint64_t sample_index,
                          size_t chunk_size)
{
    orcstream_packet p, q;
    orcstream_reader reader;
    orcstream_tracker tracker;
    orcstream_continuity cont;
    size_t written = 0, consumed = 0, total_fed = 0, calls = 0;
    orcstream_status rc;
    size_t bytes = orcstream_complex_sample_bytes(format);

    if (payload_len % bytes != 0) { fail("bad test case size", -1); return; }
    fill_payload(payload_len, (uint8_t)(format * 31 + 3));
    memset(&p, 0, sizeof(p));
    p.type = ORCSTREAM_PACKET_IQ;
    p.format = format;
    p.stream_id = 1;
    p.sequence = sequence;
    p.sample_index = sample_index;
    p.sample_rate_num = 2400000;
    p.sample_rate_den = 1;
    p.payload = payload;
    p.payload_len = (uint32_t)payload_len;
    rc = orcstream_packet_encode(frame, sizeof(frame), &p, &written);
    if (rc != ORCSTREAM_OK || written != 64 + payload_len) {
        printf("ORCSTREAM P4: FAIL encode %s len=%u rc=%d written=%u\n",
               format_name(format), (unsigned)payload_len,
               (int)rc, (unsigned)written);
        ok = 0;
        return;
    }
    rc = orcstream_packet_decode(frame, written, &q, &consumed);
    if (rc != ORCSTREAM_OK || consumed != written ||
        q.payload_len != payload_len ||
        memcmp(q.payload, payload, payload_len) != 0) {
        printf("ORCSTREAM P4: FAIL decode %s len=%u rc=%d\n",
               format_name(format), (unsigned)payload_len, (int)rc);
        ok = 0;
        return;
    }
    rc = orcstream_reader_init(&reader, storage, sizeof(storage));
    if (rc != ORCSTREAM_OK) { fail("reader init", (int)rc); return; }
    rc = feed_frame(&reader, frame, written, chunk_size, &q,
                    &total_fed, &calls);
    if (rc != ORCSTREAM_OK || total_fed != written ||
        q.payload_len != payload_len ||
        memcmp(q.payload, payload, payload_len) != 0) {
        printf("ORCSTREAM P4: FAIL reader %s len=%u chunk=%u rc=%d "
               "fed=%u calls=%u\n", format_name(format),
               (unsigned)payload_len, (unsigned)chunk_size,
               (int)rc, (unsigned)total_fed, (unsigned)calls);
        ok = 0;
        return;
    }
    orcstream_tracker_reset(&tracker);
    rc = orcstream_tracker_observe(&tracker, &q, &cont);
    if (rc != ORCSTREAM_OK || cont != ORCSTREAM_CONTINUITY_FIRST) {
        printf("ORCSTREAM P4: FAIL tracker %s rc=%d cont=%d\n",
               format_name(format), (int)rc, (int)cont);
        ok = 0;
    }
}

/* HELLO roundtrip through the reader, fed in 7-byte chunks. */
static void check_hello(void)
{
    orcstream_packet p, q;
    orcstream_reader reader;
    orcstream_hello hello, back;
    uint8_t hello_bytes[ORCSTREAM_HELLO_SIZE];
    size_t written = 0, total_fed = 0, calls = 0;
    orcstream_status rc;

    hello.capabilities = ORCSTREAM_CAP_IQ_RX;
    hello.format_mask = 0x7eu;
    hello.max_payload = 65536;
    hello.max_streams = 4;
    rc = orcstream_hello_encode(hello_bytes, &hello);
    if (rc != ORCSTREAM_OK) { fail("hello encode", (int)rc); return; }
    memset(&p, 0, sizeof(p));
    p.type = ORCSTREAM_PACKET_HELLO;
    p.format = ORCSTREAM_FORMAT_NONE;
    p.payload = hello_bytes;
    p.payload_len = ORCSTREAM_HELLO_SIZE;
    rc = orcstream_packet_encode(frame, sizeof(frame), &p, &written);
    if (rc != ORCSTREAM_OK || written != 64 + ORCSTREAM_HELLO_SIZE) {
        fail("hello frame encode", (int)rc);
        return;
    }
    rc = orcstream_reader_init(&reader, storage, sizeof(storage));
    if (rc != ORCSTREAM_OK) { fail("reader init", (int)rc); return; }
    rc = feed_frame(&reader, frame, written, 7, &q, &total_fed, &calls);
    if (rc != ORCSTREAM_OK || total_fed != written ||
        q.type != ORCSTREAM_PACKET_HELLO) {
        fail("hello reader", (int)rc);
        return;
    }
    rc = orcstream_hello_decode(q.payload, q.payload_len, &back);
    if (rc != ORCSTREAM_OK || back.capabilities != hello.capabilities ||
        back.format_mask != hello.format_mask ||
        back.max_payload != hello.max_payload ||
        back.max_streams != hello.max_streams) {
        fail("hello decode", (int)rc);
    }
}

/* Flipping any payload or CRC byte must fail with BAD_CHECKSUM, leave the
 * reader sticky-failed (next feed -> BAD_ARGUMENT), and recover after reset. */
static void check_crc_flip(size_t flip_offset, const char *what)
{
    orcstream_packet p, q;
    orcstream_reader reader;
    size_t written = 0, fed = 0, total_fed = 0, calls = 0;
    orcstream_status rc;

    fill_payload(16, 3);
    memset(&p, 0, sizeof(p));
    p.type = ORCSTREAM_PACKET_IQ;
    p.format = ORCSTREAM_FORMAT_CU8;
    p.stream_id = 1;
    p.sequence = 0;
    p.sample_index = 0;
    p.sample_rate_num = 2400000;
    p.sample_rate_den = 1;
    p.payload = payload;
    p.payload_len = 16;
    rc = orcstream_packet_encode(frame, sizeof(frame), &p, &written);
    if (rc != ORCSTREAM_OK) { fail("crc flip setup encode", (int)rc); return; }
    frame[flip_offset] ^= 0x01u;
    rc = orcstream_reader_init(&reader, storage, sizeof(storage));
    if (rc != ORCSTREAM_OK) { fail("reader init", (int)rc); return; }
    rc = feed_frame(&reader, frame, written, written, &q,
                    &total_fed, &calls);
    if (rc != ORCSTREAM_BAD_CHECKSUM) {
        printf("ORCSTREAM P4: FAIL crc flip %s: expected BAD_CHECKSUM, "
               "got rc=%d\n", what, (int)rc);
        ok = 0;
        return;
    }
    rc = orcstream_reader_feed(&reader, frame, 1, &fed, &q);
    if (rc != ORCSTREAM_BAD_ARGUMENT) {
        printf("ORCSTREAM P4: FAIL crc flip %s: reader not sticky-failed, "
               "rc=%d\n", what, (int)rc);
        ok = 0;
        return;
    }
    orcstream_reader_reset(&reader);
    frame[flip_offset] ^= 0x01u; /* restore the good frame */
    rc = feed_frame(&reader, frame, written, written, &q,
                    &total_fed, &calls);
    if (rc != ORCSTREAM_OK || total_fed != written ||
        memcmp(q.payload, payload, 16) != 0) {
        printf("ORCSTREAM P4: FAIL crc flip %s: no recovery after reset, "
               "rc=%d\n", what, (int)rc);
        ok = 0;
    }
}

/* Zero-payload end-of-stream frame: unlike payload frames it completes in
 * a single feed (header stage is the whole frame). */
static void check_eos(void)
{
    orcstream_packet p, q;
    orcstream_reader reader;
    orcstream_tracker tracker;
    orcstream_continuity cont;
    size_t written = 0, fed = 0;
    orcstream_status rc;

    memset(&p, 0, sizeof(p));
    p.type = ORCSTREAM_PACKET_IQ;
    p.format = ORCSTREAM_FORMAT_CU8;
    p.flags = ORCSTREAM_FLAG_END_OF_STREAM;
    p.stream_id = 1;
    p.sequence = 9;
    p.sample_index = 0;
    p.sample_rate_num = 2400000;
    p.sample_rate_den = 1;
    p.payload = NULL;
    p.payload_len = 0;
    rc = orcstream_packet_encode(frame, sizeof(frame), &p, &written);
    if (rc != ORCSTREAM_OK || written != 64) {
        fail("eos encode", (int)rc);
        return;
    }
    rc = orcstream_reader_init(&reader, storage, sizeof(storage));
    if (rc != ORCSTREAM_OK) { fail("reader init", (int)rc); return; }
    rc = orcstream_reader_feed(&reader, frame, written, &fed, &q);
    if (rc != ORCSTREAM_OK || fed != 64) {
        printf("ORCSTREAM P4: FAIL eos reader rc=%d fed=%u\n",
               (int)rc, (unsigned)fed);
        ok = 0;
        return;
    }
    orcstream_tracker_reset(&tracker);
    rc = orcstream_tracker_observe(&tracker, &q, &cont);
    if (rc != ORCSTREAM_OK || cont != ORCSTREAM_CONTINUITY_FIRST) {
        fail("eos tracker", (int)rc);
    }
}

/* Tracker continuity on one stream: FIRST, OK, then GAP on a skipped
 * sequence number. */
static void check_tracker_gap(void)
{
    orcstream_packet p;
    orcstream_tracker tracker;
    orcstream_continuity cont;
    orcstream_status rc;
    int i;
    static const uint64_t seqs[3] = {0, 1, 3};
    static const orcstream_continuity want[3] = {
        ORCSTREAM_CONTINUITY_FIRST,
        ORCSTREAM_CONTINUITY_OK,
        ORCSTREAM_CONTINUITY_GAP};

    orcstream_tracker_reset(&tracker);
    for (i = 0; i < 3; i++) {
        fill_payload(16, 3);
        memset(&p, 0, sizeof(p));
        p.type = ORCSTREAM_PACKET_IQ;
        p.format = ORCSTREAM_FORMAT_CU8;
        p.stream_id = 7;
        p.sequence = seqs[i];
        p.sample_index = (uint64_t)i * 8;
        p.sample_rate_num = 2400000;
        p.sample_rate_den = 1;
        p.payload = payload;
        p.payload_len = 16;
        rc = orcstream_tracker_observe(&tracker, &p, &cont);
        if (rc != ORCSTREAM_OK || cont != want[i]) {
            printf("ORCSTREAM P4: FAIL tracker gap step %d rc=%d cont=%d "
                   "want=%d\n", i, (int)rc, (int)cont, (int)want[i]);
            ok = 0;
            return;
        }
    }
    if (tracker.missing_packets != 1) {
        printf("ORCSTREAM P4: FAIL tracker gap count=%llu\n",
               (unsigned long long)tracker.missing_packets);
        ok = 0;
    }
}

void app_main(void)
{
    orcstream_packet q;
    orcstream_reader reader;
    orcstream_status rc;
    size_t written = 0;

    /* P1-7: all six formats, several payload sizes, split feeds. */
    check_iq_case(ORCSTREAM_FORMAT_CU8, 16, 0, 0, 1);
    check_iq_case(ORCSTREAM_FORMAT_CS8, 64, 0, 0, 7);
    check_iq_case(ORCSTREAM_FORMAT_CS16_LE, 128, 0, 0, 13);
    check_iq_case(ORCSTREAM_FORMAT_CS16_BE, 256, 0, 0, 64);
    check_iq_case(ORCSTREAM_FORMAT_CF32_LE, 1024, 0, 0, 64);
    check_iq_case(ORCSTREAM_FORMAT_CF32_BE, 4096, 0, 0, 1024);
    check_iq_case(ORCSTREAM_FORMAT_CU8, 65536, 0, 0, 4096);

    /* P1-2: first feed of a payload frame must be NEED_MORE at 64 bytes. */
    fill_payload(16, 3);
    {
        orcstream_packet p;
        memset(&p, 0, sizeof(p));
        p.type = ORCSTREAM_PACKET_IQ;
        p.format = ORCSTREAM_FORMAT_CU8;
        p.stream_id = 1;
        p.sequence = 0;
        p.sample_index = 0;
        p.sample_rate_num = 2400000;
        p.sample_rate_den = 1;
        p.payload = payload;
        p.payload_len = 16;
        rc = orcstream_packet_encode(frame, sizeof(frame), &p, &written);
        if (rc != ORCSTREAM_OK) {
            fail("first-feed setup encode", (int)rc);
        } else {
            rc = orcstream_reader_init(&reader, storage, sizeof(storage));
            if (rc != ORCSTREAM_OK) {
                fail("reader init", (int)rc);
            } else {
                check_first_feed_needs_more(&reader, frame, written, &q);
            }
        }
    }

    check_hello();
    check_crc_flip(70, "payload byte"); /* byte 6 of the 16-byte payload */
    check_crc_flip(63, "crc byte");     /* last byte of the stored CRC32 */
    check_eos();
    check_tracker_gap();

    printf("ORCSTREAM P4: %s\n", ok ? "PASS" : "FAIL");
    /* Re-print the verdict so a bench observer sees it without a reset. */
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        printf("ORCSTREAM P4: %s\n", ok ? "PASS" : "FAIL");
    }
}
