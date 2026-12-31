/* CatDrive navigation messages, built by hand from the app's source. */
#include "catdrive_proto.h"

#include <stdio.h>
#include <string.h>

static unsigned checks, failures;
#define CHECK(expr) do { checks++; if (!(expr)) { failures++; \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); } } while (0)

static catdrive_proto_t p;

static bool nav(const char *text)
{
    return catdrive_proto_nav(&p, (const uint8_t *)text, strlen(text));
}

static bool icon(const char *hash, uint8_t fill, size_t len)
{
    uint8_t msg[CATDRIVE_ICON_MSG_LEN + 1];
    memset(msg, fill, sizeof(msg));
    memcpy(msg, hash, CATDRIVE_HASH_LEN);
    msg[CATDRIVE_HASH_LEN] = ';';
    return catdrive_proto_icon(&p, msg, len);
}

#define TRIP(hash) "nextRd=Rue de la Gare\nnextRdDesc=vers Nantes\ndistToNext=150 m\n" \
                   "totalDist=8,4 km\neta=14:32\nete=12 min\niconHash=" hash
#define NO_TRIP "nextRd=\nnextRdDesc=\ndistToNext=\ntotalDist=\neta=\nete=\niconHash="

static void test_navigation(void)
{
    memset(&p, 0, sizeof(p));
    CHECK(!nav(NO_TRIP));
    CHECK(nav(TRIP("0123456789")) && p.nav.active);
    CHECK(!strcmp(p.nav.title, "150 m"));
    CHECK(!strcmp(p.nav.distance, "8,4 km"));
    CHECK(!strcmp(p.nav.eta, "14:32"));
    CHECK(!strcmp(p.nav.directions, "Rue de la Gare vers Nantes"));
    CHECK(!strcmp(p.nav.icon_hash, "0123456789"));
    CHECK(!nav(TRIP("0123456789")));                    /* same content: no change */

    CHECK(nav("nextRd=Rerouting...\ndistToNext=") && p.nav.active);
    CHECK(!strcmp(p.nav.directions, "Rerouting...") && p.nav.title[0] == '\0');
    CHECK(nav(NO_TRIP) && !p.nav.active);

    CHECK(nav(TRIP("0123456789")));
    catdrive_proto_disconnect(&p);
    CHECK(!p.nav.active && p.nav.title[0] == '\0');
}

static void test_bad_text(void)
{
    memset(&p, 0, sizeof(p));
    CHECK(!nav("") && !nav("\n\n") && !nav("=") && !nav("eta") && !nav("other=1"));
    CHECK(nav("nextRd=a=b") && !strcmp(p.nav.directions, "a=b"));

    char msg[512] = "distToNext=";                      /* larger than its field */
    memset(msg + 11, 'A', sizeof(msg) - 11);
    CHECK(catdrive_proto_nav(&p, (const uint8_t *)msg, sizeof(msg)));
    CHECK(strlen(p.nav.title) == sizeof(p.nav.title) - 1 && p.nav.distance[0] == '\0');
}

static void test_icon(void)
{
    memset(&p, 0, sizeof(p));
    CHECK(nav(TRIP("aaaaaaaaaa")) && !catdrive_proto_current_icon(&p));
    CHECK(!icon("aaaaaaaaaa", 1, CATDRIVE_ICON_MSG_LEN - 1));
    CHECK(!icon("aaaaaaaaaa", 1, CATDRIVE_ICON_MSG_LEN + 1));
    CHECK(!catdrive_proto_icon(&p, (const uint8_t *)"", 0));
    CHECK(!catdrive_proto_current_icon(&p));

    CHECK(icon("aaaaaaaaaa", 1, CATDRIVE_ICON_MSG_LEN));
    const uint8_t *pixels = catdrive_proto_current_icon(&p);
    CHECK(pixels && pixels[0] == 1 && pixels[CATDRIVE_ICON_BYTES - 1] == 1);
    CHECK(!icon("aaaaaaaaaa", 1, CATDRIVE_ICON_MSG_LEN));    /* sent again after a reconnection */

    CHECK(!icon("bbbbbbbbbb", 2, CATDRIVE_ICON_MSG_LEN));    /* not the one shown */
    CHECK(nav(TRIP("bbbbbbbbbb")));
    pixels = catdrive_proto_current_icon(&p);
    CHECK(pixels && pixels[0] == 2);
    CHECK(nav(TRIP("aaaaaaaaaa")));                          /* sent once, still known */
    pixels = catdrive_proto_current_icon(&p);
    CHECK(pixels && pixels[0] == 1);

    for (int i = 0; i < CATDRIVE_ICONS_KEPT - 1; i++) {      /* fill up: the oldest goes first */
        char hash[CATDRIVE_HASH_LEN + 1];
        snprintf(hash, sizeof(hash), "%010d", i);
        icon(hash, 3, CATDRIVE_ICON_MSG_LEN);
    }
    CHECK(!catdrive_proto_current_icon(&p));
    CHECK(nav(TRIP("bbbbbbbbbb")) && catdrive_proto_current_icon(&p));

    catdrive_proto_disconnect(&p);
    CHECK(!catdrive_proto_current_icon(&p));
}

static void test_ascii(void)
{
    memset(&p, 0, sizeof(p));
    CHECK(nav("distToNext=1,2\xE2\x80\xAFkm\ntotalDist=\xC2\xA0\xE2\x82\xAC\neta=\xC3\n"
              "nextRd=Tournez \xC3\xA0 droite, C\xC5\x93ur d\xE2\x80\x99\xC3\x89t\xC3\xA9\xE2\x80\xA6"));
    CHECK(!strcmp(p.nav.title, "1,2 km"));
    CHECK(!strcmp(p.nav.distance, " ?"));
    CHECK(!strcmp(p.nav.eta, "?"));                     /* truncated character keeps the line end */
    CHECK(!strcmp(p.nav.directions, "Tournez a droite, Coeur d'Ete..."));
}

int main(void)
{
    test_navigation();
    test_bad_text();
    test_icon();
    test_ascii();
    printf("catdrive_proto: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
