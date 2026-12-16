# 안티앨리어싱 (사용법)

장면을 픽셀마다 표본 4개로 그려(MSAA 4x) 물체 윤곽의 계단을 없앤다. 엔진이 알아서 하므로 게임 코드가 할 일은 없다. 그려지는 방식은 [internals/antialiasing.md](../internals/antialiasing.md)에 있다.

## 하는 일

| 대상 | 결과 |
|---|---|
| 큐브·메시·스켈레탈 메시 | 윤곽이 매끄럽다 |
| 컷아웃 월드 스프라이트 | 사각형 변뿐 아니라 그림 안쪽 윤곽(투명한 곳과의 경계, 구멍)도 매끄럽다. 픽셀 아트의 칸은 또렷하고, 칸 사이에 섞인 픽셀이 많아야 한 줄 생긴다 |
| 반투명 월드 스프라이트·파티클 | 다른 물체와 만나는 윤곽이 매끄럽다. 그림 안쪽은 원래 알파로 섞인다 |
| 화면 스프라이트·UI | 바뀌지 않는다. 장면을 평균 낸 뒤 창 픽셀에 그대로 그린다 |

## 쓰는 법

실행 인자 `-msaa=<표본 수>`로 고른다. 값과 기본값은 `App.cpp`의 `c_sampleCounts`다.

```
TechDemo.exe -msaa=1
```

- `-msaa=1`이면 안티앨리어싱이 없고, 화면 크기 텍스처의 메모리와 GPU 시간이 준다. 성능을 재거나 두 그림을 비교할 때 쓴다.
- 고른 값은 시작할 때 로그에 나온다(`Graphics module ... with sample count ...`).
- 모르는 값이나 같은 옵션을 두 번 주면 오류로 끝난다. `-graphics=null`에서는 값만 검사하고 쓰지 않는다.

## 한도와 함정

- **표본 수:** 1과 4만 된다. Vulkan이 모든 GPU에 보장하는 수다.
- **매끄러워지지 않는 것:** 윤곽이 아니라 표면 안에서 생기는 계단이다.
  - 텍스처의 반짝임은 밉맵이 줄인다([textures.md](textures.md)).
  - 그림자 가장자리는 그림자 맵의 크기와 필터가 정한다([lighting.md](lighting.md)).
  - 노멀 맵과 거칠기가 낮은 표면의 밝은 점은 남는다. 조명을 픽셀마다 한 번만 계산하기 때문이다. 금속 구의 윤곽처럼 비스듬한 곳에서 보인다.
- **움직이는 물체:** 한 프레임 안의 표본만 쓰므로 잔상이 없다. 픽셀보다 가는 물체는 움직일 때 깜빡일 수 있다.
- **깊이 페이드 파티클:** 물체 앞을 지나는 파티클은 그 물체의 윤곽 픽셀에서 더 먼 배경의 깊이로 페이드를 계산한다. 물체에 가까이 붙은 짙은 연기는 윤곽에서 한 픽셀만큼 덜 흐려진다.
- **비용:** 화면 크기의 색·깊이 텍스처가 표본 수만큼 커진다. 컷아웃 스프라이트는 픽셀 셰이더를 표본마다 실행하므로, 화면을 덮는 큰 컷아웃이 많으면 시간이 더 든다. 그 밖의 셰이더는 픽셀마다 한 번이다.

## 플러그인 패스를 만들 때

`CreateWorldPassFunction`은 렌더 타깃과 깊이 버퍼의 표본 수를 받는다(`Renderer\WorldPass.h`).

- 카메라에 그리는 파이프라인의 `SampleCount`에 그 값을 넣는다. 그리는 대상의 표본 수와 같아야 한다. 그림자 맵에 그리는 파이프라인은 1이다.
- 깊이 버퍼를 읽는 픽셀 셰이더는 표본이 여럿이면 `Texture2DMS<float>`로 읽어야 한다. 파티클처럼 셰이더를 둘 만들어 고른다(`ParticlePixelShader.hlsl`, `ParticleMultisampledPixelShader.hlsl`).

## 프레임 시점

그래픽스 모듈의 `Render` 안에서 장면(배경부터 플러그인 패스까지)을 그린 다음, 화면 스프라이트를 그리기 전에 표본을 톤 매핑하고 평균 낸다([post-processing.md](post-processing.md)).

## 관련 소스와 시험

| 위치 | 내용 | 시험 |
|---|---|---|
| `App.cpp`(`c_msaaOption`, `c_sampleCounts`) | 실행 인자 | — |
| `Renderer\WorldRenderer.*`, `ToneMapMultisampledPixelShader.hlsl` | 표본이 여럿인 텍스처, 평균 | `RHID3D12Tests`(`TestMultisampledWorld`) |
| `Renderer\SpriteCutoutPixelShader.hlsl`, `WorldSpritePixelShader.hlsl`, `Sprite.hlsli` | 표본마다 자르는 컷아웃, 프레임 밖을 읽지 않는 UV | `RHID3D12Tests`(`TestMultisampledWorld`) |
| `Plugins\Particles\ParticleMultisampledPixelShader.hlsl` | 표본이 여럿인 깊이로 페이드 | `RHID3D12Tests`(`TestMultisampledParticleFade`) |
| `RHI\`, `RHID3D12\`, `RHID3D12Tests\ResolvePixelShader.hlsl` | 표본이 여럿인 색·깊이 텍스처와 파이프라인 | `RHID3D12Tests`(`TestMultisampleArguments`, `TestMultisampledEdges`, `TestMultisampledDepthRead`) |
