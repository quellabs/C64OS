/*
 * Host-side tests for src/kxt/usbmouse/hid.c: the report descriptors of
 * mice, sound ones and damaged ones (tools/test-usb.ps1). Every descriptor
 * and report is put right before a page that cannot be read, so reading
 * past its end stops the tests.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "kxt/usbmouse/hid.h"

#define ROOM 4096 /* bytes before the page that cannot be read */

static int      checks, failures;
static uint8_t *fence; /* that page */

/**
 * Records one check; prints it if it failed.
 *
 * @param ok    whether it passed
 * @param line  where it is
 */
static void check(bool ok, int line) {
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL test_hid.c:%d\n", line);
    }
}

#define CHECK(ok) check(ok, __LINE__)

/**
 * Puts bytes right before the fence.
 *
 * @param data  the bytes
 * @param size  how many
 * @return      where they are now
 */
static const uint8_t *place(const void *data, size_t size) {
    return memcpy(fence - size, data, size);
}

/* The HID spec's own mouse (appendix E.10) with a wheel: three buttons,
 * five bits of padding, X, Y and the wheel as signed bytes. */
static const uint8_t mouse[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19,
    0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x05, 0x81, 0x01, 0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09,
    0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06, 0xC0, 0xC0,
};

/* A tablet: three buttons, X and Y as places from 0 to 32767. */
static const uint8_t tablet[] = {
    0x05, 0x01, 0x09, 0x01, 0xA1, 0x01, 0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00,
    0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x7F, 0x35, 0x00, 0x46,
    0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x02, 0xC0,
};

/* A keyboard's report (ID 1), then a mouse's (ID 2): five buttons, X and Y
 * of 12 bits. */
static const uint8_t both[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15,
    0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0xC0, 0x05, 0x01, 0x09, 0x02, 0xA1,
    0x01, 0x85, 0x02, 0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01,
    0x95, 0x05, 0x81, 0x02, 0x95, 0x03, 0x81, 0x01, 0x05, 0x01, 0x16, 0x00, 0xF8, 0x26, 0xFF,
    0x07, 0x09, 0x30, 0x09, 0x31, 0x75, 0x0C, 0x95, 0x02, 0x81, 0x06, 0xC0,
};

/**
 * Sound descriptors, and reports read with them.
 */
static void test_mice(void) {
    hid_mouse_t   m;
    mouse_event_t e;

    /* Right and middle, 5 right, 3 up, the wheel one towards the user. */
    CHECK(hid_parse_mouse(place(mouse, sizeof mouse), sizeof mouse, &m));
    static const uint8_t moved[] = { 0x06, 0x05, 0xFD, 0xFF };
    CHECK(hid_read_mouse(&m, place(moved, 4), 4, &e));
    CHECK(e.x == 5 && e.y == -3 && e.wheel == -1 && e.buttons == 6 && !e.absolute);

    /* Without the wheel's byte it has not turned; without Y it is no report. */
    CHECK(hid_read_mouse(&m, place(moved, 3), 3, &e) && e.wheel == 0);
    CHECK(!hid_read_mouse(&m, place(moved, 2), 2, &e));

    CHECK(hid_parse_mouse(place(tablet, sizeof tablet), sizeof tablet, &m));
    static const uint8_t at[] = { 0x01, 0xFF, 0x7F, 0x00, 0x40 };
    CHECK(hid_read_mouse(&m, place(at, 5), 5, &e));
    CHECK(e.absolute && e.x == 65535 && e.y == 32768 && e.buttons == 1);

    /* X is -2 and Y 1 in 12 bits each; the other report is not the mouse's. */
    CHECK(hid_parse_mouse(place(both, sizeof both), sizeof both, &m));
    static const uint8_t with_id[] = { 0x02, 0x10, 0xFE, 0x1F, 0x00 }, keys[] = { 0x01, 0x02 };
    CHECK(hid_read_mouse(&m, place(with_id, 5), 5, &e));
    CHECK(e.x == -2 && e.y == 1 && e.buttons == 16);
    CHECK(!hid_read_mouse(&m, place(keys, 2), 2, &e));

    /* The keyboard alone is no mouse. */
    CHECK(!hid_parse_mouse(place(both, 25), 25, &m));
}

/**
 * Damaged descriptors: some bytes changed, the end cut off. Anything may
 * come out, but they must not be read past their end.
 */
static void test_damaged(void) {
    static const struct {
        const uint8_t *data;
        size_t         size;
    } all[3] = { { mouse, sizeof mouse }, { tablet, sizeof tablet }, { both, sizeof both } };

    srand(64);
    for (int round = 0; round < 300000; round++) {
        uint8_t bytes[sizeof both > sizeof mouse ? sizeof both : sizeof mouse];
        size_t  size = all[round % 3].size;
        memcpy(bytes, all[round % 3].data, size);
        for (int i = rand() % 6; i >= 0; i--) {
            bytes[(size_t)rand() % size] = (uint8_t)rand();
        }
        size -= rand() % 4 ? 0 : (size_t)rand() % size;

        hid_mouse_t   m;
        mouse_event_t e;
        if (hid_parse_mouse(place(bytes, size), (uint32_t)size, &m)) {
            uint32_t length = (uint32_t)rand() % 65;
            hid_read_mouse(&m, fence - length, length, &e);
        }
    }
    CHECK(true);
}

/**
 * Runs the tests.
 *
 * @return  0 if all passed
 */
int main(void) {
    DWORD    old;
    uint8_t *memory = VirtualAlloc(NULL, ROOM + 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    fence           = memory + ROOM;
    VirtualProtect(fence, 4096, PAGE_NOACCESS, &old);

    test_mice();
    test_damaged();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
