/* Absolute normal offsets from the authored CWT mesh, applied once at load.
   Reviewed against actual overlapping polygons, both city LODs and all
   paint layers. Nearby bicycles, railings, pipes and roof curbs remain
   occluders. See decompile/tools/graffiti_backing_review.json. */
typedef struct {unsigned char bank,chain,index,kind;unsigned short vertices;float offset;} WallBackingOffset;
static const WallBackingOffset wall_backing_offsets[]={
    {1,1,0,2,42,.5f},   /* retaining wall edge */
    {1,1,2,2,42,.5f},   /* road surface */
    {1,3,7,1,24,.25f},  /* concrete panel */
    {1,3,8,1,24,.5f},   /* concrete panel */
    {2,0,5,1,24,.5f},   /* distant apartment facade */
    {2,0,15,2,42,.75f}, /* flush wall placards */
    {2,0,21,1,24,.5f},  /* distant tiled roof */
    {2,1,1,1,24,.5f},   /* factory wall seam */
    {2,2,0,1,24,1.25f}, /* nonplanar factory panel */
    {2,2,18,2,42,.5f},  /* upper factory walkway; only .14 units of authored wall clearance */
    {2,3,1,1,24,.5f},   /* distant corrugated panel */
    {2,3,3,1,24,.5f},   /* flush wall placard */
    {3,1,0,1,24,2.f},   /* shop-front panel */
    {3,1,3,1,24,.5f},   /* distant shop front */
    {3,1,13,1,24,1.25f},/* overlapping flat advertisement */
    {3,1,19,2,42,.5f},  /* distant facade */
    {3,1,23,2,42,.75f}, /* facade and frame */
    {3,1,25,2,42,1.25f},/* rooftop, including distant mesh */
    {3,1,26,2,42,1.25f},
    {3,1,27,2,42,1.25f},
    {3,1,28,2,42,1.f},
    {3,3,0,1,24,2.f},   /* supersedes .25 sign shift; distant facade */
    {3,4,1,1,24,.5f},   /* distant shop front */
    {5,0,21,1,24,.5f},  /* Gouji laboratory sign */
    {5,0,27,2,42,.5f},  /* window surround */
    {6,0,19,2,42,.75f}, /* shutter, including distant mesh */
};
