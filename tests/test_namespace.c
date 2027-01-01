#include "namespace.h"

#include <assert.h>
#include <string.h>

static int split(const char *text, moq_bytes_t *parts, int capacity)
{
    static char buffer[64];
    strcpy(buffer, text);
    return moqy_split_namespace(buffer, parts, capacity);
}

int main(void)
{
    moq_bytes_t parts[3];
    assert(split("live", parts, 3) == 1);
    assert(parts[0].len == 4 && !memcmp(parts[0].data, "live", 4));
    assert(split("live/cam/1", parts, 3) == 3);
    assert(parts[1].len == 3 && !memcmp(parts[1].data, "cam", 3));
    assert(parts[2].len == 1 && !memcmp(parts[2].data, "1", 1));
    assert(split("a/b/c/d", parts, 3) == -1);
    assert(split("", parts, 3) == -1);
    assert(split("/live", parts, 3) == -1);
    assert(split("live/", parts, 3) == -1);
    assert(split("live//cam", parts, 3) == -1);
    return 0;
}
