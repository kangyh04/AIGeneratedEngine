# 텍스처와 밉맵 (엔진 내부)

쓰는 법은 [usage/textures.md](../usage/textures.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 배치 | `RHI\TextureLayout.h` | 형식의 블록 크기, 밉 크기·바이트 수. 파일·디바이스·변환 도구가 함께 쓴다 |
| 파일 | `Textures\TextureFile.*` | 텍스처 파일(`CETX`) 읽기·쓰기, 한도 |
| 밉·압축 | `Textures\TextureBuilder.*` | 이미지에서 밉을 만들고 압축한다. 변환 도구와 시험만 링크한다 |
| 변환 도구 | `TextureConverter\` | PNG와 격자·시트에서 프레임마다 슬라이스를 잘라 텍스처 파일을 쓴다 |
| 빌드 규칙 | `Textures\TextureConversion.props` | `TextureSource` 항목마다 변환 도구 실행, 증분 입력·출력, tlog |
| 메시 쪽 변환 | `MeshConverter\GltfConverter.*` | glTF 이미지를 쓰임(색·데이터·노멀)마다 텍스처로, 샘플러를 `TextureWraps`로 |
| 읽기 | `Renderer\ImageTexture.*`, `Renderer\MeshPass.*` | 파일을 읽어 `CreateTextureArray`로 올린다 |

BC7 인코더 `ThirdParty\bc7enc`는 변환 도구와 시험만 링크한다. 앱은 압축하지도 풀지도 않는다.

## 변환

```
PNG ─ 디코드 ─ 프레임 자르기 ─ 밉(선형 공간 평균) ─ 압축(BC7·BC5) ─ .texture
```

- **쓰임(`TextureUse`):** 평균 내는 공간과 저장 형식을 정한다.

| 쓰임 | 평균 | 4의 배수일 때 | 아닐 때 |
|---|---|---|---|
| `Color`(기본색·방출·스프라이트·파티클) | sRGB를 선형으로 풀어서 | `BC7Srgb` | `R8G8B8A8Srgb` |
| `Data`(메탈릭-거칠기·오클루전) | 그대로 | `BC7Unorm` | `R8G8B8A8Unorm` |
| `Normal` | 벡터로 더한 뒤 길이 1로 | `BC5Unorm` | `R8G8B8A8Unorm` |

- **밉:** 1×1까지 모두 만든다. 다음 밉의 텍셀 하나는 앞 밉에서 덮는 넓이만큼의 가중 평균이다. 홀수 크기에서도 그림이 밀리지 않는다.
- **알파:** 스프라이트·파티클은 알파를 미리 곱한 뒤 평균 낸다. 그래서 투명한 픽셀의 색이 섞이지 않는다.
- **노멀:** BC5는 두 채널이라 z를 저장하지 않고, 셰이더가 x·y에서 구한다(`MeshPixelShader.hlsl`). 압축하지 않은 노멀도 같은 길로 읽는다.
- **프레임마다 슬라이스:** 시트 한 장으로 밉을 만들면 프레임 경계를 넘어 색이 섞인다. 그래서 프레임마다 텍스처 배열의 슬라이스 하나를 쓴다.
  - 시트: 슬라이스 크기는 `SpriteSheet::GetSliceSize`(가장 큰 프레임을 4의 배수로 올림)다. 프레임은 왼쪽 위에 놓고, 남는 자리는 오른쪽·아래 가장자리 픽셀을 반복한다. 슬라이스 번호는 JSON의 프레임 순서(`SpriteFrame::index`)다.
  - 격자: 슬라이스 크기는 칸 크기 그대로다. 효과 JSON에 픽셀 크기가 없어, 올림하면 칸이 슬라이스의 어디까지인지 실행 때 알 수 없다.
- **쓰기:** 임시 파일에 쓴 뒤 이름을 바꾼다. 실패하면 전 파일이 그대로다.

## 텍스처 파일

리틀 엔디언 이진이다. 형식의 정본은 `Textures\TextureFile.cpp` 머리 주석이다.

읽기는 신뢰하지 않는 입력으로 다룬다. 머리(형식·크기·슬라이스·밉 수)가 `CreateTextureArray`의 한도 안인지, 텍셀이 `c_maxTexelBytes` 이하인지, 파일 길이와 맞는지를 **메모리를 잡기 전에** 본다. 압축된 블록은 어떤 비트든 유효한 텍셀이라 내용은 검사하지 않는다.

## 그리기

- **배열로 통일:** 메시·스프라이트·UI 이미지·파티클 셰이더는 `Texture2DArray`로 읽는다. PNG와 실행 중 텍스처는 슬라이스 하나, 밉 하나짜리 배열이다. 셰이더를 둘로 나누지 않는다.
- **프레임 고르기:**
  - 스프라이트·버튼: `ImageTexture::frameInSlice`면 UV는 슬라이스의 왼쪽 위부터 프레임 크기까지이고, 아니면 시트 안의 사각형이다. `LoadedSheet::GetUvRect`·`GetSlice`가 정한다.
  - 파티클: 메시 셰이더가 `GetDimensions`로 슬라이스 수를 읽어, 둘 이상이면 칸 번호를 슬라이스로 쓴다.
- **검사:** 셰이더가 범위 밖 슬라이스를 읽으면 오류 없이 마지막 슬라이스로 잘린다. 그래서 시트는 슬라이스 수와 크기를, 효과는 슬라이스 수를 CPU에서 검사한다. 색이 아닌 텍스처 파일도 거부한다.
- **샘플러:**

| 그리는 것 | 샘플러 |
|---|---|
| 메시 재질 | 재질마다 `AnisotropicSampler(wrapU, wrapV)` |
| 선형 필터 월드 스프라이트 | `AnisotropicSampler(Clamp, Clamp)` |
| 화면 스프라이트, 버튼, 파티클 | `c_linearClampSampler`(화면과 나란하거나 카메라를 본다) |
| `point` 시트 | `c_pointClampSampler` |

- **상수 한도:** 화면 스프라이트의 `SpriteDrawConstants`는 드로우별 상수 한도(`c_maxDrawConstantsSize`)를 꽉 채운다. 값을 더하려면 월드 스프라이트처럼 프레임 버퍼(`WorldSprite.hlsli`)로 옮겨야 한다.

## 백엔드

- 쓰는 RHI 기능: `CreateTextureArray`, BC 형식, 비등방 샘플러 세트. 양쪽 API 대응과 근거는 [rhi-mapping.md](../rhi-mapping.md).
- BC5는 GPU마다 값이 조금 다를 수 있고(Direct3D가 오차를 허용한다), BC7은 비트까지 같다. 그래서 BC5 시험은 오차 한도로 비교한다.

## 시험

- `TextureTests`(GPU 없음): 파일 왕복·손상·한도, 밉 크기·값(선형 평균, 미리 곱한 알파, 노멀), 압축 오차, 격자·시트 변환과 오류.
- `RHID3D12Tests`(GPU): 배열·밉·BC 내용, 반복 방식, 비등방, 메시 텍스처, 시트·파티클이 같은 프레임을 고르는지, 프레임 사이 번짐, 불일치 오류.
- `MeshTests`: glTF 샘플러·쓰임별 텍스처, UV 범위.
- 움직일 때 멀리서 반짝이지 않는지는 자동 시험이 없다. 데모의 타일 바닥(`TileFloor`)을 걸어가며 본다.
