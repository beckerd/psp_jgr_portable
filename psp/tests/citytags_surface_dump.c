/* Host-only extraction for the offline graffiti/surface alignment audit.
   Reuse the production matrix path and the sanitizer fixture's PSP stubs. */
#define main citytags_offset_fixture_main
#include "citytags_offset.c"
#undef main

int main(int argc,char **argv)
{
    assert(argc==3);unsigned bytes;
    unsigned char *data=read_file(argv[1],&bytes);
    assert(bytes>=8 && !memcmp(data,"CWT1",4));
    unsigned count;memcpy(&count,data+4,4);
    FILE *out=fopen(argv[2],"wb");assert(out);
    assert(fwrite(&count,4,1,out)==1);
    unsigned at=8;
    for(unsigned i=0;i<count;i++) {
        assert(at+4+sizeof(GfoTemplate)<=bytes);
        unsigned size;memcpy(&size,data+at,4);
        const GfoTemplate *t=(const void *)(data+at+4);
        assert(t->nbones==1 && t->nvertex%3==0);
        assert(size==4+sizeof *t+sizeof(JgcBone)+t->nvertex*(sizeof(GfoVertex)+4));
        assert(size<=bytes-at);
        float original[16],adjusted[64][16];Spot spot={0};
        const JgcBone *b=gfo_bones(t);
        chars_local_matrix(original,b->ev,b->pos,b->ang,b->scl);
        wall_matrices(t,&spot,adjusted);
        assert(fwrite(t,4,8,out)==8);
        const GfoVertex *v=gfo_vertices(t);
        for(unsigned j=0;j<t->nvertex;j++) {
            assert(v[j].bone==0);
            float p[6];wall_position(original,v[j].pos,p);
            wall_position(adjusted[0],v[j].pos,p+3);
            assert(fwrite(p,4,6,out)==6);
        }
        at+=size;
    }
    assert(at==bytes);assert(!fclose(out));free(data);return 0;
}
