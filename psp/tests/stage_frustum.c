/* Every cache hit is independently checked against the original plane
   routines by the host-only wrapper. Complete city timelines also compare
   geometry, material state, masks, actor cones and changing source inputs. */
#define JGR_TEST_FRUSTUM_TIMELINE 1
#include "stage_prepare_reuse.c"

static void adversarial_certificates(void)
{
    unsigned char base=0;JgsHeader header={0};Stage s={.base=&base,.h=&header};
    __typeof__(source_render) saved=source_render;
    source_render.owner=&s;source_render.h=(void *)&header;
    float center[3]={900,68,-800},extent[3]={24,17,36};
    unsigned seed=78191,proof_hits=frustum_work[2];
    for(unsigned route=0;route<32;route++) {
        stage_frustum_forget();
        for(unsigned frame=0;frame<192;frame++) {
            float eye[3]={850+.06f*frame,72, -940+.03f*frame},clip[16],planes[6][4],guard[6][4],forward[3];
            float yaw=route*.2f+frame*.0004f;
            if(frame==80)eye[0]+=5000; /* jump out, then return */
            camera(eye,yaw,clip,planes,forward);
            if(frame>=112 && frame<144)clip[0]*=1.7f; /* projection change */
            clip_planes(clip,planes,guard);
            memcpy(stage_prepared.clip,clip,sizeof clip);memcpy(stage_prepared.planes,planes,sizeof planes);
            /* Object and mesh planes can differ; also cross into/out of
               the shared-plane fast path with certificates still resident. */
            if(frame>=32 && frame<64)stage_prepared.planes[0][3]+=sinf(frame*.08f)*3.f;
            stage_frustum_begin(&s,planes);
            ClipMathPlanes packed;clip_math_prepare(&packed,stage_prepared.planes);
            /* Revisit immutable boxes after collisions and many motion updates. */
            for(unsigned k=0;k<192;k++) {
                float point[3]={center[0]+k*11.f,center[1],center[2]-k*7.f};
                int want=!clip_math_box_visible(&packed,point,extent) ? -1:(int)clip_math_box_guard(&packed,point,extent,63);
                assert(stage_frustum_group(k+1,&packed,point,extent)==want);
            }
            ClipMathPlanes screen;clip_math_prepare(&screen,planes);
            for(unsigned k=0;k<48;k++) {
                JgsObj object={.cx=center[0]+k*11.f,.cy=center[1],.cz=center[2]-k*7.f,.r=60+k};
                StageBox box={{object.cx,object.cy,object.cz},{24,17,36}};
                int boxes=(frame%32)<24;
                unsigned reused=stage_frustum_rejected(k,boxes);
                if(reused==1)assert(!clip_math_sphere_visible(&screen,&object,object.r));
                else if(reused==2)assert(boxes && !clip_math_box_visible(&screen,box.center,box.extent));
                else {
                    int visible=stage_frustum_object_sphere(k,&screen,&object,object.r);
                    assert(visible==clip_math_sphere_visible(&screen,&object,object.r));
                    if(visible && boxes)assert(stage_frustum_object_box(k,&screen,&box)==
                        clip_math_box_visible(&screen,box.center,box.extent));
                }
            }
            if(frame==96) {
                planes[0][0]=NAN;stage_frustum_begin(&s,planes);
                assert(!frustum_motion.valid && !frustum_motion.active);
            }
            if(frame==160)for(unsigned d=0;d<2;d++)frustum_motion.travel[d][7]=0x00f00000u;
        }
        /* Finite boundaries one ULP either side must use the exact fallback
           when no positive margin can certify the comparison. */
        for(unsigned test=0;test<100;test++) {
            seed=seed*1664525u+1013904223u;
            float r=1+(seed>>24),p[6][4]={{1,0,0,0},{-1,0,0,1000},{0,1,0,1000},{0,-1,0,1000},{0,0,1,1000},{0,0,-1,1000}};
            float point[3]={nextafterf(-r,test&1 ? INFINITY:-INFINITY),0,0};
            ClipMathPlanes packed;clip_math_prepare(&packed,p);
            stage_frustum_forget();
            memcpy(stage_prepared.planes,p,sizeof p);stage_frustum_begin(&s,p);
            float e[3]={r,1,1};
            assert(stage_frustum_group(1,&packed,point,e)==(!clip_math_box_visible(&packed,point,e) ? -1:(int)clip_math_box_guard(&packed,point,e,63)));
            JgsObj object={.cx=point[0],.cy=point[1],.cz=point[2],.r=r};
            assert(stage_frustum_object_sphere(0,&packed,&object,r)==clip_math_sphere_visible(&packed,&object,r));
            assert(!stage_frustum_rejected(0,1)); /* no margin at this boundary */
        }
    }
    assert(frustum_work[2]>proof_hits+10000);
    printf("frustum proof checks passed: independently verified hits=%u\n",frustum_work[2]-proof_hits);
    stage_frustum_forget();source_render=saved;
}
int main(int argc,char **argv)
{adversarial_certificates();return frustum_timeline_main(argc,argv);}
