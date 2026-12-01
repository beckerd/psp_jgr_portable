"""Compare both visibility rankings with the original independent scan.

The scan with its bounded cache, and the ranking that skips patches which
cannot be among a cell's sixty-four, must each write the rows of a frozen
uncached scan. Synthetic inputs cover rolling-row reuse, stable score ties,
the top-64 cutoff, negative grid coordinates, bit-exact node scores across
wide finite input ranges, strong distant patches beside weak near ones,
allocation-failure and size-limit fallback, and ranking again in a workspace
that an interrupted ranking left behind.
No original game data is required.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HARNESS = r'''
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static int fail_cache;
static unsigned allocations;
static size_t largest;
static void *grid_malloc(size_t size)
{
    allocations++;
    if(size>largest)largest=size;
    return fail_cache ? NULL:malloc(size);
}
#define malloc grid_malloc
#include "portable_stage_derived.c"
#undef malloc

static void reference_node(const VSelected *selected,unsigned count,double x,double z,double *best)
{
    static const double heights[]={-128,0,64,192,384,768};
    for(unsigned iy=0;iy<6;iy++)for(unsigned i=0;i<count;i++) {
        double d[3]={(double)selected[i].center[0]-x,(double)selected[i].center[1]-heights[iy],(double)selected[i].center[2]-z};
        double squared=d[0]*d[0]+d[1]*d[1]+d[2]*d[2];if(squared<25)squared=25;
        double facing=selected[i].area[0]*d[0]+selected[i].area[1]*d[1]+selected[i].area[2]*d[2];
        double fraction=facing/squared,score=fraction*fraction/squared;if(score>best[i])best[i]=score;
    }
}
static int node_bits(void)
{
    VSelected selected[128]={0};unsigned random=1999;
    for(unsigned iteration=0;iteration<100;iteration++) {
        for(unsigned i=0;i<128;i++)for(unsigned k=0;k<3;k++) {
            random=random*1664525u+1013904223u;
            selected[i].center[k]=ldexpf((float)((int)(random&65535)-32768),(int)(random%200)-100);
            random=random*1664525u+1013904223u;
            selected[i].area[k]=ldexpf((float)((int)(random&65535)-32768),(int)(random%200)-100);
        }
        double expected[128]={0},actual[128]={0};
        for(unsigned node=0;node<10;node++) {
            double x=((int)iteration-50)*256.,z=((int)node-5)*256.;
            reference_node(selected,128,x,z,expected);vis_grid_node(selected,128,x,z,actual);
            if(memcmp(expected,actual,sizeof expected))return 25;
        }
        /* The skipping ranking scores one patch at one column, with the
         * height terms taken from a table: the same bits. */
        double single[128]={0};
        for(unsigned i=0;i<128;i++) {
            VHeights h;const double y=selected[i].center[1];
            for(unsigned iy=0;iy<6;iy++){double dy=y-vis_heights[iy];h.yy[iy]=dy*dy;h.fy[iy]=selected[i].area[1]*dy;}
            for(unsigned node=0;node<10;node++) {
                double value=vis_patch_node(selected+i,&h,((int)iteration-50)*256.,((int)node-5)*256.);
                if(vis_unknown(&value))return 26;
                if(value>single[i])single[i]=value;
            }
        }
        if(memcmp(expected,single,sizeof expected))return 27;
    }
    return 0;
}

/* Frozen, uncached cell scan: the independent output oracle. */
static int reference_grid(FILE *out,const VSelected *selected,unsigned count,int gx,int gz,unsigned nx,unsigned nz)
{
    static const double heights[]={-128,0,64,192,384,768};
    double *best=calloc(count ? count:1,sizeof *best);if(!best)return -1;
    for(unsigned z=0;z<nz;z++)for(unsigned x=0;x<nx;x++) {
        memset(best,0,count*sizeof *best);
        for(unsigned ix=0;ix<3;ix++)for(unsigned iz=0;iz<3;iz++)for(unsigned iy=0;iy<6;iy++) {
            double camera[3]={(gx+(int)x+ix*.5)*512,heights[iy],(gz+(int)z+iz*.5)*512};
            for(unsigned i=0;i<count;i++) {
                double d[3];for(unsigned k=0;k<3;k++)d[k]=(double)selected[i].center[k]-camera[k];
                double squared=d[0]*d[0]+d[1]*d[1]+d[2]*d[2];if(squared<25)squared=25;
                double facing=selected[i].area[0]*d[0]+selected[i].area[1]*d[1]+selected[i].area[2]*d[2];double fraction=facing/squared,score=fraction*fraction/squared;if(score>best[i])best[i]=score;
            }
        }
        unsigned ids[64],n=0;for(unsigned i=0;i<count;i++) {
            unsigned at=n;while(at && best[i]>best[ids[at-1]]){if(at<64)ids[at]=ids[at-1];at--;}
            if(at<64){ids[at]=i;if(n<64)n++;}
        }
        unsigned char row[128];for(unsigned i=0;i<64;i++){unsigned id=i<n ? ids[i]:65535;row[i*2]=id;row[i*2+1]=id>>8;}
        if(der_write(out,row,sizeof row)){free(best);return -1;}
    }
    free(best);return 0;
}
static unsigned ranked,skipped_columns,ranked_columns;
/* The skipping ranking against the same oracle: `expected` holds the rows. */
static int compare_rank(const unsigned char *expected,const VSelected *selected,unsigned count,int gx,int gz,unsigned nx,unsigned nz,int wanted)
{
    size_t bytes=vis_rank_bytes(count,nx,nz);
    if(!bytes)return wanted ? 10:0;
    if(!wanted || (bytes&63))return 11;
    unsigned char *block=malloc(bytes+64),*guard=block ? block+bytes:NULL;if(!block)return 12;
    memset(block,0x5a,bytes+64);
    for(unsigned pass=0;pass<2;pass++) {
        VRank *job=vis_rank_layout(block,selected,count,gx,gz,nx,nz),before=*job;
        if(job->bytes!=bytes || job->state || job->rows_at+(size_t)nx*nz*128>bytes)return 13;
        vis_rank(job);
        before.state=1;if(memcmp(job,&before,sizeof before))return 14;
        if(memcmp(block+job->selected_at,selected,count*sizeof *selected))return 15;
        if(memcmp(block+job->rows_at,expected,(size_t)nx*nz*128))return 16;
        for(unsigned i=0;i<64;i++)if(guard[i]!=0x5a)return 17;
        if(!pass) {
            /* Scores the last cell row never asked for. */
            const double *cache=(const double *)(block+job->cache_at);size_t values=3*((size_t)nx*2+1)*count;
            for(size_t i=0;i<values;i++)skipped_columns+=(unsigned)vis_unknown(cache+i);
            ranked_columns+=(unsigned)values;ranked++;
            /* What a stopped worker leaves: every table half written. */
            for(size_t i=job->heights_at;i<bytes;i++)block[i]=(unsigned char)(i*37u+11u);
        }
    }
    free(block);return 0;
}
static int compare(const VSelected *selected,unsigned count,int gx,int gz,unsigned nx,unsigned nz,int wanted)
{
    FILE *reference=tmpfile();if(!reference)return 1;
    if(reference_grid(reference,selected,count,gx,gz,nx,nz))return 2;
    size_t row_bytes=(size_t)nx*nz*128;unsigned char *expected=malloc(row_bytes ? row_bytes:1);
    rewind(reference);if(!expected || fread(expected,1,row_bytes,reference)!=row_bytes)return 8;
    int rank_result=compare_rank(expected,selected,count,gx,gz,nx,nz,wanted);free(expected);
    if(rank_result)return rank_result;
    for(unsigned mode=0;mode<2;mode++) {
        FILE *actual=tmpfile();if(!actual)return 3;
        fail_cache=(int)mode;allocations=0;largest=0;
        if(vis_grid_scan(actual,selected,count,gx,gz,nx,nz))return 4;
        size_t bytes=((size_t)nx*2+1)*count*3*sizeof(double);
        if(allocations!=(unsigned)(count && bytes<=340u*1024u) || largest>340u*1024u)return 5;
        if(ftell(actual)!=(long)(nx*nz*128u))return 6;
        rewind(reference);rewind(actual);
        for(unsigned i=0;i<nx*nz*128u;i++)if(fgetc(actual)!=fgetc(reference))return 7;
        fclose(actual);
    }
    fclose(reference);return 0;
}
int main(void)
{
    int result=node_bits();if(result)return result;
    const unsigned counts[]={0,1,63,64,65,137,629,1024};
    VSelected selected[1024]={0};
    unsigned random=17;
    for(unsigned i=0;i<1024;i++) {
        for(unsigned k=0;k<3;k++) {
            random=random*1664525u+1013904223u;selected[i].center[k]=(float)((int)(random%81920)-40960)*.125f;
            random=random*1664525u+1013904223u;selected[i].area[k]=(float)((int)(random%8192)-4096)*.25f;
        }
        if(i%8 && i%8<4)selected[i]=selected[i-1];
        if(i%11==0)memset(selected[i].area,0,sizeof selected[i].area);
    }
    /* Camera-on-plane clamp and exact score ties at the top-64 boundary. */
    for(unsigned i=0;i<70;i++) {
        memset(selected[i].center,0,sizeof selected[i].center);
        selected[i].area[0]=0;selected[i].area[1]=4096;selected[i].area[2]=0;
    }
    for(unsigned i=0;i<sizeof counts/sizeof counts[0];i++) {
        /* More patches than a row holds: only then is there anything to skip. */
        int result=compare(selected,counts[i],-3,-4,5,7,counts[i]>64);
        if(result){fprintf(stderr,"count=%u result=%d\n",counts[i],result);return result;}
    }
    result=compare(selected,1024,65530,-65535,9,2,0); /* cache size limit */
    if(!result)result=compare(selected,65,-65535,65530,1,1,1);
    if(!result)result=compare(selected,629,-3,-4,11,13,1); /* largest real cache */
    if(!result)result=compare(selected,1024,-3,-7,6,14,1); /* most patches, longest grid */
    if(result){fprintf(stderr,"result=%d\n",result);return result;}
    /* The skip must hold where nearness and strength disagree: weak patches
     * inside the grid, strong ones far outside it, areas across sixty binary
     * orders of magnitude, and rows whose sixty-fourth score is a tie. */
    for(unsigned round=0;round<24 && !result;round++) {
        unsigned count=65+(round*131)%960;
        for(unsigned i=0;i<count;i++) {
            for(unsigned k=0;k<3;k++) {
                random=random*1664525u+1013904223u;
                float spread=i%3==0 ? 600000.f:i%3==1 ? 4000.f:300.f;
                selected[i].center[k]=((float)(int)(random%65536)-32768.f)/32768.f*spread;
                random=random*1664525u+1013904223u;
                selected[i].area[k]=ldexpf((float)((int)(random&65535)-32768),(int)((random>>16)%60)-(i%3==0 ? 10:40));
            }
            if(round%4==1 && i%5==0 && i)selected[i]=selected[i-1];
            if(round%4==2 && i%7==0)memset(selected[i].area,0,sizeof selected[i].area);
            if(round%4==3 && i<200){selected[i].center[1]=64;selected[i].area[0]=selected[i].area[2]=0;selected[i].area[1]=(float)(1+i/67);}
        }
        /* The workspace's two limits: three rolling rows of column scores in
         * 340 KiB, and the distance table in 256 KiB. Beyond them, the scan. */
        unsigned nx=3+round%9,nz=2+round%12;
        int wanted=(2u*nx+1u)*count*24u<=340u*1024u && (1u+nx+nz)*count*8u<=256u*1024u;
        result=compare(selected,count,-4-(int)(round%5),-6+(int)(round%3),nx,nz,wanted);
        if(result)fprintf(stderr,"round=%u count=%u result=%d\n",round,count,result);
    }
    if(result)return result;
    /* Skipping is the point: fewer than half the columns' scores computed
     * would be typical; none skipped means the test above tested nothing. */
    printf("ranked=%u skipped=%u of %u\n",ranked,skipped_columns,ranked_columns);
    return ranked>=24 && skipped_columns>ranked_columns/5 ? 0:30;
}
'''


class VisibilityGridTests(unittest.TestCase):
    def test_exact_ranking_and_optional_cache_fallback(self):
        with tempfile.TemporaryDirectory(prefix="jgr-vis-grid-") as directory:
            work = Path(directory)
            source = work / "grid.c"
            source.write_text(HARNESS)
            exe = work / "grid"
            flags = os.environ.get("JGR_TEST_CFLAGS", "").split()
            subprocess.run([
                os.environ.get("CC", "cc"), "-std=c99", "-D_XOPEN_SOURCE=700",
                "-O2", "-ffp-contract=off", "-Wall", "-Wextra", "-Werror",
                *flags, "-I" + str(ROOT / "psp/src"), str(source),
                str(ROOT / "psp/src/portable_disc.c"),
                str(ROOT / "psp/src/portable_indexed.c"),
                str(ROOT / "psp/src/portable_convert.c"), "-lm", "-o", str(exe),
            ], check=True)
            subprocess.run([str(exe)], check=True, timeout=120)


if __name__ == "__main__":
    unittest.main()
