/* Frozen pre-audit exact integer float and render-dot arithmetic. */
#ifndef TEST_REFERENCE_FLOAT_FAST_H
#define TEST_REFERENCE_FLOAT_FAST_H
#include <stdint.h>
#include <string.h>
/* Exact normal-number arithmetic for Allegrex's integer multiplier. Every
   aligned significand fits below bit 63. Return 0 when the original scalar
   path is required; this is numeric dispatch, not an approximate result. */
static inline int reference_round_integer(uint64_t magnitude,int exponent,uint32_t sign,float *out,int exact_double)
{
    if(!magnitude){*out=0.f;return 1;}
    unsigned upper=(unsigned)(magnitude>>32);
    int bit=upper ? 63-__builtin_clz(upper):31-__builtin_clz((unsigned)magnitude);
    /* Preserve legacy libm's binary64 intermediate where requested. */
    if(exact_double && bit>52)return 0;
    int power=exponent+bit;
    if(power< -126 || power>127)return 0;
    uint32_t mantissa;
    if(bit<=23)mantissa=(uint32_t)magnitude<<(23-bit);
    else {
        unsigned lost=bit-23;mantissa=(uint32_t)(magnitude>>lost);
        uint64_t remainder=magnitude-((uint64_t)mantissa<<lost),half=UINT64_C(1)<<(lost-1);
        if(remainder>half || (remainder==half && (mantissa&1)))mantissa++;
    }
    uint32_t result=sign|((unsigned)(power+126)*0x800000u+mantissa);
    memcpy(out,&result,4);return 1;
}
static inline int reference_add_products(uint64_t p,uint64_t q,int exponent,int shift,uint32_t sign,uint32_t signq,float *out,int exact_double)
{
    if(shift>=0)q<<=shift;else {p<<=-shift;exponent+=shift;}
    uint64_t magnitude;
    if(sign==signq)magnitude=p+q;
    else if(p>=q)magnitude=p-q;
    else {magnitude=q-p;sign=signq;}
    return reference_round_integer(magnitude,exponent,sign,out,exact_double);
}
static inline int reference_fast_fmac(float x,float y,float z,float *out,int exact_double)
{
    uint32_t ix,iy,iz;memcpy(&ix,&x,4);memcpy(&iy,&y,4);memcpy(&iz,&z,4);
    unsigned ex=(ix>>23)&255,ey=(iy>>23)&255,ez=(iz>>23)&255;
    int shift=(int)ez-(int)ex-(int)ey+150;
    if(!ex || ex==255 || !ey || ey==255 || !ez || ez==255 || shift< -14 || shift>39)return 0;
    uint64_t p=(uint64_t)((ix&0x7fffffu)|0x800000u)*((iy&0x7fffffu)|0x800000u);
    uint64_t q=(iz&0x7fffffu)|0x800000u;
    return reference_add_products(p,q,(int)ex+(int)ey-300,shift,(ix^iy)&0x80000000u,iz&0x80000000u,out,exact_double);
}
/* Two products whose aligned sum is exactly representable in binary64.
   This preserves Ninja FTRV's double sum and final float rounding. */
static inline int reference_fast_dot2(float a,float b,float c,float d,float *out)
{
    uint32_t ia,ib,ic,id;memcpy(&ia,&a,4);memcpy(&ib,&b,4);memcpy(&ic,&c,4);memcpy(&id,&d,4);
    unsigned ea=(ia>>23)&255,eb=(ib>>23)&255,ec=(ic>>23)&255,ed=(id>>23)&255;
    int shift=(int)ec+(int)ed-(int)ea-(int)eb;
    if(!ea || ea==255 || !eb || eb==255 || !ec || ec==255 || !ed || ed==255 || shift< -5 || shift>5)return 0;
    uint64_t p=(uint64_t)((ia&0x7fffffu)|0x800000u)*((ib&0x7fffffu)|0x800000u);
    uint64_t q=(uint64_t)((ic&0x7fffffu)|0x800000u)*((id&0x7fffffu)|0x800000u);
    return reference_add_products(p,q,(int)ea+(int)eb-300,shift,(ia^ib)&0x80000000u,(ic^id)&0x80000000u,out,1);
}
/* Three 48-bit products within three exponent steps sum in at most 53
   bits. Both ordered binary64 additions are therefore exact as well. */
static inline int reference_fast_dot3(const float *a,const float *b,float *out)
{
    uint64_t product[3];unsigned sign[3];int exponent[3],lowest=1000,highest=-1000;
    for(int k=0;k<3;k++) {
        uint32_t x,y;memcpy(&x,a+k,4);memcpy(&y,b+k,4);
        unsigned ex=(x>>23)&255,ey=(y>>23)&255;
        if(!ex || ex==255 || !ey || ey==255)return 0;
        exponent[k]=(int)ex+(int)ey-300;sign[k]=(x^y)>>31;
        if(exponent[k]<lowest)lowest=exponent[k];
        if(exponent[k]>highest)highest=exponent[k];
        if(highest-lowest>3)return 0;
        product[k]=(uint64_t)((x&0x7fffffu)|0x800000u)*((y&0x7fffffu)|0x800000u);
    }
    int64_t sum=0;
    for(int k=0;k<3;k++) {
        int64_t value=(int64_t)(product[k]<<(exponent[k]-lowest));
        sum+=sign[k] ? -value:value;
    }
    return reference_round_integer(sum<0 ? (uint64_t)-sum:(uint64_t)sum,lowest,sum<0 ? 0x80000000u:0,out,1);
}
#endif

#ifndef TEST_REFERENCE_RENDER_DOT_H
#define TEST_REFERENCE_RENDER_DOT_H

/* Exact ordered binary64 dot, accelerated for the normal finite range used
   by render transforms. Allegrex has a 32-bit FPU but a 64-bit integer
   product. Align the exact 24x24 products and reproduce each double sum's
   53-bit nearest/even rounding before the final float conversion. */
static inline float reference_render_dot(const float *a,const float *b,unsigned n)
{
#ifndef JGR_RENDER_DOT_REFERENCE
    uint64_t product[4]={0};unsigned sign[4];int exponent[4],low=1000,high=-1000;
    for(unsigned i=0;i<n;i++) {
        uint32_t x,y;memcpy(&x,a+i,4);memcpy(&y,b+i,4);
        unsigned ex=(x>>23)&255,ey=(y>>23)&255;
        if(ex==255 || ey==255)goto fallback;
        if(!(x&0x7fffffff) || !(y&0x7fffffff))continue;
        if(!ex || !ey)goto fallback;
        exponent[i]=(int)ex+(int)ey-300;sign[i]=(x^y)>>31;
        if(exponent[i]<low)low=exponent[i];
        if(exponent[i]>high)high=exponent[i];
        if(high-low>12)goto fallback;
        product[i]=(uint64_t)((x&0x7fffffu)|0x800000u)*((y&0x7fffffu)|0x800000u);
    }
    if(low==1000)goto fallback; /* Preserve all-negative signed zero. */
    int64_t sum=0;
    for(unsigned i=0;i<n;i++)if(product[i]) {
        int64_t term=(int64_t)(product[i]<<(exponent[i]-low));
        sum+=sign[i] ? -term:term;
        uint64_t mag=sum<0 ? (uint64_t)-sum:(uint64_t)sum;
        unsigned upper=(unsigned)(mag>>32);
        if(upper) {
            int lost=11-__builtin_clz(upper); /* top bit - 52 */
            if(lost>0) {
                uint64_t half=UINT64_C(1)<<(lost-1),mask=(half<<1)-1,tail=mag&mask;
                uint64_t rounded=mag&~mask;
                if(tail>half || (tail==half && ((mag>>lost)&1)))rounded+=half<<1;
                sum=sum<0 ? -(int64_t)rounded:(int64_t)rounded;
            }
        }
    }
    float result;
    if(reference_round_integer(sum<0 ? (uint64_t)-sum:(uint64_t)sum,low,sum<0 ? 0x80000000u:0,&result,0))return result;
fallback:;
#endif
    double total=(double)a[0]*b[0];
    for(unsigned i=1;i<n;i++)total+=(double)a[i]*b[i];
    return (float)total;
}
#endif
