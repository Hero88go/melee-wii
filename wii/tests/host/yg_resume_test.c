/* Compile with the actual matchmaking implementation and --gc-sections. */
#include <assert.h>
#include <stdio.h>
#include "../../src/slippi/so_yg.c"
int main(void)
{
    SoSearch a = {0}, b = {0};
    char buf[32];
    const u8 code[] = {0x82,0x60,0x81,0x94,0x82,0x50};
    int tests=0;
    for (int i=0; i<5; ++i) for (int j=0; j<5; ++j) {
        a.mode=i;
        b.mode=j;
        for(int len=0;len<=SO_CONNECT_CODE_MAX;len++){
            a.connect_code_len=b.connect_code_len=len;
            assert(same_search(&a,&b)==(i==j));
            for(int k=0;k<len;k++){
                b.connect_code[k]=1;
                assert(same_search(&a,&b)==(i==j && i!=SO_MODE_DIRECT));
                b.connect_code[k]=0;
                ++tests;
            }
        }
    }
    a.mode=b.mode=SO_MODE_DIRECT;
    a.connect_code_len=b.connect_code_len=255;
    assert(!same_search(&a,&b));
    for(int len=-1;len<=255;len++) {
        so_yg_code_ascii(a.connect_code,len,buf,sizeof(buf));
        assert(!*buf);
    }
    so_yg_code_ascii(code,sizeof(code),buf,sizeof(buf));
    assert(!strcmp(buf,"A#1"));
    so_yg_code_ascii(code,5,buf,sizeof(buf));
    assert(!*buf);
    so_yg_code_ascii(code,6,buf,3);
    assert(!*buf);
    puts("direct code bounds passed");
    printf("%d changed search comparisons passed\n",tests);
    return 0;
}
