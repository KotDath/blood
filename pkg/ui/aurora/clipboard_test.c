#include "clipboard.c"
#undef NDEBUG
#include <assert.h>
#include <time.h>

uint64_t input_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000ull+t.tv_nsec;
}

int main(void) {
    AuroraClipboard c={0};
    mime(&c,NULL,legacy);
    mime(&c,NULL,plain);
    mime(&c,NULL,upper);
    assert(c.pending_type==upper);
    mime(&c,NULL,utf8);
    mime(&c,NULL,plain);
    assert(c.pending_type==utf8);
    const char *types[]={legacy,plain,upper,utf8};
    const size_t sizes[]={12,4096,4097,LIMIT,LIMIT+1};
    for (unsigned i=0;i<5;i++) {
        int fd[2];
        assert(!pipe(fd));
        c.length=sizes[i];
        c.owned=malloc(c.length);
        assert(c.owned);
        memset(c.owned,'a',c.length);
        send_data(&c,NULL,types[i%4],fd[1]);
        assert(receive_text(&c,fd[0],input_now()+2000000000)==(c.length<=LIMIT));
        if (c.length<=LIMIT) {
            assert(c.received_len==c.length && !memcmp(c.owned,c.received,c.length));
        }
        close(fd[0]);
        forget_received(&c);
        free(c.owned);
    }
    int fd[2];
    assert(!pipe(fd));
    assert(!receive_text(&c,fd[0],input_now()+1000000));
    assert(write(fd[1],"\xf0\x9f",2)==2);
    close(fd[1]);
    assert(!receive_text(&c,fd[0],input_now()+100000000));
    assert(!c.received && !c.received_len);
    close(fd[0]);
}
