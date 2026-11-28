/*
 * Host unit tests for the streaming protocol parsers (main/stream_meta.c).
 * Build and run with ./test/run_host_tests.sh
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "stream_meta.h"

static int g_failures;

#define CHECK(cond, ...)                                        \
    do {                                                        \
        if (!(cond)) {                                          \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);         \
            printf(__VA_ARGS__);                                \
            printf("\n");                                       \
            g_failures++;                                       \
        }                                                       \
    } while (0)

static void test_m3u(void)
{
    char url[200];
    const char *m3u =
        "#EXTM3U\n"
        "#EXTINF:-1,FIP Culte\n"
        "http://icecast.radiofrance.fr/fipcultes-midfi.mp3?id=radiofrance\n"
        "http://other/stream.mp3\n";
    CHECK(stream_meta_first_url(m3u, url, sizeof(url)), "m3u: no url found");
    CHECK(strcmp(url, "http://icecast.radiofrance.fr/fipcultes-midfi.mp3?id=radiofrance") == 0,
          "m3u: got '%s'", url);

    /* CRLF line endings and uppercase scheme. */
    const char *crlf = "#EXTM3U\r\nHTTP://a.b/c.mp3\r\n";
    CHECK(stream_meta_first_url(crlf, url, sizeof(url)), "crlf: no url found");
    CHECK(strcmp(url, "HTTP://a.b/c.mp3") == 0, "crlf: got '%s'", url);

    /* Truncation must not overflow. */
    char tiny[12];
    memset(tiny, 0x7f, sizeof(tiny));
    CHECK(stream_meta_first_url(m3u, tiny, sizeof(tiny)), "tiny: no url found");
    CHECK(strlen(tiny) == sizeof(tiny) - 1, "tiny: length %u", (unsigned)strlen(tiny));

    CHECK(!stream_meta_first_url("#EXTM3U\n# nothing else\n", url, sizeof(url)),
          "m3u: should not find a URL");
}

static void test_pls(void)
{
    char url[200];
    const char *pls =
        "[playlist]\n"
        "NumberOfEntries=1\n"
        "File1=http://stream.example.net:8000/live\n"
        "Title1=FIP\n"
        "Length1=-1\n";
    CHECK(stream_meta_first_url(pls, url, sizeof(url)), "pls: no url found");
    CHECK(strcmp(url, "http://stream.example.net:8000/live") == 0, "pls: got '%s'", url);
}

static void test_icy(void)
{
    char title[128];

    /* Real world frame: 16-byte multiple, padded with NULs, trailing ';'. */
    const char frame[] = "StreamTitle='Daft Punk - One More Time';StreamUrl='';\0\0\0\0";
    stream_meta_stream_title(frame, sizeof(frame) - 1, title, sizeof(title));
    CHECK(strcmp(title, "Daft Punk - One More Time") == 0, "icy: got '%s'", title);

    /* Accented UTF-8 must survive byte for byte. */
    const char frame2[] = "StreamTitle='Édith Piaf - Non, je ne regrette rien';";
    stream_meta_stream_title(frame2, sizeof(frame2) - 1, title, sizeof(title));
    CHECK(strcmp(title, "Édith Piaf - Non, je ne regrette rien") == 0, "icy utf8: got '%s'", title);

    /* Empty title. */
    const char frame3[] = "StreamTitle='';StreamUrl='';";
    stream_meta_stream_title(frame3, sizeof(frame3) - 1, title, sizeof(title));
    CHECK(title[0] == '\0', "icy empty: got '%s'", title);

    /* Framing cut in the middle: must stay silent, not read past the block. */
    const char frame4[] = "StreamTitle='no closing quote";
    stream_meta_stream_title(frame4, sizeof(frame4) - 1, title, sizeof(title));
    CHECK(title[0] == '\0', "icy truncated: got '%s'", title);

    /* No StreamTitle at all. */
    const char frame5[] = "StreamUrl='http://x';";
    stream_meta_stream_title(frame5, sizeof(frame5) - 1, title, sizeof(title));
    CHECK(title[0] == '\0', "icy none: got '%s'", title);

    /* Empty buffer. */
    stream_meta_stream_title("", 0, title, sizeof(title));
    CHECK(title[0] == '\0', "icy zero length");
}

int main(void)
{
    test_m3u();
    test_pls();
    test_icy();
    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("stream_meta: all checks passed\n");
    return 0;
}
