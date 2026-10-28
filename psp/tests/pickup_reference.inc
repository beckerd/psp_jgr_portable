/* Pre-optimization pickup loop: preserve ordering, visibility, and rendering. */
static void can_draw_reference(const Can *cn, Chars *bank, Chars *health, const float eye[3],
                  const float planes[6][4],const ObjectView *objects)
{
    if (!cn->active || cn->taken || cn->scale <= 0.f) return;
    if(!object_pickup_visible(objects,cn->x,cn->y,cn->z))return;
    if(cn->kind>=2) {
        /* 0db6ec: health uses its full original mesh at every distance. */
        if(health->h){float xf[16];m_ident(xf);xf[3]=cn->x;xf[7]=cn->y;xf[11]=cn->z;
            chars_draw_one_xf(health,cn->kind-2,xf,0,cn->frame);}
        return;
    }
    float r = cn->kind ? 6.1f : 3.5f, cy = cn->y + (cn->kind ? 2.f : 1.1f);
    int vis = 1;
    for (int p = 0; p < 6 && vis; p++)
        if (planes[p][0] * cn->x + planes[p][1] * cy +
            planes[p][2] * cn->z + planes[p][3] < -r) vis = 0;
    if (!vis) return;
    float dx = cn->x - eye[0], dy = cn->y - eye[1], dz = cn->z - eye[2];
    int near = dx * dx + dy * dy + dz * dz <= 4900.f;
    int ci = cn->kind ? (near ? 3 : 2) : (near ? 1 : 0);
    float xf[16]; m_ident(xf); xf[0] = xf[5] = xf[10] = cn->scale;
    xf[3] = cn->x; xf[7] = cn->y; xf[11] = cn->z;
    chars_draw_one_xf(bank, ci, xf, 0, cn->frame);
}
static void cans_draw_reference(const Graffiti *g, Chars *bank, Chars *health, const float eye[3],const float planes[6][4],const ObjectView *objects)
{
    FPS_RENDER_DETAIL(detail,FPS_RENDER_PICKUPS);
    /* Keep authored order while sharing state/palette across can draws.
       Health-bank and airborne rest-pose draws close the scope as needed. */
    chars_actor_scope_begin(bank);
    for(int i=0;i<g->ncans;i++)can_draw_reference(&g->cans[i],bank,health,eye,planes,objects);
    for(const CanDrop *d=g->can_drops;d;d=d->next) {
        if(d->flight.state==3) {
            can_draw_reference(&d->can,bank,health,eye,planes,objects);
            continue;
        }
        int visible=1;const float *p=d->flight.pos;
        for(int j=0;j<6;j++)if(planes[j][0]*p[0]+planes[j][1]*p[1]+planes[j][2]*p[2]+planes[j][3]< -10.f)visible=0;
        if(!visible)continue;
        const float scale[3]={1,1,1};float matrix[16];
        player_scene_matrix(p,d->flight.angle,scale,matrix);
        /* 0df000: the near model, unanimated; 0df098 spins its XYZ root. */
        if(d->can.kind<2)chars_draw_one_rest(bank,d->can.kind?3:1,matrix);
        /* 0df000 uses slot 18 for BOTH health sizes while airborne. */
        else if(health->h)chars_draw_one_rest(health,1,matrix);
    }
    chars_actor_scope_end();
}
