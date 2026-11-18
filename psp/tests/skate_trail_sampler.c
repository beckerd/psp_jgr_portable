/* Keep the original skater texture bounds while using a packed image stride. */
#define JGR_TEST_GUM_MODEL
#include "../src/skatefx_draw.c"
#include <assert.h>
#include <stdint.h>

static unsigned short sheets[2][128][256] __attribute__((aligned(16)));
static unsigned skater,draws;

static void sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    const TrailVertex *v=vertices;
    const unsigned short *tile=gu.texture;
    assert(!indices && (format&GU_TEXTURE_32BITF)==GU_TEXTURE_32BITF);
    assert(gu.texwidth==64 && gu.texheight==64 && gu.texstride==256);
    assert(gu.wrap_u==GU_CLAMP && gu.wrap_v==GU_CLAMP && !((uintptr_t)tile&15));
    for(int y=0;y<64;y++)for(int x=0;x<64;x++)assert(tile[y*gu.texstride+x]==skater);
    if(primitive==GU_TRIANGLE_FAN) {
        assert(count==4 && gu.dst==GU_ONE_MINUS_SRC_ALPHA);
        assert(v[0].u==0 && v[0].v==0 && v[2].u==127.f/256.f && v[2].v==127.f/256.f);
    } else {
        assert(primitive==GU_TRIANGLE_STRIP && count==20 && gu.dst==GU_FIX);
        assert(v[0].u==0 && v[0].v==.5f && v[19].u==63.f/64.f && v[19].v==63.f/64.f);
    }
    draws++;
}
int main(void)
{
    Tex2dSet bank={.n=2};
    for(unsigned i=0;i<2;i++) {
        bank.t[i]=(Tex2d){&sheets[i][0][0],256,128};
        for(unsigned y=0;y<128;y++)for(unsigned x=0;x<256;x++)sheets[i][y][x]=i*8+(y/64)*4+x/64;
    }
    SkateEffects effects={.dash_age=2};
    effects.trail[0].count=effects.trail_tails[0].count=10;
    for(skater=0;skater<16;skater++) {
        draws=0;gu_used=0;
        skate_ribbons_draw(&effects,skater,&bank);
        assert(draws==4);
    }
    return 0;
}
