#ifndef MOQY_NAMESPACE_H
#define MOQY_NAMESPACE_H

#include <moq/types.h>

/* Splits `buffer` at each '/', in place. The parts borrow from it. Returns their
 * count, or -1 when one is empty or there are more than `capacity`. */
int moqy_split_namespace(char *buffer, moq_bytes_t *parts, int capacity);

#endif
