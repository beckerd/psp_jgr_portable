/* Synthetic geometry/keys only; no original game payload. */
#define STREET_PROP_MAX_COUNT 2u
#define STREET_PROP_MAX_SHAPES 1u
static const StreetPropAnimation street_prop_animations[1]={{0}};
static const StreetPropSignKey street_prop_sign_keys[58]={[1]={1,8192,-4096},[2]={.5f,-4096,2048}};
static const StreetPropBox street_prop_boxes[1]={
    {.attribute=25,.sphere={0,0,0,1},.scale={1,1,1},.parent=-1,.kind=2}};
static const StreetPropPlacement street_prop_places[2]={
    {.address=1,.type=23,.sector=0,.boxes=1,.reaction=STREET_REACTION_CONTACT_WOBBLE,.sound=-7,.position={10,0,0},.angles={0,16384,0},.scale={1,1,1}},
    {.address=2,.type=24,.sector=1,.boxes=1,.reaction=STREET_REACTION_CONTACT_WOBBLE,.sound=-7,.position={50,0,0},.scale={1,1,1}}};
static const StreetPropStage street_prop_stages[1]={{1,2,2,1,street_prop_places,street_prop_boxes}};
