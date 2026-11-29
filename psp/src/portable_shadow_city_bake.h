#ifndef JGR_PORTABLE_SHADOW_CITY_BAKE_H
#define JGR_PORTABLE_SHADOW_CITY_BAKE_H
#include "portable_shadow_data.h"
#include "portable_shadow_city_reduce.h"
#include "shadow_city_fence.h"
#include "shadow_city_lod_disk.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Asset preparation only. The source bank remains available for wall
   sections, and supplies each compact index map's original coordinates. */
static int city_write_tier(FILE *out, const uint16_t *indices, unsigned ni,
                           unsigned nv, int closed, uint32_t *offset)
{
    uint16_t map[SHADOW_CITY_MAX_VERTICES];
    uint8_t source_vertices[SHADOW_CITY_MAX_VERTICES];
    memset(map, 0xff, sizeof map);
    for (unsigned i = 0; i < ni; ++i) {
        if (indices[i] >= nv) return -1;
        map[indices[i]] = 0;
    }
    unsigned compact = 0;
    for (unsigned i = 0; i < nv; ++i) {
        if (map[i] == UINT16_MAX) continue;
        map[i] = compact;
        source_vertices[compact++] = (uint8_t)i;
    }
    long pos = ftell(out);
    if (pos < 0 || pos > SHADOW_ASSET_MAX_BYTES || !compact) return -1;
    *offset = (uint32_t)pos;
    uint32_t header[3] = { ni, compact, closed ? SHADOW_CITY_MESH_CLOSED : 0 };
    if (fwrite(header, sizeof header, 1, out) != 1) return -1;
    for (unsigned i = 0; i < ni; ++i) {
        if (fwrite(&map[indices[i]], sizeof *map, 1, out) != 1) return -1;
    }
    unsigned pad = (0u - (ni * 2 + compact)) & 3u;
    const uint32_t zero = 0;
    return fwrite(source_vertices, 1, compact, out) != compact ||
           fwrite(&zero, 1, pad, out) != pad ? -1 : 0;
}

static int city_bake_model(FILE *out, const float (*vertices)[3], const float (*original_vertices)[3],
                           const uint16_t *indices,
                           const ShadowCityModel *m, unsigned stage, unsigned model,
                           ShadowCityLodModel *directory)
{
    ShadowCityReduction reduced = {0};
    if (jgr_shadow_city_reduce(vertices, original_vertices, m->nv, indices, m->ni,
                               stage, model, &reduced)) return -1;
    uint32_t offsets[3];
    int result = -1;
    for (unsigned tier = 0; tier < 3; ++tier) {
        const uint16_t *ix = reduced.levels[tier].indices;
        unsigned ni = reduced.levels[tier].ni;
        if (!ix || !ni || ni > m->ni || ni % 3) goto done;
        unsigned previous = 0;
        while (previous < tier &&
               (reduced.levels[previous].ni != ni ||
                memcmp(reduced.levels[previous].indices, ix, ni * sizeof *ix))) ++previous;
        if (previous < tier)
            offsets[tier] = offsets[previous];
        else if (city_write_tier(out, ix, ni, m->nv, reduced.closed, &offsets[tier]))
            goto done;
    }
    directory->near_mesh = offsets[0];
    directory->middle_mesh = offsets[1];
    directory->distant_mesh = offsets[2];
    result = 0;
done:
    jgr_shadow_city_reduction_free(&reduced);
    return result;
}

static int jgr_shadow_city_bake(const void *source, unsigned size, FILE *out)
{
    const unsigned char *data = source;
    const ShadowCityHeader *h = source;
    if (!out || !data || size < sizeof *h || size > SHADOW_ASSET_MAX_BYTES ||
        memcmp(h->magic, "JSH1", 4) || h->size != size ||
        (h->stage != 1 && h->stage != 2 && h->stage != 5) ||
        !h->models || h->models > SHADOW_CITY_MAX_MODELS ||
        h->placements > SHADOW_CITY_MAX_PLACEMENTS || h->off_models != sizeof *h ||
        h->off_placements != h->off_models + h->models * sizeof(ShadowCityModel)) return -1;
    unsigned end = h->off_placements + h->placements * sizeof(ShadowCityPlacement);
    if (end > size) return -1;
    const ShadowCityModel *models = (const void *)(data + h->off_models);
    ShadowCityLodHeader header = {{'C','S','L','1'}, h->stage, h->models, 0,
                                  shadow_city_source_hash(data, size)};
    ShadowCityLodModel directory[SHADOW_CITY_MAX_MODELS] = {0};
    if (fwrite(&header, sizeof header, 1, out) != 1 ||
        fwrite(directory, sizeof *directory, h->models, out) != h->models) return -1;
    for (unsigned i = 0; i < h->models; ++i) {
        const ShadowCityModel *m = &models[i];
        if (!m->nv || m->nv > SHADOW_CITY_MAX_VERTICES || !m->ni || m->ni > 24576 ||
            m->ni % 3 || m->vertices != end || m->indices != end + m->nv * 12 ||
            m->indices > size || m->ni * 2 > size - m->indices) return -1;
        end = (m->indices + m->ni * 2 + 3) & ~3u;
        if (end > size) return -1;
        const float (*vertices)[3] = (const void *)(data + m->vertices);
        const float (*original_vertices)[3] = vertices;
        const uint16_t *indices = (const void *)(data + m->indices);
        for (unsigned j = 0; j < m->ni; ++j) if (indices[j] >= m->nv) return -1;
        for (unsigned j = 0; j < m->nv; ++j) for (unsigned k = 0; k < 3; ++k)
            if (!isfinite(vertices[j][k])) return -1;
        float adjusted[SHADOW_CITY_MAX_VERTICES][3];
        if (h->stage == 2 && size == 78432 && header.source_hash == 0x43809260u &&
            ((i == 41 && m->nv == 213 && m->ni == 1266) ||
             (i == 42 && m->nv == 188 && m->ni == 1116))) {
            float radius = m->radius;
            memcpy(adjusted, vertices, m->nv * sizeof *vertices);
            shadow_city_extend_fence(adjusted, indices, m->nv, m->ni, m->center, &radius, i == 42);
            vertices = adjusted;
        }
        if (city_bake_model(out, vertices, original_vertices, indices, m, h->stage, i, &directory[i])) return -1;
    }
    long length = ftell(out);
    if (end != size || length < 0 || length > SHADOW_ASSET_MAX_BYTES) return -1;
    header.size = (uint32_t)length;
    return fseek(out, 0, SEEK_SET) || fwrite(&header, sizeof header, 1, out) != 1 ||
           fwrite(directory, sizeof *directory, h->models, out) != h->models ||
           fseek(out, 0, SEEK_END) ? -1 : 0;
}

#ifdef JGR_SHADOW_CITY_BAKE_CLI
int main(int argc, char **argv)
{
    if (argc != 3) return 1;
    FILE *source = fopen(argv[1], "rb");
    if (!source) return 1;
    int result = 1;
    if (fseek(source, 0, SEEK_END)) goto done;
    long bytes = ftell(source);
    if (bytes < 0 || bytes > SHADOW_ASSET_MAX_BYTES || fseek(source, 0, SEEK_SET)) goto done;
    unsigned char *data = malloc((size_t)bytes);
    if (data && fread(data, 1, bytes, source) == (size_t)bytes) {
        FILE *output = fopen(argv[2], "wb");
        if (output) {
            int baked = jgr_shadow_city_bake(data, (unsigned)bytes, output);
            result = fclose(output) || baked;
        }
    }
    free(data);
done:
    fclose(source);
    return result;
}
#endif
#endif
