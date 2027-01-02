// miniaudio's documented way to enable Ogg Vorbis: declarations first, implementation last.
#define STB_VORBIS_HEADER_ONLY
#include "../stb/stb_vorbis.c"

#include "miniaudio.c"

#undef STB_VORBIS_HEADER_ONLY
#include "../stb/stb_vorbis.c"
