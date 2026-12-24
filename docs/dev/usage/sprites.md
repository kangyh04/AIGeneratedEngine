# 스프라이트 (사용법)

스프라이트 시트의 프레임(PNG의 사각형)을 그리는 2D 그림이다. 월드에 놓는 스프라이트(빌보드 포함, 컷아웃·반투명)와 창 픽셀 위에 그리는 화면 스프라이트가 있다. 프레임은 애니메이션 트랙 `sprite`로 바꿀 수 있다.

엔진 내부 구조는 [internals/sprites.md](../internals/sprites.md)에 있다.

## 쓰는 법

### 컴포넌트

둘 다 `Sprites::Sprite`를 상속한다(`Sprite`는 직접 만들 수 없다).

| 속성 | 컴포넌트 | 뜻 |
|---|---|---|
| `sheet` | 공통 | 시트 에셋 경로. 비면 그리지 않는다 |
| `frame` | 공통 | 시트의 프레임 이름 |
| `color` | 공통 | 그림에 곱하는 선형 색(알파는 미리 곱하지 않은 값) |
| `pixelsPerUnit` | `SpriteRenderer` | 월드 1 단위에 들어가는 프레임 픽셀 수 |
| `translucent` | `SpriteRenderer` | 켜면 반투명(미리 곱한 알파로 섞음), 끄면 컷아웃(`alphaCutoff` 아래 픽셀을 버림) |
| `alphaCutoff` | `SpriteRenderer` | 컷아웃 기준 알파 |
| `billboard` | `SpriteRenderer` | 카메라를 향한다 |
| `position` | `ScreenSprite` | 창 클라이언트 픽셀 좌표(왼쪽 위 원점)의 피벗 위치 |
| `scale` | `ScreenSprite` | 프레임 한 픽셀을 창 몇 픽셀로 그릴지 |
| `order` | `ScreenSprite` | 큰 것이 위. 같으면 게임오브젝트 순서 |

```cpp
Sprites::SpriteRenderer* sprite = gameObject.AddComponent<Sprites::SpriteRenderer>();
sprite->sheet = "Sprites/WorldSprites.json";
sprite->frame = "walk0";
sprite->billboard = true;

Sprites::ScreenSprite* icon = hud.AddComponent<Sprites::ScreenSprite>();
icon->sheet = "Sprites/Hud.json";
icon->frame = "heart_full";
icon->position = { 16.0f, 16.0f };
icon->scale = 2.0f;
```

- **월드 스프라이트:** 프레임의 피벗을 게임오브젝트 원점에 두고, 한 픽셀을 `1 / pixelsPerUnit` 단위로 그린다. 빌보드는 카메라 회전을 따르고 게임오브젝트의 월드 위치와 크기만 쓴다. 빌보드가 아니면 월드 행렬 전체를 쓰고 양면이 보인다.
- **화면 스프라이트:** Transform을 쓰지 않는다. 축은 x 오른쪽, y 아래다. 변환의 정본은 `Sprites\ScreenTransform.h`다.

### 시트 파일

엔진 자체 JSON(`CustomEngine.SpriteSheet`)과 그림이다. 형식의 정본은 `Sprites\SpriteSheet.cpp` 머리 주석이다.

```json
{
  "format": "CustomEngine.SpriteSheet", "version": 1,
  "image": "Sprites/Bubbles.texture",
  "filter": "linear",
  "frames": [
    { "name": "bubble", "x": 0, "y": 0, "width": 32, "height": 32, "pivot": [0.5, 0.5] },
    { "name": "pane", "x": 33, "y": 0, "width": 32, "height": 32, "pivot": [0.5, 0.5] }
  ]
}
```

- `image`: 둘 중 하나다. 고르는 기준과 빌드 항목은 [usage/textures.md](textures.md)에 있다.
  - `.texture`: 빌드가 PNG와 이 시트로 만든 파일. 밉맵이 있어 멀리서도 깨지지 않고, 프레임끼리 섞이지 않는다.
  - `.png`: 밉 없이 그대로 그린다. `point` 필터는 PNG만 된다.
- `x`·`y`·`width`·`height`: PNG 왼쪽 위 기준 픽셀. `.texture`를 쓸 때도 같다.
- `pivot`: 프레임 안의 기준점. (0, 0)이 왼쪽 위, (1, 1)이 오른쪽 아래다.
- `filter`:
  - `point`: 도트 그림처럼 픽셀 사이를 섞지 않는다.
  - `linear`: 픽셀 사이를 섞는다. PNG로 그리면 프레임 가장자리 밖 픽셀도 샘플링하므로, 맞닿은 프레임은 이웃 한 줄이 비친다. 그때는 프레임 사이에 1픽셀 간격을 둔다. `.texture`는 간격이 없어도 된다.
- 모르는 멤버는 무시한다. 프레임이 그림 안에 있는지는 그림을 읽을 때 검사한다.

### 실행 중에 만든 텍스처

파일이 아닌 그림(세이브 썸네일 등)은 그래픽스 모듈에 올려 스프라이트로 그린다.

```cpp
GraphicsModule& graphics = GetGameObject().GetLevel().GetWorld().GetModule<GraphicsModule>();
graphics.AddTexture("texture:slot-1", Sprites::DecodePng(png, c_maxSize, Sprites::PngAlpha::Premultiplied));
sprite->sheet = "texture:slot-1";	// 이름은 c_texturePrefix로 시작한다
sprite->frame = c_textureFrame;		// 그림 전체. 피벗은 왼쪽 위
// 다 쓰면
graphics.RemoveTexture("texture:slot-1");
```

- 올린 쪽이 지운다. 컴포넌트가 올렸으면 `OnDestroy`에서 지운다. 그 이름으로 그리는 스프라이트도 같은 프레임에 없앤다(남으면 없는 시트를 그릴 때처럼 예외다).
- 같은 이름을 두 번 올리거나 없는 이름을 지우면 `std::invalid_argument`다.
- 세이브에는 담기지 않는다.

### 프레임 애니메이션

클립의 `sprite` 트랙이 대상 경로의 `Sprite` 컴포넌트의 `frame`을 step 키로 바꾼다. 애니메이션 플러그인이 있어야 한다([usage/animation.md](animation.md)).

```json
{ "kind": "sprite", "target": "", "keys": [ { "time": 0, "frame": "walk0" }, { "time": 0.2, "frame": "walk1" } ] }
```

## 그리기 순서

1. 그림자 맵: 컷아웃 월드 스프라이트가 그림자를 드리운다([usage/lighting.md](lighting.md)).
2. 배경(환경).
3. 불투명: 큐브·메시, 그다음 컷아웃 스프라이트. 깊이 테스트와 쓰기를 한다.
4. 반투명 월드 스프라이트: 뷰 깊이가 먼 것부터. 깊이 테스트만 한다.
5. 플러그인 패스: 파티클 등.
6. 표본이 여럿이면 여기까지의 장면을 평균 낸다([usage/antialiasing.md](antialiasing.md)).
7. 화면 스프라이트: `order` 오름차순, 깊이 버퍼 없이.
8. UI.

같으면 World 안의 순서다. 정렬의 정본은 `Sprites\SpriteOrder.h`다.

## 한도와 함정

- **색 공간:** `Sprite::color`는 선형 색이다. 그림은 sRGB로 읽고, 필터와 섞기는 선형 공간에서 일어난다.
- **없는 프레임:** 시트에 없는 프레임이면 그래픽스 모듈이 시트 경로와 프레임 이름을 담은 `std::runtime_error`를 던진다. 게임오브젝트가 비활성이면 그리지 않는다.
- **입력 검사:** 시트와 PNG는 신뢰하지 않는 입력이다. 오류는 출처와 위치를 담은 `std::runtime_error`다. 그림 크기는 `RHI::c_maxTextureSize`까지다.
- **얇은 컷아웃:** `.texture`로 그리는 불투명 스프라이트의 얇은 부분은 멀어지면 사라진다([usage/textures.md](textures.md) "한도와 함정").
- **손상된 PNG:** CRC가 맞지만 압축 데이터가 깨진 PNG는 오류 없이 투명한 픽셀이 될 수 있다(`Sprites\Png.h`의 `shortcut:`).
- **고해상도 화면:** 렌더 타깃이 창보다 작으면 화면 스프라이트도 그만큼 흐려진다.
- **조명·그림자:** 스프라이트는 조명과 그림자를 받지 않는다. 반투명 월드 스프라이트와 화면 스프라이트는 그림자를 드리우지 않는다.

## 프레임 시점

그래픽스 모듈의 `Render`에서 그린다. 시트와 그림은 경로마다 한 번, Level이 처음 그려지는 프레임에 꺼진 것까지 읽는다([meshes.md](meshes.md) "미리 올리기").

## 데모

`TechDemo\SpriteDemo.cpp`가 만든다. 에셋은 `Assets\Sprites\`에 있다(저장소에서 만든 PNG와 시트, 걷기 클립 `Walk.json`, 컨트롤러 `SpriteDemoController.json`).

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `Sprites\Sprite.h`, `SpriteSheet.*`, `Png.*`, `ScreenTransform.h`, `SpriteOrder.h`, `Billboard.h` | 컴포넌트, 시트, PNG 디코드, 화면 변환, 그리기 순서, 빌보드 행렬 | `SpriteTests` |
| `Renderer\SpritePass.*`, `Sprite*.hlsl` | 그리기, 그림자 | `RHID3D12Tests` |
| `Plugins\Animation\SpriteTrack.*` | `sprite` 트랙 | `AnimationTests` |
