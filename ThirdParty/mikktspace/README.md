# MikkTSpace

[MikkTSpace](https://github.com/mmikk/MikkTSpace)의 소스다. 라이선스는 zlib 형식의 허용 문구이고, `mikktspace.h`·`mikktspace.c` 머리 주석에 있다. `LICENSE.txt`는 그 문구를 옮겨 적은 것이다.

- 받은 곳: https://github.com/mmikk/MikkTSpace master (커밋 `3e895b49d05ea07e4c2133156cfa94369e19e409`)
- 복사한 파일은 `mikktspace.h`·`mikktspace.c`이고 고치지 않았다.
- glTF 2.0은 TANGENT가 없고 노멀 텍스처가 있는 프리미티브의 탄젠트를 MikkTSpace로 계산하라고 정한다(§3.7.2.1).
- `mikktspace.vcxproj`는 이 엔진의 정적 라이브러리 프로젝트(C로 컴파일)이고 원본에 없다. 링크하는 것은 변환 도구(`CustomEngine\MeshConverter`)와 그 시험뿐이다.
