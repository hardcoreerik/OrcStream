/* OrcStream v0.1 ESP32-P4 smoke test: encode/decode roundtrip on device. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "orcstream/orcstream.h"

void app_main(void)
{
    static uint8_t payload[16];
    static uint8_t frame[80];
    static uint8_t storage[65600];
    orcstream_packet p, q;
    orcstream_reader reader;
    orcstream_tracker tracker;
    orcstream_continuity cont;
    size_t written = 0, consumed = 0, fed = 0;
    orcstream_status rc;
    int ok = 1;

    for (int i = 0; i < 16; i++) payload[i] = (uint8_t)(i * 17 + 3);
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
    if (rc != ORCSTREAM_OK || written != 80) { printf("ORCSTREAM P4: encode FAIL rc=%d written=%u\n", (int)rc, (unsigned)written); ok = 0; }
    rc = orcstream_packet_decode(frame, written, &q, &consumed);
    if (rc != ORCSTREAM_OK || consumed != 80 || memcmp(q.payload, payload, 16) != 0) { printf("ORCSTREAM P4: decode FAIL rc=%d\n", (int)rc); ok = 0; }
    rc = orcstream_reader_init(&reader, storage, sizeof(storage));
    if (rc != ORCSTREAM_OK) { printf("ORCSTREAM P4: reader init FAIL\n"); ok = 0; }
    rc = orcstream_reader_feed(&reader, frame, written, &fed, &q);
    if (rc != ORCSTREAM_OK || fed != 80) { printf("ORCSTREAM P4: reader FAIL rc=%d\n", (int)rc); ok = 0; }
    orcstream_tracker_reset(&tracker);
    rc = orcstream_tracker_observe(&tracker, &q, &cont);
    if (rc != ORCSTREAM_OK || cont != ORCSTREAM_CONTINUITY_FIRST) { printf("ORCSTREAM P4: tracker FAIL rc=%d cont=%d\n", (int)rc, (int)cont); ok = 0; }
    printf("ORCSTREAM P4: %s\n", ok ? "PASS" : "FAIL");
    while (1) vTaskDelay(pdMS_TO_TICKS(1000));
}
