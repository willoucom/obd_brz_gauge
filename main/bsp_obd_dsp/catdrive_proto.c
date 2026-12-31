#include "catdrive_proto.h"

#include <string.h>

/* U+00C0..U+00FF */
static const char k_latin1[] =
    "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTs"
    "aaaaaaaceeeeiiiidnooooo/ouuuuyty";

/* Decode one UTF-8 character of at most `len` bytes (len >= 1); invalid = '?'. */
static uint32_t next_codepoint(const uint8_t *s, size_t len, size_t *used)
{
    size_t extra = s[0] < 0x80 ? 0 : (s[0] & 0xE0) == 0xC0 ? 1 :
                   (s[0] & 0xF0) == 0xE0 ? 2 : (s[0] & 0xF8) == 0xF0 ? 3 : 4;
    *used = 1;
    if (extra == 0) return s[0];
    if (extra == 4 || extra >= len) return '?';
    uint32_t cp = s[0] & (0x3Fu >> extra);
    for (size_t i = 1; i <= extra; i++) {
        if ((s[i] & 0xC0) != 0x80) return '?';
        cp = (cp << 6) | (s[i] & 0x3Fu);
    }
    *used = extra + 1;
    return cp;
}

static const char *fold(uint32_t cp, char one[2])
{
    one[1] = '\0';
    if (cp >= 0x20 && cp < 0x7F) one[0] = (char)cp;
    else if (cp >= 0xC0 && cp <= 0xFF) one[0] = k_latin1[cp - 0xC0];
    else if (cp < 0x20 || cp == 0xA0 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F) one[0] = ' ';
    else if (cp >= 0x200B && cp <= 0x200F) return "";       /* zero-width marks */
    else if (cp >= 0x2010 && cp <= 0x2014) one[0] = '-';
    else if (cp == 0x2018 || cp == 0x2019) one[0] = '\'';
    else if (cp == 0xB7) one[0] = '-';
    else if (cp == 0x2026) return "...";
    else if (cp == 0x152) return "OE";
    else if (cp == 0x153) return "oe";
    else one[0] = '?';
    return one;
}

/* Append `len` bytes of UTF-8 to the text already in `out`. */
static void append_text(char *out, size_t cap, const uint8_t *s, size_t len)
{
    size_t n = strlen(out);
    while (len > 0) {
        size_t used;
        char one[2];
        const char *text = fold(next_codepoint(s, len, &used), one);
        s += used;
        len -= used;
        size_t text_len = strlen(text);
        if (n + text_len < cap) {
            memcpy(out + n, text, text_len);
            n += text_len;
        }
    }
    out[n] = '\0';
}

/* One "key=value" line. Unknown keys are ignored. */
static void read_line(catdrive_nav_t *nav, const uint8_t *line, size_t len)
{
    const uint8_t *equal = memchr(line, '=', len);
    if (!equal || equal + 1 == line + len) return;
    size_t key_len = (size_t)(equal - line);
    const uint8_t *value = equal + 1;
    size_t value_len = len - key_len - 1;

#define IS_KEY(name) (key_len == sizeof(name) - 1 && memcmp(line, name, key_len) == 0)
    if (IS_KEY("distToNext")) append_text(nav->title, sizeof(nav->title), value, value_len);
    else if (IS_KEY("totalDist")) append_text(nav->distance, sizeof(nav->distance), value, value_len);
    else if (IS_KEY("eta")) append_text(nav->eta, sizeof(nav->eta), value, value_len);
    else if (IS_KEY("iconHash")) append_text(nav->icon_hash, sizeof(nav->icon_hash), value, value_len);
    else if (IS_KEY("nextRd") || IS_KEY("nextRdDesc")) {    /* sent in this order */
        if (nav->directions[0]) append_text(nav->directions, sizeof(nav->directions), (const uint8_t *)" ", 1);
        append_text(nav->directions, sizeof(nav->directions), value, value_len);
    }
#undef IS_KEY
}

bool catdrive_proto_nav(catdrive_proto_t *p, const uint8_t *data, size_t len)
{
    catdrive_nav_t nav;
    memset(&nav, 0, sizeof(nav));
    while (len > 0) {
        const uint8_t *end = memchr(data, '\n', len);
        size_t line_len = end ? (size_t)(end - data) : len;
        read_line(&nav, data, line_len);
        size_t used = end ? line_len + 1 : line_len;
        data += used;
        len -= used;
    }
    /* The app sends every field empty when the trip ends. */
    nav.active = nav.title[0] || nav.distance[0] || nav.eta[0] || nav.directions[0];
    if (memcmp(&nav, &p->nav, sizeof(nav)) == 0) return false;
    p->nav = nav;
    return true;
}

static catdrive_icon_t *find_icon(const catdrive_proto_t *p, const char *hash)
{
    for (size_t i = 0; i < CATDRIVE_ICONS_KEPT; i++) {
        if (strcmp(p->icons[i].hash, hash) == 0) return (catdrive_icon_t *)&p->icons[i];
    }
    return NULL;
}

bool catdrive_proto_icon(catdrive_proto_t *p, const uint8_t *data, size_t len)
{
    if (len != CATDRIVE_ICON_MSG_LEN || data[CATDRIVE_HASH_LEN] != ';' ||
        memchr(data, '\0', CATDRIVE_HASH_LEN)) return false;
    char hash[CATDRIVE_HASH_LEN + 1] = {0};
    memcpy(hash, data, CATDRIVE_HASH_LEN);

    catdrive_icon_t *icon = find_icon(p, hash);
    if (icon) return false;     /* the hash identifies the pixels */
    icon = &p->icons[p->next_icon];
    p->next_icon = (p->next_icon + 1) % CATDRIVE_ICONS_KEPT;
    memcpy(icon->hash, hash, sizeof(hash));
    memcpy(icon->pixels, data + CATDRIVE_HASH_LEN + 1, CATDRIVE_ICON_BYTES);
    return strcmp(hash, p->nav.icon_hash) == 0;
}

void catdrive_proto_disconnect(catdrive_proto_t *p)
{
    memset(&p->nav, 0, sizeof(p->nav));
}

const uint8_t *catdrive_proto_current_icon(const catdrive_proto_t *p)
{
    if (!p->nav.active || !p->nav.icon_hash[0]) return NULL;
    const catdrive_icon_t *icon = find_icon(p, p->nav.icon_hash);
    return icon ? icon->pixels : NULL;
}
