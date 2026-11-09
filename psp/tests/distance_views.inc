/* Camera metadata from the paired PSP captures, 2026-10-24. */
typedef struct {const char *name;int sector;float eye[3],forward[3],clip[16];} SavedView;
/* Same authored level/cameras, rebound after removing converter subdivision. */
static const unsigned saved_stage_key=0x01bf7fda;
static const SavedView saved_views[]={
    {"jgr_replay_001.txt",24,{961.552917f,20.f,1637.02991f},{0.546976566f,-0.0926234275f,-0.832008123f},{0.822890222f,0.f,0.540982306f,-1676.85681f,0.0884252563f,1.73039317f,-0.13450399f,100.553627f,0.547122538f,-0.0926481336f,-0.832230151f,822.149231f,0.546976686f,-0.092623435f,-0.832008302f,837.927917f}},
    {"jgr_replay_002.txt",24,{1115.36536f,20.0526619f,1430.50696f},{0.715544224f,-0.092623353f,-0.692399681f},{0.684811711f,0.f,0.707702637f,-1776.18884f,0.115676112f,1.73039317f,-0.111934528f,-3.59699273f,0.715735137f,-0.0926480591f,-0.692584455f,178.296371f,0.715544343f,-0.0926233605f,-0.6923998f,194.246704f}},
};
