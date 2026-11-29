/* The retail texture-list pointers for city slots 205, 225 and 241 are
   rebound from the active AREA archive. These four pages have no matching
   image in the converted bank. Locate them on the verified source disc. */
static int mip_shibuya_page(JgrDisc *disc,unsigned index,ShibuyaCityPage *page,unsigned char **out)
{
    static const struct {char area;unsigned pvrt,width,df;} sources[]={
        {'2',191664,256,3}, {'2',124624,256,4},
        {'3',73872,256,4}, {'4',243536,128,4}
    };
    char path[40];JgrDiscFile archive,file;unsigned char header[16];
    unsigned width=sources[index].width,df=sources[index].df,at=sources[index].pvrt;
    snprintf(path,sizeof path,"JETRADIO/STAGE1TXP_AREA%c.AFS",sources[index].area);
    if(jgr_disc_find(disc,path,&archive) || jgr_disc_afs(disc,&archive,1,&file) ||
       jgr_disc_read(disc,&file,at,header,sizeof header) || memcmp(header,"PVRT",4) ||
       header[8]!=1 || header[9]!=df || der_half(header+12)!=width || der_half(header+14)!=width)return -1;
    unsigned length=der_word(header+4);
    if(length<8 || length-8>file.size-at-16 || length>65536)return -1;
    MipSource source={1,df,width,length-8,at+16};
    unsigned target=SHIBUYA_PAGE_WIDTH,base_bytes=1024+target*target,flags;
    unsigned char *raw=mip_raw(disc,&file,&source),*base=malloc(base_bytes),*rgba=NULL;
    MipTexture t={0};int result=-1;
    if(!raw || !base)goto done;
    rgba=jgr_pvr_decode_payload(raw,source.bytes,1,df,width,width);
    if(!rgba || jgr_indexed_memory(rgba,width,width,target,target,base,base_bytes,&flags))goto done;
    t.width=t.height=target;t.fnv=der_fnv(base,base_bytes,2166136261u);
    if(df==4){
        if(mip_full_lower(raw,&source,base,&t))goto done;
    }else{
        t.layout=stage_texture_plan(base,target*target,NULL,0,0);
        t.layout.base_key=t.fnv;t.cost=stage_texture_storage(&t.layout,target,target);
        t.lower=malloc(t.cost);if(!t.lower)goto done;
        stage_texture_pack(t.lower,&t.layout,target,target,base,NULL);
    }
    *page=(ShibuyaCityPage){t.layout,t.cost};*out=t.lower;t.lower=NULL;result=0;
done:
    free(t.lower);free(rgba);free(base);free(raw);return result;
}
