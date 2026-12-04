#include "drivers/usb/usbhub.h"
#include "drivers/timer.h"

#define CLASS_HUB 9

/* Requests (USB 2.0 spec, tables 9-4 and 11-16; USB 3.2 spec, table 10-8). */
#define TYPE_STANDARD_DEVICE   0x00
#define TYPE_CLASS_DEVICE      0x20 /* to the hub */
#define TYPE_CLASS_DEVICE_IN   0xA0
#define TYPE_CLASS_PORT        0x23 /* to one of its ports */
#define TYPE_CLASS_PORT_IN     0xA3
#define REQUEST_GET_STATUS     0
#define REQUEST_CLEAR_FEATURE  1
#define REQUEST_SET_FEATURE    3
#define REQUEST_GET_DESCRIPTOR 6
#define REQUEST_SET_CONFIG     9
#define REQUEST_SET_HUB_DEPTH  12
#define DESC_HUB               0x29
#define DESC_SUPERSPEED_HUB    0x2A

/* Port features (USB 2.0 spec, table 11-17). */
#define FEATURE_PORT_RESET        4
#define FEATURE_PORT_POWER        8
#define FEATURE_C_PORT_CONNECTION 16
#define FEATURE_C_PORT_RESET      20

/* Port status and change bits (USB 2.0 spec, tables 11-21 and 11-22; the
 * first two and the reset bits are the same on a USB 3 hub). */
#define STATUS_CONNECTION 0x0001
#define STATUS_ENABLE     0x0002
#define STATUS_LOW_SPEED  0x0200
#define STATUS_HIGH_SPEED 0x0400
#define CHANGE_RESET      0x0010

#define MAX_PORTS      15  /* a route string has 4 bits per hub port (xHCI spec, 8.9) */
#define POWER_SETTLE   100 /* ms at least after powering the ports, for devices to connect */
#define RESET_TIMEOUT  500 /* ms */
#define RESET_RECOVERY 10  /* ms after a reset before the device is spoken to (USB 2.0, 7.1.7.5) */

/* What a hub descriptor says (USB 2.0 spec, table 11-13). */
typedef struct {
    uint8_t  ports;
    uint32_t power_ms;   /* bPwrOn2PwrGood: from power on until the port is usable */
    uint8_t  think_time; /* wHubCharacteristics bits 5-6: the TT's think time */
} hub_t;

/**
 * Waits a number of milliseconds, at least one timer tick.
 *
 * @param ms  how long
 */
static void delay_ms(uint32_t ms) {
    uint64_t end = timer_ticks() + ms * TIMER_HZ / 1000 + 1;
    while (timer_ticks() < end) {
        __asm__ volatile("pause");
    }
}

/**
 * Sets or clears a feature of one of the hub's ports.
 *
 * @param bus      the hub
 * @param request  REQUEST_SET_FEATURE or REQUEST_CLEAR_FEATURE
 * @param feature  FEATURE_*
 * @param port     the port, from 1
 * @return         false if the hub refused
 */
static bool port_feature(const usb_bus_t *bus, uint8_t request, uint16_t feature, uint8_t port) {
    return usb_request(bus, TYPE_CLASS_PORT, request, feature, port);
}

/**
 * Reads a port's status and change bits (GET_STATUS, USB 2.0 spec 11.24.2.7).
 *
 * @param bus     the hub
 * @param port    the port, from 1
 * @param status  receives wPortStatus
 * @param change  receives wPortChange
 * @return        false if the hub did not answer
 */
static bool port_status(const usb_bus_t *bus, uint8_t port, uint16_t *status, uint16_t *change) {
    usb_setup_t setup = { TYPE_CLASS_PORT_IN, REQUEST_GET_STATUS, 0, port, 4 };
    uint8_t     data[4];
    if (!bus->control_in(bus->context, &setup, data)) {
        return false;
    }
    *status = (uint16_t)(data[0] | data[1] << 8);
    *change = (uint16_t)(data[2] | data[3] << 8);
    return true;
}

/**
 * Resets a port and waits until the reset is done (the hub reports the
 * reset change), then clears the change bits.
 *
 * @param bus   the hub
 * @param port  the port, from 1
 * @return      false if the hub refused or the reset did not end in time
 */
static bool port_reset(const usb_bus_t *bus, uint8_t port) {
    uint16_t status, change = 0;
    if (!port_feature(bus, REQUEST_SET_FEATURE, FEATURE_PORT_RESET, port)) {
        return false;
    }

    /* Ask every millisecond or so, until the reset change shows up. */
    for (uint32_t waited = 0; !(change & CHANGE_RESET); waited += 2) {
        if (waited > RESET_TIMEOUT || !port_status(bus, port, &status, &change)) {
            return false;
        }
        delay_ms(2);
    }
    port_feature(bus, REQUEST_CLEAR_FEATURE, FEATURE_C_PORT_RESET, port);
    port_feature(bus, REQUEST_CLEAR_FEATURE, FEATURE_C_PORT_CONNECTION, port);
    delay_ms(RESET_RECOVERY);
    return true;
}

/**
 * Gets the device on a port ready to be set up: resets the port if there
 * is a device, and reads its speed. A USB 3 hub's ports are all SuperSpeed.
 *
 * @param bus    the hub
 * @param port   the port, from 1
 * @param super  whether the hub is a USB 3 (SuperSpeed) hub
 * @param speed  receives the device's speed, USB_SPEED_*
 * @return       false if there is no device or the port did not come up
 */
static bool port_ready(const usb_bus_t *bus, uint8_t port, bool super, uint8_t *speed) {
    uint16_t status, change;
    if (!port_status(bus, port, &status, &change) || !(status & STATUS_CONNECTION)
        || !port_reset(bus, port) || !port_status(bus, port, &status, &change)
        || !(status & STATUS_ENABLE)) {
        return false;
    }

    if (super) {
        *speed = USB_SPEED_SUPER;
    } else if (status & STATUS_LOW_SPEED) {
        *speed = USB_SPEED_LOW;
    } else {
        *speed = status & STATUS_HIGH_SPEED ? USB_SPEED_HIGH : USB_SPEED_FULL;
    }
    return true;
}

/**
 * Selects the hub's configuration and reads its hub descriptor. A USB 3
 * hub must first be told how deep it sits (SET_HUB_DEPTH, USB 3.2 spec
 * 10.16.2.9): the number of hubs above it.
 *
 * @param bus     the hub
 * @param device  the hub's place and speed
 * @param hub     receives what the descriptor says
 * @return        false if the hub refused
 */
static bool hub_setup(const usb_bus_t *bus, const usb_device_t *device, hub_t *hub) {
    static uint8_t config[USB_CONFIG_MAX];
    uint16_t       total;
    bool           super = device->speed >= USB_SPEED_SUPER;
    uint16_t       depth = 0;
    for (uint32_t route = device->route; route & 0xF; route >>= 4) {
        depth++;
    }

    /* The configuration, then the depth (USB 3 only), then the descriptor. */
    if (!usb_read_config(bus, config, &total)
        || !usb_request(bus, TYPE_STANDARD_DEVICE, REQUEST_SET_CONFIG, config[5], 0)
        || (super && !usb_request(bus, TYPE_CLASS_DEVICE, REQUEST_SET_HUB_DEPTH, depth, 0))) {
        return false;
    }
    uint8_t     desc[12];
    uint8_t     type  = super ? DESC_SUPERSPEED_HUB : DESC_HUB;
    usb_setup_t setup = { TYPE_CLASS_DEVICE_IN, REQUEST_GET_DESCRIPTOR, (uint16_t)(type << 8), 0,
                          7 };
    if (!bus->control_in(bus->context, &setup, desc)) {
        return false;
    }

    /* bNbrPorts, wHubCharacteristics, bPwrOn2PwrGood (in 2 ms units). */
    hub->ports      = desc[2] > MAX_PORTS ? MAX_PORTS : desc[2];
    hub->think_time = (desc[3] >> 5) & 3;
    hub->power_ms   = desc[5] * 2u;
    return true;
}

/**
 * Takes a device if it is a hub, and sets up the devices on its ports.
 *
 * @param bus     the device, with an address
 * @param device  its description (class, speed, place)
 * @return        true if it is a hub now in use
 */
bool usbhub_attach(const usb_bus_t *bus, const usb_device_t *device) {
    hub_t hub;
    if (device->class_code != CLASS_HUB || !hub_setup(bus, device, &hub)) {
        return false;
    }

    /* The controller must know it is a hub before devices behind it are set up. */
    if (!bus->set_hub(bus->context, hub.ports, hub.think_time)) {
        return false;
    }

    /* Power every port, give the devices time to connect, then take them in turn. */
    for (uint8_t port = 1; port <= hub.ports; port++) {
        port_feature(bus, REQUEST_SET_FEATURE, FEATURE_PORT_POWER, port);
    }
    delay_ms(hub.power_ms > POWER_SETTLE ? hub.power_ms : POWER_SETTLE);
    for (uint8_t port = 1; port <= hub.ports; port++) {
        uint8_t speed;
        if (port_ready(bus, port, device->speed >= USB_SPEED_SUPER, &speed)) {
            bus->attach_child(bus->context, port, speed);
        }
    }
    return true;
}
