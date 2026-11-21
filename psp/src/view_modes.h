#ifndef JGR_VIEW_MODES_H
#define JGR_VIEW_MODES_H

/* Stable log keys and short labels that fit the PSP display. */
#define VIEW_TRIALS(X) \
    X(NORMAL, "normal", "Normal") \
    X(NO_SHADOWS, "no_shadows", "All shadows off") \
    X(NO_CITY_CASTERS, "no_city_casters", "City shadows off") \
    X(NO_SKATER_CASTERS, "no_skater_casters", "Skater shadows off") \
    X(NO_WORLD_SHADOW_PASS, "no_world_shadow_pass", "World shadow pass off") \
    X(NO_RECEIVER_PASS, "no_receiver_pass", "Actor receiver pass off") \
    X(NO_CITY, "no_city_draw", "City draw off") \
    X(NO_CITY_OPAQUE, "no_city_opaque", "Opaque city off") \
    X(NO_CITY_ALPHA, "no_city_alpha", "Alpha city off") \
    X(NO_BUILDINGS, "no_city_building_records", "Building records off") \
    X(NO_STREET_PROPS, "no_street_props", "City street props off") \
    X(NO_PLACED_PROPS, "no_placed_props", "Set props off") \
    X(NO_DOORS, "no_door_gate_draws", "Door and gate draws off") \
    X(NO_SPECIAL_SCENERY, "no_stage_specials", "Stage specials off") \
    X(NO_TRAFFIC, "no_traffic_draw", "Moving traffic off") \
    X(NO_PLAYER, "no_player_draw", "Player model off") \
    X(NO_RIVALS, "no_rival_skater_draw", "Rival skaters off") \
    X(NO_ENEMIES, "no_enemy_draw", "Enemies and cordons off") \
    X(NO_PEDS, "no_pedestrian_render", "Pedestrians off") \
    X(NO_SKY, "no_sky", "Sky off") \
    X(NO_PICKUPS, "no_pickup_draw", "Pickups off") \
    X(NO_EFFECTS, "no_skate_paint_effects", "Skate and paint FX off") \
    X(NO_TAGS, "no_graffiti_draw", "Graffiti off") \
    X(NO_ARROWS, "no_arrow_draw", "Graffiti arrows off") \
    X(NO_HUD, "no_gameplay_hud", "Gameplay HUD off") \
    X(NO_GAMEPLAY_UPDATE, "no_gameplay_update", "Gameplay update held") \
    X(NO_AUDIO_MIX, "no_audio_mix", "Audio mixer off") \
    X(HALF_VIEWPORT, "half_world_viewport", "Half-size world viewport") \
    X(GE_RECEIVERS, "ge_only_receiver_pass", "GE-only actor shadows") \
    X(EXACT_RECEIVERS, "every_frame_receiver_pass", "Every-frame actor shadows") \
    X(NO_TESTED_DRAWS, "no_tested_draws", "All tested draws off")

#define VIEW_ENUM(id, key, label) VIEW_##id,
enum { VIEW_TRIALS(VIEW_ENUM) VIEW_MODE_COUNT };
#undef VIEW_ENUM

typedef struct { const char *name, *label; } ViewModeInfo;
static inline const ViewModeInfo *view_mode_info(unsigned mode)
{
#define VIEW_INFO(id, key, label) {key,label},
    static const ViewModeInfo modes[] = { VIEW_TRIALS(VIEW_INFO) };
#undef VIEW_INFO
    return modes + (mode < VIEW_MODE_COUNT ? mode : VIEW_NORMAL);
}
#undef VIEW_TRIALS
static inline const char *view_mode_name(unsigned mode) { return view_mode_info(mode)->name; }
static inline const char *view_mode_label(unsigned mode) { return view_mode_info(mode)->label; }
static inline int view_mode_combined(unsigned mode) { return mode == VIEW_NO_TESTED_DRAWS; }
static inline int view_mode_control(unsigned mode)
{ return mode == VIEW_NO_GAMEPLAY_UPDATE || mode == VIEW_HALF_VIEWPORT || view_mode_combined(mode); }

/* The combined upper-bound trial uses every component gate. Camera, city
   visibility, simulation, frame presentation and the probe overlay continue. */
static inline int view_mode_hides(unsigned mode, unsigned component)
{
    return mode == component || (mode == VIEW_NO_TESTED_DRAWS && component > VIEW_NORMAL && component <= VIEW_NO_HUD);
}
#endif
