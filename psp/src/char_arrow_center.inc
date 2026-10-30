/* Exact camera-space translation memoization for static world billboards.
   Animation and scale are deliberately excluded: both remain live. Every
   call compares all twelve view inputs and all three position inputs by
   value. No pointer lifetime, rounded camera key or visibility is cached. */
typedef struct {float position[3],center[3];unsigned epoch;} ArrowCenter;
static ArrowCenter arrow_centers[32];
static float arrow_center_view[12];
static unsigned arrow_center_epoch,arrow_center_work[6];
static int arrow_center_enabled=JGR_ARROW_CENTER;
void chars_arrow_center_mode(int enabled){arrow_center_enabled=!!enabled;}
void chars_arrow_center_totals(unsigned out[6]){memcpy(out,arrow_center_work,sizeof arrow_center_work);}
int chars_arrow_world_billboard(const float descriptor[6],const float view[16],float root[16])
{
    if(!arrow_center_enabled)return 0;
    arrow_center_work[0]++;
    if(!descriptor || !view || !root)goto fallback;
    if(!arrow_center_epoch || memcmp(arrow_center_view,view,sizeof arrow_center_view)) {
        for(unsigned i=0;i<12;i++)if(!isfinite(view[i]))goto fallback;
        memcpy(arrow_center_view,view,sizeof arrow_center_view);
        if(!++arrow_center_epoch){memset(arrow_centers,0,sizeof arrow_centers);arrow_center_epoch=1;}
        arrow_center_work[3]++;
    }
    unsigned bits[3];memcpy(bits,descriptor,sizeof bits);
    unsigned slot=((bits[0]*2654435761u)^(bits[1]*2246822519u)^(bits[2]*3266489917u))>>27;
    ArrowCenter *entry=arrow_centers+slot;unsigned probe;
    for(probe=0;probe<4;probe++) {
        entry=arrow_centers+((slot+probe)&31u);
        if(entry->epoch!=arrow_center_epoch)break;
        if(!memcmp(entry->position,descriptor,sizeof entry->position)) {
            arrow_center_work[1]++;goto ready;
        }
    }
    for(unsigned a=0;a<3;a++)if(!isfinite(descriptor[a]))goto fallback;
    float center[3];
    for(unsigned r=0;r<3;r++) {
        /* Keep the reference's double operations and order on a miss.
           Reuse only the final float, after its original rounding. */
        double sum=(double)view[r*4]*descriptor[0];sum+=(double)view[r*4+1]*descriptor[1];
        sum+=(double)view[r*4+2]*descriptor[2];sum+=view[r*4+3];center[r]=(float)sum;
        if(!isfinite(center[r]))goto fallback;
    }
    if(probe==4){entry=arrow_centers+slot;arrow_center_work[5]++;}
    memcpy(entry->position,descriptor,sizeof entry->position);memcpy(entry->center,center,sizeof center);
    entry->epoch=arrow_center_epoch;arrow_center_work[2]++;
ready:
    memset(root,0,64);root[15]=1.f;
    for(unsigned a=0;a<3;a++){root[a*4+3]=entry->center[a];root[a*5]=descriptor[3+a];}
    return 1;
fallback:
    arrow_center_work[4]++;return 0;
}
