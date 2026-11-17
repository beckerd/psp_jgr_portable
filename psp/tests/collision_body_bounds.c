/* Appended to an instrumented production collide.c by the Python driver. */
static unsigned seed=0x17b047u,comparisons,queries;
static unsigned random32(void){seed=seed*1664525u+1013904223u;return seed;}
static float jitter(float scale){return ((int)(random32()&65535)-32768)*(scale/32768.f);}
static void bounds_check(const ColTri *t,const float low[3],const float high[3])
{
    BodyBounds bounds=body_bounds(low,high);
    assert(body_outside_candidate(t,low,high,&bounds)==body_outside_reference(t,low,high));
    comparisons++;
}
static void query_check(Collision *c,const float old[3],const float a[3],const float b[3],float radius,unsigned mask,int capacity)
{
    ColBodyHit before[32],after[32];memset(before,0xa5,sizeof before);memset(after,0xa5,sizeof after);
    test_reference=1;reuse_forget(c);int expected=col_body(c,old,a,b,radius,mask,before,capacity);
    test_reference=0;reuse_forget(c);int actual=col_body(c,old,a,b,radius,mask,after,capacity);
    assert(actual==expected && !memcmp(before,after,sizeof before));queries++;
}
static void asset(const char *name,unsigned count)
{
    Collision c={0};assert(!col_load(&c,name));assert(c.source);
    ColTri moving={.v={-20,0,-20,0,0,20,20,0,-20},.mask=65535,.surf=3};
    int handle=col_surface_add(&c,&moving,NULL,1);assert(handle);
    unsigned first=queries,tests=comparisons;
    for(unsigned i=0;i<count;i++) {
        const ColTri *t=static_triangle(&c,random32()%c.source->nworld);
        float a[3],b[3],old[3],low[3],high[3];
        for(unsigned k=0;k<3;k++)a[k]=(t->v[k]+t->v[k+3]+t->v[k+6])/3.f;
        if(i%7==0)memcpy(a,t->v,12);
        for(unsigned k=0;k<3;k++){a[k]+=jitter(4);old[k]=a[k]+jitter(8);b[k]=a[k]+jitter(7);}
        if(i%3==0){old[1]=a[1]+8;a[1]+=2;b[1]=a[1]+5;}
        if(i%11==0)memcpy(b,a,12);
        float radius=i%13==0?0.f:i%13==1?.125f:i%13==2?25.f:2.5f;
        for(unsigned k=0;k<3;k++){low[k]=floorf(fminf(a[k],b[k])-radius);high[k]=ceilf(fmaxf(a[k],b[k])+radius);}
        bounds_check(t,low,high);
        bounds_check(static_triangle(&c,random32()%c.source->nworld),low,high);
        query_check(&c,old,a,b,radius,i%2?99:65535,i%5==0?1:i%5==1?3:32);
        if(i%97==0) {
            ColTri previous=moving;
            for(unsigned v=0;v<3;v++){moving.v[v*3]=a[0]+(v==0?-20:v==1?0:20);moving.v[v*3+1]=a[1];moving.v[v*3+2]=a[2]+(v==1?20:-20);}
            assert(col_surface_publish(&c,handle,&moving,&previous,1));query_check(&c,old,a,b,radius,65535,32);
        }
    }
    assert(col_surface_remove(&c,handle));
    assert(!col_add(&c,&moving,1));
    float a[3]={moving.v[0]+20,moving.v[1]+2,moving.v[2]+5},b[3]={a[0],a[1]+7,a[2]},old[3]={a[0],a[1]+10,a[2]};
    query_check(&c,old,a,b,2,65535,32);col_reset_extra(&c);query_check(&c,old,a,b,2,65535,32);
    assert(!col_set_world(&c,&moving,1));query_check(&c,old,a,b,2,65535,32);col_free(&c);
    printf("%s full_queries=%u bounds=%u\n",name,queries-first,comparisons-tests);
}
static void extreme_bounds(void)
{
    const float values[]={0.f,-0.f,0x1p-149f,-0x1p-149f,1.f,-1.f,128.f,-128.f,0x1p60f,-0x1p60f,FLT_MAX,-FLT_MAX};
    for(unsigned i=0;i<200000;i++) {
        ColTri t={0};float low[3],high[3];
        for(unsigned j=0;j<9;j++)t.v[j]=values[random32()%12];
        for(unsigned k=0;k<3;k++){float a=values[random32()%12],b=values[random32()%12];low[k]=fminf(a,b);high[k]=fmaxf(a,b);}
        bounds_check(&t,low,high);
    }
    /* Collinear points beyond a finite edge remain eligible under 0b7758. */
    ColTri t={.v={0,0,0,1,0,0,0,1,0}};float low[3]={3,0,0},high[3]={4,0,0};
    BodyBounds bounds=body_bounds(low,high);assert(!body_outside_candidate(&t,low,high,&bounds));
    bounds_check(&t,low,high);
}
int main(int argc,char **argv)
{
    assert(argc==2);assert(!chdir(argv[1]));extreme_bounds();
    asset("stage6.col",12000);asset("stage1.col",1500);asset("stage2.col",1500);asset("stage3.col",1500);asset("stage5.col",3000);
    printf("body bounds checks passed: %u exact bounds and %u byte-identical ordered full contact arrays\n",comparisons,queries);
    return 0;
}
