#include <assert.h>
#include "../../src/launcher/update.c"

static int release_digest(const char* field)
{
    char text[512];
    int n = snprintf(text, sizeof(text),
        "{\"tag_name\":\"v1.2.40\",\"assets\":[{\"name\":\"melee-wii-v1.2.40.zip\","
        "\"browser_download_url\":\"https://example.org/update.zip\"%s}]}", field);
    assert(n > 0 && (size_t)n < sizeof(text));
    return read_release(text, (u32)n);
}

#define HEX32 "0123456789abcdef0123456789ABCDEF"
int main(void)
{
    assert(release_digest(",\"digest\":\"sha256:" HEX32 HEX32 "\"") == 0);
    assert(s_sha256[0] == 1 && s_sha256[31] == 0xef);
    assert(release_digest("") < 0);
    assert(release_digest(",\"digest\":null") < 0);
    assert(release_digest(",\"digest\":\"sha256:" HEX32 "\"") < 0);
    assert(release_digest(",\"digest\":\"sha256:" HEX32 HEX32 "0\"") < 0);
    assert(release_digest(",\"digest\":\"sha512:" HEX32 HEX32 "\"") < 0);
    assert(release_digest(",\"digest\":\"sha256:" HEX32 "0123456789abcdef0123456789ABCDEZ\"") < 0);
    puts("release digest checks passed");
    return 0;
}
