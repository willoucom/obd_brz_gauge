#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Messages of the CatDrive phone app, pure C.
 * Reference: https://github.com/maisonsmd/esp32-google-maps (MIT). */

#define CATDRIVE_ICON_W       64
#define CATDRIVE_ICON_H       62
#define CATDRIVE_ICON_BYTES   (CATDRIVE_ICON_W / 8 * CATDRIVE_ICON_H)   /* 1 bpp, MSB first */
#define CATDRIVE_HASH_LEN     10
#define CATDRIVE_ICON_MSG_LEN (CATDRIVE_HASH_LEN + 1 + CATDRIVE_ICON_BYTES)
#define CATDRIVE_ICONS_KEPT   64

/* Texts are folded to ASCII, the only range the gauge fonts cover. */
typedef struct {
    bool active;
    char icon_hash[CATDRIVE_HASH_LEN + 1];
    char title[64];         /* distance to the next turn */
    char distance[32];      /* distance to the destination */
    char eta[32];
    char directions[160];
} catdrive_nav_t;

typedef struct {
    char    hash[CATDRIVE_HASH_LEN + 1];
    uint8_t pixels[CATDRIVE_ICON_BYTES];
} catdrive_icon_t;

/* The app sends each icon once per connection, so the received ones are kept. */
typedef struct {
    catdrive_nav_t  nav;
    catdrive_icon_t icons[CATDRIVE_ICONS_KEPT];
    unsigned        next_icon;      /* slot to overwrite next */
} catdrive_proto_t;

/* Decode one write. Both return true when what is shown changed. */
bool catdrive_proto_nav(catdrive_proto_t *p, const uint8_t *data, size_t len);
bool catdrive_proto_icon(catdrive_proto_t *p, const uint8_t *data, size_t len);

/* Forget the direction; the icons stay. */
void catdrive_proto_disconnect(catdrive_proto_t *p);

/* Pixels of the icon named by the current direction, NULL when not received. */
const uint8_t *catdrive_proto_current_icon(const catdrive_proto_t *p);
