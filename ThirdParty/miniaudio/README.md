# miniaudio

[miniaudio](https://github.com/mackron/miniaudio) v0.11.26 with its Vorbis decoder stb_vorbis v1.22. miniaudio is public domain or
MIT No Attribution, at the choice of the user (`LICENSE`); stb_vorbis is public domain or MIT (the end of `extras\stb_vorbis.c`).

- Got from: `https://raw.githubusercontent.com/mackron/miniaudio/0.11.26/<path>` (tag `0.11.26`) for each path below.
- Copied files: `miniaudio.h`, `miniaudio.c`, `LICENSE` and `extras\stb_vorbis.c`, unchanged.
- `MiniaudioLibrary.c` is added by the engine and is not in the original. It is the one file that the library compiles: it turns off
  the FLAC and MP3 decoders and encoding, and puts the header part of stb_vorbis before the implementation of miniaudio, which
  turns on Vorbis decoding, and the implementation of stb_vorbis after it.
- `miniaudio.vcxproj` is the static library project of the engine and is not in the original. The engine (`CustomEngine\Audio`) and
  `AudioTests` link it.
