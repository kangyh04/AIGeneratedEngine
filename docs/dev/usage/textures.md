# 텍스처와 밉맵 (사용법)

빌드가 PNG를 밉맵이 든 텍스처 파일(`.texture`)로 바꾼다. 멀리 있는 표면이 반짝이거나 점으로 깨지지 않고, 블록 압축으로 GPU 메모리를 적게 쓴다. 메시 텍스처는 모두 이 파일을 쓰고, 스프라이트 시트와 파티클 효과는 PNG와 `.texture` 중에서 고른다.

엔진 내부 구조는 [internals/textures.md](../internals/textures.md)에 있다.

## 쓰는 법

### 어느 쪽을 쓰나

| 그리는 것 | 쓰는 파일 | 이유 |
|---|---|---|
| 메시 재질 | `.texture`(자동) | `MeshSource` 변환이 만든다. 적을 것이 없다 |
| 선형 필터 월드 스프라이트, 파티클 | `.texture` | 멀어지면 작아지므로 밉이 필요하다 |
| 도트 그림(`point` 필터) | PNG | 픽셀을 섞지 않는 그림이라 밉을 만들지 않는다. 변환이 `point` 시트를 거부한다 |
| 화면 스프라이트·버튼 | PNG | 제 크기로 그린다. 많이 줄여 그리면 `.texture`도 된다 |
| 실행 중 텍스처(`AddTexture`) | 없음 | 파일이 아니다. 밉 없이 그린다 |

### 메시

glTF의 PNG는 쓰임마다 텍스처 파일 하나가 된다(`Meshes/Pedestal.color.texture`처럼 쓰임이 이름에 붙는다). 같은 이미지를 색과 데이터로 함께 쓰면 파일이 둘이다.

반복 방식은 glTF 샘플러의 `wrapS`·`wrapT`를 따른다. 샘플러가 없으면 반복이다. 그래서 UV가 0~1 밖이어도 되고, 작은 타일 이미지로 넓은 바닥을 채울 수 있다. 데모의 예는 `Assets\Meshes\TileFloor.gltf`다.

| glTF 값 | 0~1 밖에서 |
|---|---|
| 10497 `REPEAT` | 이미지를 반복한다 |
| 33071 `CLAMP_TO_EDGE` | 가장자리 픽셀을 늘인다 |
| 33648 `MIRRORED_REPEAT` | 한 번씩 뒤집어 반복한다 |

### 스프라이트 시트와 파티클

게임 프로젝트에 PNG마다 `TextureSource` 항목을 적는다. 프로젝트는 `..\Textures\TextureConversion.props`를 가져와야 한다.

```xml
<!-- 스프라이트 시트 -->
<TextureSource Include="Assets\Sprites\Bubbles.png">
  <Sheet>Assets\Sprites\Bubbles.json</Sheet>
</TextureSource>
<!-- 여러 칸짜리 파티클 시트: <열>x<행>, 효과 JSON의 sheet와 같은 값 -->
<TextureSource Include="Assets\Particles\Flame.png">
  <Grid>4x2</Grid>
</TextureSource>
<!-- 이미지 하나가 그림 하나 -->
<TextureSource Include="Assets\Particles\Smoke.png" />
```

그리고 JSON이 `.png` 대신 `.texture`를 가리키게 한다.

```json
"image": "Sprites/Bubbles.texture"
```

- **출력:** `$(OutDir)Assets\`의 같은 상대 경로에 확장자만 `.texture`인 파일이 생긴다. git에는 PNG만 올린다.
- **프레임:** 프레임(칸)마다 따로 밉을 만든다. 그래서 프레임이 맞닿아 있어도 이웃 프레임의 색이 번지지 않는다.
- **시트 JSON의 좌표:** PNG의 픽셀 그대로 쓴다. `.texture`로 바꿔도 고치지 않는다.
- **증분 빌드:** PNG나 그 시트 JSON이 바뀌면 그 항목만, vcxproj가 바뀌면 모두 다시 변환한다.
- **빌드 오류:** 다음은 PNG 파일을 가리키는 오류로 빌드가 실패한다.
  - `Grid`와 `Sheet`를 둘 다 적음
  - 격자로 이미지가 나누어떨어지지 않음
  - 시트가 없거나, `.png`나 다른 이미지를 가리키거나, `point` 필터이거나, 프레임이 이미지 밖으로 나감
  - 프레임이 `RHI::c_maxTextureSlices`개를 넘음

## 압축

블록 압축은 가로·세로가 모두 4의 배수일 때만 한다. 아니면 압축하지 않고 밉만 만든다. 그리는 데는 문제가 없지만 GPU 메모리를 압축한 것의 4배 쓴다.

| 이미지 | 4의 배수로 맞추는 것 |
|---|---|
| 메시 텍스처 | 직접 맞춘다 |
| 스프라이트 시트 | 변환이 맞춘다(가장 큰 프레임 크기를 올림하고, 남는 자리는 프레임 가장자리 픽셀로 채운다) |
| 격자 칸, 그림 하나 | 직접 맞춘다. 칸 크기가 기준이다 |

압축은 손실이 있다. 픽셀이 정확히 같아야 하는 그림은 PNG로 둔다.

## 한도와 함정

- **얇은 컷아웃:** 불투명 월드 스프라이트에서 몇 픽셀 굵기의 부분(풀잎 끝, 줄)은 멀어지면 사라진다. 밉이 알파를 평균 내어 `alphaCutoff` 아래로 떨어지기 때문이다. 얇은 모양이 중요하면 그 시트를 PNG로 둔다(남지만 점으로 깨진다).
- **시트·격자 불일치:** 실행 때도 검사한다. 시트 JSON의 프레임 수나 크기가 텍스처 파일과 다르거나, 효과의 `columns` × `rows`가 텍스처의 프레임 수와 다르면, 올릴 때 두 파일 이름을 담은 `std::runtime_error`다. 파티클은 개수만 검사하므로 `4x2`와 `2x4`를 바꿔 적은 것은 드러나지 않는다.
- **크기가 다른 프레임:** 시트의 모든 프레임이 가장 큰 프레임만큼의 자리를 쓴다. 크기가 크게 다른 프레임은 시트를 나눈다.
- **노멀 맵:** 변환이 길이를 1로 맞춘 뒤 x·y(빨강·초록)만 쓰고, z는 셰이더가 계산한다. 표면 안쪽을 보는 노멀(z가 음수)은 z를 0으로 자른다.
- **메시 텍스처의 알파:** 쓰지 않는다. 변환이 255로 채운다.
- **무시하는 glTF 값:** `magFilter`·`minFilter`. 메시 텍스처는 모두 비등방 필터로 읽는다.
- **남는 파일:** 항목을 지우거나 이름을 바꾸면 전에 만든 파일이 출력 폴더에 남는다. 아무도 읽지 않으며, 출력 폴더를 지우고 다시 빌드하면 없어진다.

## 프레임 시점

경로마다 한 번, Level이 처음 그려지는 프레임에 꺼진 것까지 읽어 GPU에 올린다([meshes.md](meshes.md) "미리 올리기"). 밉은 실행 중에 만들지 않는다.

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Textures\TextureConversion.props`, `TextureConverter\` | 빌드 항목 `TextureSource`와 변환 도구 | `TextureTests` |
| `Textures\TextureFile.*`, `TextureBuilder.*` | 텍스처 파일, 밉·압축 | `TextureTests` |
| `Renderer\ImageTexture.*` | 시트·효과의 이미지 읽기(`.texture`와 PNG) | `RHID3D12Tests` |
| `MeshConverter\GltfConverter.*` | glTF 이미지·샘플러 | `MeshTests` |
