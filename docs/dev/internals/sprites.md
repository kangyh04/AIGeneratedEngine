# 스프라이트 (엔진 내부)

쓰는 법은 [usage/sprites.md](../usage/sprites.md)에 있다.

## 나뉜 곳

| 층 | 위치 | 하는 일 |
|---|---|---|
| 컴포넌트 | `Sprites\Sprite.h` | `Sprite`(시트·프레임·색), `SpriteRenderer`, `ScreenSprite`. 데이터만 있다 |
| 시트 | `Sprites\SpriteSheet.*` | JSON 시트 읽기(`JsonNode`), 프레임 검사, 그림 크기 검사(`CheckImageSize`) |
| PNG | `Sprites\Png.*` | 시그니처·청크 CRC·IEND 검사 뒤 WIC 디코드. 스프라이트용 미리 곱한 알파, 메시 변환용 그대로. 세이브 썸네일용 24비트 인코딩 |
| 계산 | `ScreenTransform.h`, `SpriteOrder.h`, `Billboard.h` | 화면 픽셀 변환, 그리기 순서, 빌보드·그림자 빌보드 회전. GPU 없이 시험한다 |
| 렌더러 | `Renderer\SpritePass.*`, `ImageTexture.*`, `Sprite.hlsli`, 월드 스프라이트 `WorldSprite.hlsli`·`WorldSpriteMeshShader.hlsl`·`WorldSpritePixelShader.hlsl`·`SpriteCutoutPixelShader.hlsl`·`SpriteShadowPixelShader.hlsl`, 화면 스프라이트 `SpriteMeshShader.hlsl`·`SpritePixelShader.hlsl` | 시트·텍스처 캐시, 스프라이트마다 메시 셰이더 그룹 하나. 월드 스프라이트는 인스턴스로 묶어 그린다([internals/instancing.md](instancing.md)) |
| 애니메이션 | `Plugins\Animation\SpriteTrack.*` | `sprite` 트랙. 그래픽스와 시트를 모르고 문자열(프레임 이름)만 쓴다 |

## 읽기

- **로드 시점:** 시트와 그림을 경로마다 한 번 읽는다. Level이 처음 그려지는 프레임에 렌더러가 그 Level의 시트를 모두 `GetSheet`로 읽고([internals/meshes.md](meshes.md) "미리 올리기"), 그 뒤에 더한 것은 처음 쓸 때 읽는다. 디바이스를 다시 만들면 새 패스가 다시 읽는다. Null 그래픽스 모듈은 아무것도 읽지 않는다.
- **밉 있는 시트:** `.texture` 시트는 프레임마다 슬라이스 하나다. `GetSheet`가 슬라이스 수와 크기를 시트와 비교하고, `LoadedSheet::GetUvRect`·`GetSlice`가 프레임의 UV와 슬라이스를 정한다([internals/textures.md](textures.md)).
- **실행 중 텍스처:** `GraphicsModule::AddTexture`가 받은 그림은 그래픽스 모듈이 들고 있다가, 디바이스를 다시 만들면 새 `SpritePass`에 다시 올린다. 지운 텍스처의 GPU 자원은 그 텍스처를 쓴 제출이 끝난 뒤 풀린다(디바이스의 지연 해제).
- **PNG:** WIC로 디코드하기 전에 시그니처, 모든 청크의 CRC, IEND 뒤에 데이터가 없는지를 검사한다. 크기는 `RHI::c_maxTextureSize`까지다. COM은 창 스레드에서 `RunApp`이 초기화한다.
- **알파:** 스프라이트는 색을 선형으로 바꿔 알파와 곱한 뒤 sRGB로 다시 인코딩한 RGBA8로 쓴다(`PngAlpha::Premultiplied`, 알파는 그대로). 메시 텍스처 변환은 파일 바이트 그대로 읽는다(`PngAlpha::Straight`).
- **형식:** 텍스처는 sRGB 형식(PNG는 `R8G8B8A8Srgb`, `.texture`는 대개 `BC7Srgb`), 월드 스프라이트가 그리는 장면 텍스처는 선형 값을 담는 `R16G16B16A16Float`, 화면 스프라이트가 그리는 백 버퍼는 `B8G8R8A8Srgb`다. 그래서 필터와 섞기가 선형 공간에서 일어난다. 장면 텍스처의 알파에 담는 값은 [post-processing.md](post-processing.md)에 있다.

## 그리기

- **컷아웃 월드 스프라이트:** 불투명 메시 뒤에 그린다. 깊이를 시험하고 쓴다. `SpriteCutoutPixelShader`가 `alphaCutoff` 아래를 버린다. 표본이 여럿이면 표본마다 실행되어 그림 안쪽 윤곽도 매끄럽다([internals/antialiasing.md](antialiasing.md)).
- **반투명 월드 스프라이트:** 뷰 깊이가 먼 것부터 미리 곱한 알파로 섞는다. 깊이는 시험만 한다. 정렬은 `SpriteOrder.h`이고, 같으면 World 안의 순서(`sequence`)로 매 프레임 같게 그린다. 픽셀 셰이더(`WorldSpritePixelShader`)는 화면 스프라이트의 `SpritePixelShader`와 같은 `InterpolatedSpriteColor`로, 픽셀 가운데의 UV가 프레임 밖이면 덮인 표본 자리의 UV를 쓴다.
- **화면 스프라이트:** 마지막에 `order` 오름차순으로 그린다. 깊이 버퍼가 없고, 장면의 표본 수와 상관없이 표본 하나로 그린다. 렌더 타깃 크기와 상관없이 창 클라이언트 크기의 픽셀 좌표로 변환한다(`ScreenTransform.h`).
- **그림자:** 그림자 맵 슬라이스마다 `DrawShadows`가 그 슬라이스 시야에 닿을 수 있는 컷아웃 스프라이트의 깊이를 메인 패스와 같은 자르기로 그린다. 빌보드는 그림자 맵에서만 세로축으로 돌아 조명을 본다(방향광은 빛이 오는 방향, 스포트·점은 조명 위치, `ShadowBillboardRotation`). 빌보드가 아닌 스프라이트는 조명에 뒷면을 보일 수 있으므로 그림자 패스는 컬링하지 않는다.
- **오류:** 시트·그림을 읽을 수 없거나, 프레임이 없거나, `pixelsPerUnit`이 유한한 양수가 아니면 `std::runtime_error`다.
