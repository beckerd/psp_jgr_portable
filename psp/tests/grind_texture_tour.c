/* Follow the same public submit/present/advance sequence as gameplay. */
#define JGR_GRIND_TOUR 1
#define JGR_GRIND_TEXTURE_TOUR 1
#include <assert.h>
#include "grind_tour.c"

static unsigned selected;
void grind_tour_set_filter(unsigned mode){selected=mode;}
const char *crash_build_id(void){return "texture-tour-test";}

int main(void)
{
    unsigned frame=0;
    const float origin[]={1,2,3};
    const unsigned broad[]={0,GRIND_TOUR_FLAT_BUILDINGS,GRIND_TOUR_FLAT_FAR_BUILDINGS,
        GRIND_TOUR_FLAT_FAR_OPAQUE,GRIND_TOUR_FLAT_FAR_ALPHA,0,GRIND_TOUR_FLAT_FAR_ALPHA,
        GRIND_TOUR_FLAT_FAR_OPAQUE,GRIND_TOUR_FLAT_FAR_BUILDINGS,GRIND_TOUR_FLAT_BUILDINGS,0};
    assert(!mkdir("data",0777) && !mkdir("data/log",0777));
    grind_tour_start(origin,10);
    for(unsigned stop=0;stop<27;stop++){
        const GrindTourView *view=grind_tour_view();assert(view);
        if(stop==0 || stop==24)assert(!strcmp(view->name,"roof-008"));
        if(stop==25)assert(!strcmp(view->name,"roof-east"));
        if(stop==26)assert(!strcmp(view->name,"street-006"));
        unsigned seen[8]={0};
        for(unsigned block=0;block<(stop<24 ? 11u:19u);block++){
            for(unsigned n=0;n<32;n++){
                grind_tour_submit(++frame);
                if(stop<24)assert(selected==broad[block]);
                else if(block%9==0)assert(selected==GRIND_TOUR_NORMAL);
                else if(block<=8){
                    assert(selected>=GRIND_TOUR_FLAT_FAR_TEXTURE_BASE);
                    if(!n){for(unsigned i=0;i<block-1;i++)assert(seen[i]!=selected);}
                    seen[block-1]=selected;
                }else assert(selected==seen[17-block]);
                GrindTourSample sample={.frame=frame,.elapsed=33367,.refreshes=2,.city_tri=801,.far_tri=504};
                grind_tour_sample(&sample);grind_tour_advance();
            }
        }
    }
    assert(!grind_tour_view() && grind_tour_needs_save());
    grind_tour_save(origin,10,1);
    FILE *out=fopen("data/log/grindtex_001.txt","r");assert(out);
    char line[800];unsigned views_seen=0,blocks_seen=0;
    assert(fgets(line,sizeof line,out) && strstr(line,"JGR_GRIND_TEXTURE_ROUTE version=1"));
    while(fgets(line,sizeof line,out)){
        if(!strncmp(line,"VIEW ",5))views_seen++;
        if(!strncmp(line,"BLOCK ",6)){
            blocks_seen++;
            assert(strstr(line,"samples=24 ") && strstr(line," city_tri=801.00 far_tri=504.00"));
        }
        if(!strncmp(line,"END ",4))assert(strstr(line,"status=complete blocks=321 samples=7704"));
    }
    assert(views_seen==27 && blocks_seen==321 && !fclose(out));
}
