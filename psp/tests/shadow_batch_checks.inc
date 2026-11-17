/* Independent old GE submission order over the same clipped geometry.
 * This deliberately does not use the shipping draw_volumes implementation.
 * Comparison includes all eight stencil bits, not only a shaded/unshaded mask. */
static void unbatched_draw_volumes(int actors)
{
    for(unsigned i=0;i<packet_count;i++) {
        const ShadowPacket *p=packets+i;if(actors&&p->player)continue;
        int format=GU_VERTEX_32BITF|GU_TRANSFORM_3D|(p->ix?GU_INDEX_16BIT:0);
        sceGuFrontFace(GU_CW);sceGuStencilOp(GU_KEEP,GU_INCR,GU_KEEP);
        sceGuDrawArray(GU_TRIANGLES,format,p->count,p->ix,p->v);
        sceGuFrontFace(GU_CCW);sceGuStencilOp(GU_KEEP,GU_DECR,GU_KEEP);
        sceGuDrawArray(GU_TRIANGLES,format,p->count,p->ix,p->v);work.draws+=2;
    }
}
static void unbatched_world(void)
{
    if(!packet_count)return;
    sceGuClearStencil(128);sceGuClear(GU_STENCIL_BUFFER_BIT);
    volume_state(0);unbatched_draw_volumes(0);resolve(128,255);
}
static void unbatched_receivers_end(void)
{
    if(receivers){receivers=0;volume_state(1);if(receiver_marked){unbatched_draw_volumes(1);resolve(64,127);}else restore();}
}
static void reversed_city_box(void)
{
    float v[8][3]={{-2,-2,-8},{2,-2,-8},{2,2,-8},{-2,2,-8},
        {-2,-2,-4},{2,-2,-4},{2,2,-4},{-2,2,-4}};
    uint16_t ix[36];for(unsigned i=0;i<36;i+=3){ix[i]=cube_indices[i];ix[i+1]=cube_indices[i+2];ix[i+2]=cube_indices[i+1];}
    level_shadow_draw_capture(NULL,v,8,ix,36);
}
static void batch_equivalence(void)
{
    float expected_colour[HEIGHT][WIDTH];unsigned expected_stencil[HEIGHT][WIDTH];
    float actor_colour[HEIGHT][WIDTH];unsigned actor_stencil[HEIGHT][WIDTH];
    unsigned saved=0,cases=0;
    for(unsigned trial=0;trial<160;trial++) {
        unsigned before_draws=0;
        for(unsigned mode=0;mode<2;mode++) {
            setup();
            /* All receivers begin at the ordinary world reference 128.
             * Dense overlapping city geometry exercises lower saturation;
             * reversed city winding exercises upper saturation fallback. */
            unsigned city_count=(unsigned[]){0,1,8,32,128,256,96,128}[trial%8];
            for(unsigned i=0;i<city_count;i++) {
                if(trial%8==7)reversed_city_box();
                else box(-2,2,-2,2,-4,-8,NULL);
            }
            unsigned actors=1+(trial/8)%2;
            for(unsigned actor=0;actor<actors;actor++) {
                if(mode)level_shadow_draw_actor_begin();
                for(unsigned j=0;j<10;j++) {
                    float near=-4,far=-8,x=(trial<80?0:(int)j-5)*.18f,y=(trial<80?0:(int)(j%3)-1)*.23f;
                    float size=2;
                    if(j==9){if(trial&1)far=-20;if(trial&2)near=.5f;if(trial&4)size=20;}
                    if(trial%5==0&&j<5){near=-7;far=-9;} /* both faces behind the receiver */
                    box(x-size,x+size,y-size,y+size,near,far,(void *)1);
                }
                if(mode)level_shadow_draw_actor_end();
            }
            assert(!work.overflow);
            if(mode)level_shadow_draw_world();else unbatched_world();
            if(!mode){memcpy(expected_colour,colour,sizeof colour);memcpy(expected_stencil,stencil,sizeof stencil);before_draws=work.draws;}
            else {
                if(memcmp(expected_colour,colour,sizeof colour)||memcmp(expected_stencil,stencil,sizeof stencil)){
                    fprintf(stderr,"batch world stencil mismatch trial=%u city=%u actors=%u\n",trial,city_count,actors);abort();}
                assert(work.draws<=before_draws);saved+=before_draws-work.draws;
            }
            /* Only alternate columns are opaque actor receivers. Player
             * packets must remain excluded when the city pass is replayed. */
            level_shadow_draw_receivers_begin();level_shadow_draw_receiver(1);
            if(active_city)for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++)if(x%2){stencil[y][x]=192;colour[y][x]=200;}
            if(mode)level_shadow_draw_receivers_end();else unbatched_receivers_end();
            if(!mode){memcpy(actor_colour,colour,sizeof colour);memcpy(actor_stencil,stencil,sizeof stencil);}
            else if(memcmp(actor_colour,colour,sizeof colour)||memcmp(actor_stencil,stencil,sizeof stencil)){
                fprintf(stderr,"batch actor receiver stencil mismatch trial=%u\n",trial);abort();}
        }
        cases++;
    }
    assert(saved);printf("Shadow batch checks passed: cases=%u exact 8-bit stencil, saved draws=%u\n",cases,saved);
}
