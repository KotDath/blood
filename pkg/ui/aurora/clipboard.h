#pragma once
#include "input.h"

typedef struct {
    struct wl_data_device_manager *manager;
    struct wl_data_device *device;
    struct wl_data_offer *pending, *selection;
    const char *pending_type, *type;
    struct wl_data_source *source;
    uint8_t *owned, *received;
    size_t length, received_len;
} AuroraClipboard;

void clipboard_open(AuroraClipboard *clip, struct wl_seat *seat);
void clipboard_close(AuroraClipboard *clip);
uint64_t clipboard_read(AuroraClipboard *clip, struct wl_display *d, uint8_t *out, uint64_t cap);
uint64_t clipboard_write(AuroraClipboard *clip, uint32_t serial, const uint8_t *text, uint64_t len);
