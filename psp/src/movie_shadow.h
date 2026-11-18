#ifndef JGR_MOVIE_SHADOW_H
#define JGR_MOVIE_SHADOW_H
#include "movie.h"
#include "movie_source.h"
#include "charanim.h"
/* Source geometry and animation are immutable from publication until the
   last optional ME ticket retires, including across a movie/scene change. */
void movie_shadow_publish_source(const MovieSource *);
void movie_shadow_release(MovieSource *);
void movie_shadow_frame(const Movie *,const Chars *,const float view[16]);
#endif
