/* SPDX-License-Identifier: MIT
 * Host-independent pipe facade for a future ps3recomp cellUsbd / sys_usbd bridge.
 */
#ifndef GT6_WHEEL_BUS_H
#define GT6_WHEEL_BUS_H

#include "vusb_g27.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { GT6_WHEEL_BUS_DEVICE_ID = 0x27, GT6_WHEEL_BUS_PIPES = 16 };

typedef struct {
    uint32_t id;
    uint16_t vid, pid;
} Gt6WheelBusDevice;

typedef struct {
    Gt6VirtualG27 wheel;
    uint8_t connected;
    uint8_t endpoints[GT6_WHEEL_BUS_PIPES];
    uint16_t generations[GT6_WHEEL_BUS_PIPES];
} Gt6WheelBus;

void gt6_wheel_bus_init(Gt6WheelBus *bus);
void gt6_wheel_bus_connect(Gt6WheelBus *bus, int connected);
size_t gt6_wheel_bus_devices(const Gt6WheelBus *bus,
                             Gt6WheelBusDevice *dst, size_t capacity);

/* A pipe token includes a generation to reject stale pipe IDs after close.
 * Endpoints 0 (control), 0x81 (interrupt IN), 0x01 (interrupt OUT).
 */
Gt6UsbStatus gt6_wheel_bus_open(Gt6WheelBus *bus, uint32_t device_id,
                                 uint8_t endpoint, uint32_t *pipe_id);
Gt6UsbStatus gt6_wheel_bus_close(Gt6WheelBus *bus, uint32_t pipe_id);
/* Distinguish guest IN buffers from OUT payloads before touching VM memory. */
Gt6UsbStatus gt6_wheel_bus_pipe_endpoint(const Gt6WheelBus *bus,
                                         uint32_t pipe_id, uint8_t *endpoint);

Gt6UsbStatus gt6_wheel_bus_interrupt_in(Gt6WheelBus *bus, uint32_t pipe_id,
                                        uint8_t *data, size_t capacity,
                                        size_t *transferred);
Gt6UsbStatus gt6_wheel_bus_interrupt_out(Gt6WheelBus *bus, uint32_t pipe_id,
                                         const uint8_t *data, size_t length,
                                         uint64_t now_ms);
Gt6UsbStatus gt6_wheel_bus_control(Gt6WheelBus *bus, uint32_t pipe_id,
                                   uint8_t bmRequestType, uint8_t bRequest,
                                   uint16_t wValue, uint16_t wIndex,
                                   uint8_t *data, size_t length,
                                   size_t *transferred, uint64_t now_ms);

#ifdef __cplusplus
}
#endif
#endif
