#include <unistd.h>
#include <errno.h>

#define MAXLINE 1500

static ssize_t my_read(int fd, char *ptr)
{
    static int read_cnt = 0;
    static char *read_ptr;
    static char read_buf[MAXLINE];

    if (read_cnt <= 0)
    {
    again:
        if ((read_cnt = read(fd, read_buf, sizeof(read_buf))) < 0)
        {
            if (errno == EINTR)
                goto again;
            return -1;
        }
        else if (read_cnt == 0)
        {
            return 0;
        }
        read_ptr = read_buf;
    }

    read_cnt--;
    *ptr = *read_ptr++;
    return 1;
}

ssize_t readline(int fd, void *vptr, size_t maxlen)
{
    ssize_t n, rc;
    char c, *ptr;

    ptr = (char *)vptr;   // in C++ ist der Cast von void* nötig

    for (n = 1; n < (ssize_t)maxlen; n++)
    {
        if ((rc = my_read(fd, &c)) == 1)
        {
            *ptr++ = c;
            if (c == '\n')
                break;            // newline wird mitgespeichert
        }
        else if (rc == 0)
        {
            if (n == 1)
                return 0;         // EOF, nichts gelesen
            else
                break;            // EOF, aber schon Daten gelesen
        }
        else
        {
            return -1;            // Fehler, errno wurde von read() gesetzt
        }
    }

    *ptr = 0;                     // mit '\0' abschließen
    return n;
}