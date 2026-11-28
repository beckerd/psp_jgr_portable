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
/* Optional Grind Square JRS1 trailer: JGD1, near/far building node counts,
 * camera-forward limit, then the two runs of world-space float3 centers.
 * The runs start at object zero and the city's near/far split, respectively. */
static inline int jrs_building_depth_layout(unsigned near_count,unsigned far_count,
    unsigned near_objects,unsigned objects,unsigned bytes)
{
    return near_objects<=objects && near_count && near_count<=near_objects &&
        far_count && far_count<=objects-near_objects && bytes>=16 &&
        (bytes-16)%12==0 && (bytes-16)/12==near_count+far_count;
}
#endif
