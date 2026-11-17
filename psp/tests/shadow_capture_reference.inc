/* Frozen checkpoint 157568a capture path: independent packet/raster oracle. */
static void reference_clipped_triangle(void *opaque,const float t[3][3])
{Clipped *c=opaque;if(c->count==768)clipped_flush(c);memcpy(c->vertices+c->count,t,36);c->count+=3;}
static void reference_capture(void *player,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    if(!ni)return;
    if(packet_count==sizeof packets/sizeof *packets){work.overflow++;return;}
    if(nv>SHADOW_CITY_MAX_VERTICES){work.overflow++;return;}
    unsigned any=0,all=63,first=packet_count;unsigned char codes[SHADOW_CITY_MAX_VERTICES];
    for(unsigned i=0;i<nv;i++){unsigned code=reference_shadow_clip_code(&clip,v[i]);codes[i]=(unsigned char)code;any|=code;all&=code;}
    if(all)return;
    ShadowPacket *p=packets+packet_count;p->player=player!=NULL;
    if(!any) {
        p->v=sceGuGetMemory(nv*12);p->ix=sceGuGetMemory(ni*2);p->count=ni;
        memcpy(p->v,v,nv*12);memcpy(p->ix,ix,ni*2);work.bytes+=nv*12+((ni*2+3)&~3u);
        packet_count++;work.triangles+=ni/3;
    } else {
        Clipped output;output.count=0;output.player=player!=NULL;
        for(unsigned i=0;i<ni;i+=3) {
            float triangle[3][3];unsigned code[3];
            for(unsigned k=0;k<3;k++){memcpy(triangle[k],v[ix[i+k]],12);code[k]=codes[ix[i+k]];}
            reference_shadow_clip_triangle_codes(&clip,triangle,code,reference_clipped_triangle,&output);
        }
        clipped_flush(&output);
    }
    if(packet_count!=first){if(player)work.player_meshes++;else {work.city_meshes++;active_city=1;}}
}
