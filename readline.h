#ifndef READLINE_H
#define READLINE_H

#include <sys/types.h>   
#include <cstddef>       

ssize_t readline(int fd, void *vptr, size_t maxlen);

#endif