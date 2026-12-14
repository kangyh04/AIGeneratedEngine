# bc7enc

[bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo)의 BC7 인코더와 디코더다. 라이선스는 MIT 또는 퍼블릭 도메인 중에서 고른다([LICENSE](LICENSE)).

- 받은 곳: https://github.com/richgel999/bc7enc_rdo master (커밋 `b9438627eef73a1157e84201b6fa6eb2ffd6d9f0`)
- 복사한 파일은 `bc7enc.h`·`bc7enc.cpp`(인코더), `bc7decomp.h`·`bc7decomp.cpp`(디코더), `LICENSE`이고 고치지 않았다.
- `LICENSE`에는 `bc7e.ispc`(Apache 2.0)와 LodePNG의 문구도 있지만 그 파일들은 복사하지 않았다.
- 인코더는 텍스처를 만들 때(`CustomEngine\Textures\TextureBuilder.cpp`), 디코더는 시험에서만 쓴다.
- `bc7enc.vcxproj`는 이 엔진의 정적 라이브러리 프로젝트이고 원본에 없다. 링크하는 것은 변환 도구(`CustomEngine\MeshConverter`, `CustomEngine\TextureConverter`)와 시험뿐이고, 엔진과 게임은 링크하지 않는다.
