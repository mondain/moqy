#include "namespace.h"

#include <string.h>

int moqy_split_namespace(char *buffer, moq_bytes_t *parts, int capacity)
{
    int count = 0;
    char *cursor = buffer;
    if (!*cursor) return -1;
    while (*cursor) {
        if (count == capacity) return -1;
        char *slash = strchr(cursor, '/');
        if (slash) *slash = '\0';
        size_t length = strlen(cursor);
        if (!length) return -1;
        parts[count].data = (const uint8_t *)cursor;
        parts[count++].len = length;
        if (!slash) break;
        cursor = slash + 1;
        if (!*cursor) return -1;
    }
    return count;
}
