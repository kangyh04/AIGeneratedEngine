# stb_truetype

[stb](https://github.com/nothings/stb)의 `stb_truetype.h` v1.28이다. 라이선스는 public domain 또는 MIT 중 고르는 것이고(`LICENSE`, 원본 저장소의 `LICENSE` 그대로), 같은 문구가 `stb_truetype.h` 끝에도 있다.

- 받은 곳: `https://raw.githubusercontent.com/nothings/stb/6b5799bae8a1fe3792691ef4b72ae26434c3e799/<경로>`(커밋 `6b5799bae8a1fe3792691ef4b72ae26434c3e799`)의 `stb_truetype.h`(209,182바이트, MD5 `41bf464c17a740a1e046005b9e8fc74e`)와 `LICENSE`(2,588바이트, MD5 `5f65dffaa2066d175c958222f78bf089`).
- 두 파일 모두 고치지 않았다. 헤더 하나짜리 라이브러리라 이 폴더에 프로젝트가 없고, 쓰는 쪽의 소스 하나가 `STB_TRUETYPE_IMPLEMENTATION`을 정의하고 포함한다.
- 쓰는 것은 빌드 때 도는 글꼴 변환 도구(`CustomEngine\FontConverter`)와 그 시험(`UITests`)뿐이다. 엔진은 링크하지 않는다. 헤더 머리에 "NO SECURITY GUARANTEE -- DO NOT USE THIS ON UNTRUSTED FONT FILES"(파일 안의 오프셋 범위를 검사하지 않는다)라고 적혀 있어서, 변환 도구는 저장소에 있는 글꼴만 읽고, 엔진은 변환 결과(`.font`)를 신뢰하지 않는 입력으로 읽는다(`CustomEngine\Fonts\FontFile.h`).
