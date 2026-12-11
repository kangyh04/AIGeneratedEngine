# Fonts

`NotoSansKR-Regular.otf` is an unchanged copy of the OpenType font with CFF outlines "Noto Sans KR" Regular (weight 400, version
2.004, 4,644,748 bytes, MD5 `2955ce7570641c69210186b840ccd72b`) of Noto CJK at tag `Sans2.004`, commit
`523d033d6cb47f4a80c58a35753646f5c3608a78`, the commit that Google Fonts names as the source of its Noto Sans KR:

- Page: https://github.com/notofonts/noto-cjk
- File: https://raw.githubusercontent.com/notofonts/noto-cjk/523d033d6cb47f4a80c58a35753646f5c3608a78/Sans/SubsetOTF/KR/NotoSansKR-Regular.otf
- Copyright: © 2014-2021 Adobe (http://www.adobe.com/). Noto is a trademark of Google Inc.

It is the static Regular font rather than the variable font of Google Fonts
(https://github.com/google/fonts/tree/1179807583d55291a13604e30b6affd988d08bb4/ofl/notosanskr, `NotoSansKR[wght].ttf`), whose
default instance is Thin (weight 100) and which a font converter without variations would read as Thin.

The build converts it into the font file of the engine, `NotoSansKR-Regular.font` (Fonts\FontFile.h), for the glyphs of ASCII and
of the 2,350 Hangul syllables of KS X 1001 (FontConverter\FontConversion.h). The font file is a modified form of the font under the
SIL Open Font License: it holds signed distance fields of these glyphs, not their outlines.

## Legal

The font is licensed under the SIL Open Font License, Version 1.1. `OFL.txt` is an unchanged copy of the license file `LICENSE`
(4,301 bytes, MD5 `55719faa0112708e946b820b24b14097`) of the same commit:
https://raw.githubusercontent.com/notofonts/noto-cjk/523d033d6cb47f4a80c58a35753646f5c3608a78/LICENSE
