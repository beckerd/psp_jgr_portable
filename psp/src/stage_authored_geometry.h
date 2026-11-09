#ifndef JGR_STAGE_AUTHORED_GEOMETRY_H
#define JGR_STAGE_AUTHORED_GEOMETRY_H
/* JGS1's eight reserved bytes at 72 contain JGA1, stage, bank kind and two
   zero bytes. The marker participates in every existing geometry fingerprint.
   Marked banks retain authored faces and need no load-time reconstruction. */
#ifndef JGR_STAGE_AUTHORED_GEOMETRY
#define JGR_STAGE_AUTHORED_GEOMETRY 1
#endif
static inline int jgs_authored_geometry(const unsigned char *base,unsigned texture_offset)
{
    return base && texture_offset>=80 && base[72]=='J' && base[73]=='G' &&
        base[74]=='A' && base[75]=='1' && base[76]>=1 && base[76]<=6 && base[76]!=4 &&
        base[77]>=1 && base[77]<=4 && !base[78] && !base[79];
}
#endif
