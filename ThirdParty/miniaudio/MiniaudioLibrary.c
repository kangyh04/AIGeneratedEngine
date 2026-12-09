// The one translation unit of the miniaudio library: miniaudio with its WAV decoder and Ogg Vorbis through stb_vorbis, without
// the FLAC and MP3 decoders and without encoding (build options in section 2.7 of the miniaudio documentation).
// miniaudio decodes Vorbis when the header part of stb_vorbis comes before its implementation, which tests
// STB_VORBIS_INCLUDE_STB_VORBIS_H; stb_vorbis compiles its own implementation where STB_VORBIS_HEADER_ONLY is not defined.
#define MA_NO_FLAC
#define MA_NO_MP3
#define MA_NO_ENCODING

#define STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
#include "miniaudio.c"
#undef STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
