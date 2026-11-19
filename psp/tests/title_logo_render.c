/* Compare source model matrices, materials and ordered triangles with the
   cropped title draw at integer and fractional animation frames. */
static void check_title_draw(const void *,const void *,int);
#define JGR_TEST_DRAW_OBSERVER(p,f,n,i,v) check_title_draw(v,i,n)
#define main pickup_fixture_main
#include "pickup_batch.c"
#undef main

static Chars bank;
static unsigned recording,tiles,draws,triangles,tile_pixels,vertex_checks;
enum { MAX_TITLE_FACES=4000,MAX_BATCH_VERTICES=2048 };
static unsigned char drawn[MAX_TITLE_FACES];
static float face_bounds[MAX_TITLE_FACES][4];
static int rect[4],sequence;
static float matrices[TITLE_MAX_BATCHES][16],screen[TITLE_MAX_BATCHES][4];
static unsigned char frame_covered[SCR_H][SCR_W];
static const float camera_view[16]={.99973935f,0,.02282903f,-3.179281f,.00089015f,.99923956f,-.03898169f,-4.580032f,
                                   -.02281167f,.03899186f,.99897909f,-605.68803f,0,0,0,1};
static const float camera_projection[16]={.6340139f,0,0,0,0,1.118848f,0,0,0,0,-1.0000061f,-.2000006f,0,0,-1,0};
unsigned gfx_title_tiles(void){return 6;}
void gfx_title_region_begin(int x,int y,int w,int h)
{
    rect[0]=x;rect[1]=y;rect[2]=x+w;rect[3]=y+h;
    assert(x>=0 && y>=0 && w>0 && h>0 && w<=TITLE_TILE_WIDTH && h<=TITLE_TILE_HEIGHT && x+w<=SCR_W && y+h<=SCR_H);
    for(int row=y;row<y+h;row++)for(int col=x;col<x+w;col++)assert(!frame_covered[row][col]++);
    memset(drawn,0,sizeof drawn);tiles++;tile_pixels+=w*h;sequence=-1;
}
void gfx_title_region_end(int x,int y,int w,int h)
{
    for(unsigned f=0;f<bank.h->n_idx/3;f++) {
        const float *r=face_bounds[f];
        if(r[2]>x && r[3]>y && r[0]<x+w && r[1]<y+h)assert(drawn[f]);
    }
}
static void mult(const float *m,const float p[4],float out[4],int column_major)
{
    for(int r=0;r<4;r++){out[r]=0;for(int k=0;k<4;k++)out[r]+=title_ge_float(m[column_major ? k*4+r:r*4+k])*p[k];}
}
static void check_title_draw(const void *verts,const void *indices,int count)
{
    unsigned b=0;while(b<bank.h->n_batches && chars_batch_vertices(&bank,bank.batch+b)!=verts)b++;
    assert(b<bank.h->n_batches);
    const JgcBatch *batch=bank.batch+b;
    const unsigned short *base=chars_batch_indices(&bank,batch);
    assert(count>0 && count%3==0 && count<=batch->n_idx);
    assert(gu.enabled[GU_ALPHA_TEST] && gu.enabled[GU_DEPTH_TEST] && !gu.depthmask && gu.enabled[GU_CULL_FACE] &&
           gu.frontface==GU_CCW && !gu.enabled[GU_BLEND] && !!gu.enabled[GU_TEXTURE_2D]==!(bank.batch[b].flags&4));
    if(recording){
        memcpy(matrices[b],gu_matrices[GU_MODEL],64);
        float *r=screen[b];r[0]=r[1]=INFINITY;r[2]=r[3]=-INFINITY;
        assert(indices==base && count==batch->n_idx && batch->n_vert<=MAX_BATCH_VERTICES);
        float projected[MAX_BATCH_VERTICES][3];
        const DrawVert *v=verts;
        for(unsigned i=0;i<bank.batch[b].n_vert;i++){
            float p[4]={v[i].x,v[i].y,v[i].z,1.f},q[4],e[4],c[4];
            mult(matrices[b],p,q,1);mult(camera_view,q,e,0);mult(camera_projection,e,c,0);
            projected[i][2]=c[3];
            if(c[3]<=.125f){r[0]=r[1]=-INFINITY;r[2]=r[3]=INFINITY;continue;}
            float px=(1.f+c[0]/c[3])*(SCR_W*.5f),py=(1.f-c[1]/c[3])*(SCR_H*.5f);
            projected[i][0]=px;projected[i][1]=py;
            r[0]=fminf(r[0],px);r[1]=fminf(r[1],py);r[2]=fmaxf(r[2],px);r[3]=fmaxf(r[3],py);vertex_checks++;
        }
        for(unsigned j=0;j<batch->n_idx;j+=3){
            float *bounds=face_bounds[(batch->idx_off+j)/3];
            bounds[0]=bounds[1]=INFINITY;bounds[2]=bounds[3]=-INFINITY;
            for(unsigned k=0;k<3;k++){
                const float *p=projected[base[j+k]];
                if(p[2]<=.125f){bounds[0]=bounds[1]=-INFINITY;bounds[2]=bounds[3]=INFINITY;break;}
                bounds[0]=fminf(bounds[0],p[0]);bounds[2]=fmaxf(bounds[2],p[0]);
                bounds[1]=fminf(bounds[1],p[1]);bounds[3]=fmaxf(bounds[3],p[1]);
            }
        }
    }else{
        assert(!memcmp(matrices[b],gu_matrices[GU_MODEL],64));
        const unsigned short *src=indices;
        unsigned source=0;
        for(int j=0;j<count;j+=3){
            while(source<batch->n_idx && memcmp(src+j,base+source,3*sizeof *src))source+=3;
            assert(source<batch->n_idx);
            int f=(batch->idx_off+source)/3;source+=3;
            assert(sequence<f && !drawn[f]);drawn[f]=1;sequence=f;
        }
        draws++;triangles+=count/3;
    }
}

static void check_pose(const float root[16],float frame,int hold)
{
    record_reset();chars_frame_begin();recording=1;
    for(unsigned m=0;m<4;m++) {
        if(hold && m<3) {
            const JgcChar *ch=bank.chars+m;CharPose pose[32];
            for(unsigned j=0;j<ch->nbones;j++)chars_sample_pose(&bank,ch,-1,0.f,j,pose+j);
            chars_draw_one_pose(&bank,m,root,pose,-1,0,0);
        }else chars_draw_one_xf(&bank,m,root,0,frame);
    }
    assert(draw_calls==37 && draw_triangles==3637);chars_frame_end();
    record_reset();chars_frame_begin();recording=0;memset(frame_covered,0,sizeof frame_covered);
    assert(chars_title_draw(&bank,root,camera_projection,camera_view,frame,hold));
    for(unsigned b=0;b<bank.h->n_batches;b++){
        const float *r=screen[b];
        int x0=(int)fminf(SCR_W,fmaxf(0,floorf(r[0]))),x1=(int)fminf(SCR_W,fmaxf(0,ceilf(r[2])));
        int y0=(int)fminf(SCR_H,fmaxf(0,floorf(r[1]))),y1=(int)fminf(SCR_H,fmaxf(0,ceilf(r[3])));
        if(x0<x1 && y0<y1)assert(frame_covered[y0][x0] && frame_covered[y1-1][x1-1]);
    }
    chars_frame_end();
}

int main(int argc,char **argv)
{
    assert(argc==2 && !chars_load(&bank,argv[1]));
    assert(bank.h->n_idx/3<=MAX_TITLE_FACES);
    float root[16];m_ident(root);root[0]=root[5]=root[10]=.0170000009f;
    root[3]=-10.6000004f;root[7]=28.1499996f;root[11]=600.f;
    chars_title_prepare(&bank,root,camera_projection,camera_view);assert(title_bank==&bank && title_key_valid);
    const int frames=930;
    for(int i=0;i<frames;i++){
        float frame=i*.5f;int hold=frame>=221.f;
        if(frame>=260.f)frame=160.f+fmodf(frame-160.f,100.f);
        check_pose(root,frame,hold);
    }
    assert(draws<frames*37*2 && triangles<frames*3637*2 && tile_pixels<(unsigned)frames*SCR_W*SCR_H);
    printf("Title logo checks passed: %d fractional frames, %u projected source vertices, %u tiles; draws %u->%u, triangles %u->%u, resolved pixels %u->%u\n",
        frames,vertex_checks,tiles,frames*37*4,draws,frames*3637*4,triangles,frames*SCR_W*SCR_H,tile_pixels);
    /* Both a changed title transform and an unavailable optional cache must
       still draw the held bind pose, in the same material/face order. */
    root[3]+=.25f;check_pose(root,229.25f,1);root[3]-=.25f;
    title_key_valid=0;check_pose(root,230.75f,1);
    chars_free(&bank);assert(!title_indices && !title_bank);

}
