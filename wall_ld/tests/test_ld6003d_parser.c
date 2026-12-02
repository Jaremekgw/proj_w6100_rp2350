#include "ld6003d_parser.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static bool feed(ld6003d_parser_t *p, const uint8_t *b, size_t n, size_t *len)
{
    bool found = false;
    for (size_t i=0;i<n;i++) if (ld6003d_parser_feed(p,b[i],len)) found = true;
    return found;
}
int main(void)
{
    ld6003d_parser_t p; ld6003d_parser_init(&p);
    uint8_t b[LD6003D_MAX_FRAME]; size_t len = 0;
    const uint8_t handshake[] = {1,0x80,0,0,0,0xff,0xff,0x7e};
    assert(ld6003d_make_frame(b,sizeof(b),0x8000,0xffff,NULL,0)==8);
    assert(!memcmp(b,handshake,8));
    uint8_t payload[4] = {2,0,0,0};
    const uint8_t cmd[] = {1,0x80,1,0,4,2,1,0x78,2,0,0,0,0xfd};
    assert(ld6003d_make_frame(b,sizeof(b),0x8001,0x0201,payload,4)==sizeof(cmd));
    assert(!memcmp(b,cmd,sizeof(cmd)));
    assert(!feed(&p,cmd,5,&len)); assert(feed(&p,cmd+5,sizeof(cmd)-5,&len));
    assert(len==sizeof(cmd) && !memcmp(p.data,cmd,len));
    b[12]^=1; assert(!feed(&p,b,sizeof(cmd),&len));
    assert(feed(&p,handshake,sizeof(handshake),&len));
    assert(p.invalid_frames>0);
    /* Captured 0x0A04 report from the tested miniPC setup. */
    const uint8_t captured[] = {0x01,0x66,0x31,0x00,0x18,0x0a,0x04,0xbf,
        0x01,0x00,0x00,0x00,0xf0,0x42,0x6d,0x3f,0x04,0x4e,0xf1,0x3f,
        0,0,0,0,0,0,0,0,0x01,0,0,0,0x9b};
    assert(feed(&p,captured,sizeof(captured),&len));
    assert(len==sizeof(captured) && !memcmp(p.data,captured,len));
    uint8_t big[LD6003D_MAX_PAYLOAD]; memset(big,0x42,sizeof(big));
    size_t n = ld6003d_make_frame(b,sizeof(b),42,0x0a08,big,sizeof(big));
    assert(n==sizeof(b)); assert(feed(&p,b,n,&len)); assert(len==n);
    assert(!ld6003d_make_frame(b,4,0,0,payload,4));
    puts("LD6003D TF parser tests passed");
}
