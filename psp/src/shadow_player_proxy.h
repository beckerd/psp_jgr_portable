#ifndef JGR_SHADOW_PLAYER_PROXY_H
#define JGR_SHADOW_PLAYER_PROXY_H
/* The installed bank remains the authority for dimensions, skeleton bindings
   and character-specific details. Only the shadow caster is reduced. */
#define SHADOW_PROXY_PIECES 10u
#define SHADOW_PROXY_VERTICES 32u
#define SHADOW_PROXY_FACES 60u
#define SHADOW_PROXY_BRIDGE 255u
#define SHADOW_PROXY_MAX_BYTES (96u*1024u)
typedef struct {uint16_t vertex;unsigned char bone,pad;} ShadowProxyVertex;
typedef struct {uint16_t vertex,triangle;unsigned char nv,nt,pad[2];} ShadowProxyPiece;
typedef struct {
    unsigned bytes,vertices,triangles;
    unsigned char count[SHADOW_PLAYER_MODELS];
    ShadowProxyPiece pieces[SHADOW_PLAYER_MODELS][SHADOW_PROXY_PIECES];
    ShadowProxyVertex *vertex;
    unsigned char (*triangle)[3],*normal_bone;
    float (*normal)[3];
} ShadowPlayerProxy;
#endif
