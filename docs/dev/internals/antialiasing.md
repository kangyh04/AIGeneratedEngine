# 안티앨리어싱 (엔진 내부)

쓰는 법은 [usage/antialiasing.md](../usage/antialiasing.md)에 있다. RHI 쪽 규칙은 [rhi-design.md](../rhi-design.md)의 "멀티샘플", API 대응과 근거는 [rhi-mapping.md](../rhi-mapping.md)에 있다.

## 프레임 흐름

`WorldRenderer::Render`. 표본 수는 렌더러를 만들 때 정해진다. 장면은 표본 수와 상관없이 장면 텍스처(`m_sceneColor`)에 그리고, 마지막 패스가 톤 매핑과 함께 평균 내어 백 버퍼에 쓴다. 장면 텍스처의 형식과 다른 후처리 패스는 [post-processing.md](post-processing.md)에 있다.

| 순서 | 그리는 곳 |
|---|---|
| 1. 앞 구간: 배경, 메시, 월드 스프라이트 | 장면 텍스처 + 깊이(`DepthWrite`) |
| 2. 뒤 구간: 플러그인 패스 | 장면 텍스처 + 깊이(`DepthRead`) |
| 3. 배리어 | 장면 텍스처를 셰이더가 읽는 상태로, 백 버퍼 `Undefined → RenderTarget` |
| 4. 깊이 없는 구간: 톤 매핑과 평균 | 백 버퍼 전체에 삼각형 하나. 표본이 하나면 `ToneMapPixelShader`, 여럿이면 `ToneMapMultisampledPixelShader` |
| 5. 같은 구간: 화면 스프라이트, UI | 백 버퍼, 표본 하나 |

- 장면 텍스처는 다음 프레임에 `Undefined → RenderTarget`으로 시작한다. 앞 구간이 지우므로 내용을 버려도 된다.
- 화면 스프라이트와 UI의 파이프라인은 깊이 형식이 없고 표본 수가 늘 1이다. 그래서 두 설정의 결과가 같다.
- 크기가 바뀌면 `SetOutputSize`가 깊이 버퍼와 장면 텍스처를 새로 만든다. 앞 텍스처는 그것을 쓴 제출이 끝난 뒤 풀린다.
- 그림자 맵은 표본이 하나다.

## 평균

- `ToneMapMultisampledPixelShader.hlsl`이 `Texture2DMS`의 네 표본을 읽어 **표본마다 톤 매핑한 뒤** 평균 낸다. 빛을 먼저 평균 내면 아주 밝은 표본 하나가 윤곽을 다시 계단으로 만든다. 백 버퍼의 sRGB 뷰에 쓰므로 선형 공간의 평균이다.
- API의 고정 resolve(`ResolveSubresource`)를 쓰지 않는다. 고정 resolve는 톤 매핑 전의 빛을 평균 낸다.

## 픽셀 셰이더

픽셀 셰이더는 픽셀마다 한 번, 픽셀 가운데의 값으로 실행되고 결과가 덮인 표본에 모두 쓰인다. 윤곽에서는 픽셀 가운데가 삼각형 밖일 수 있고, 그러면 보간한 값이 삼각형 밖으로 조금 나간다.

| 셰이더 | 처리 |
|---|---|
| 컷아웃 스프라이트(`SpriteCutoutPixelShader`) | UV를 `sample`로 받아 표본마다 실행한다. 표본마다 따로 자르므로 그림 안쪽 윤곽도 매끄럽다 |
| 반투명 스프라이트(`WorldSpritePixelShader`, `Sprite.hlsli`의 `InterpolatedSpriteColor`) | UV가 프레임 밖이면 `EvaluateAttributeCentroid`로 덮인 표본 자리의 UV를 쓴다. `point` PNG 시트에서 옆 프레임의 색이 들어오지 않는다. 프레임 안의 UV는 그대로여서 사각형 안쪽 픽셀은 바뀌지 않는다 |
| 큐브·메시 | 그대로 둔다. 윤곽 픽셀의 법선·UV가 조금 벗어날 수 있지만, 이웃보다 튀는 점은 표본이 하나일 때보다 적다 |
| 파티클 | 여러 칸이 든 PNG 시트는 칸 가장자리에서 옆 칸을 읽을 수 있다. 선형 필터라 표본이 하나일 때도 그렇다. 칸마다 슬라이스인 `.texture`에는 없다 |

## 깊이 페이드

`ParticleMultisampledPixelShader`는 픽셀의 네 표본 중 가장 먼 깊이로 페이드를 계산한다. 앞 물체가 덮은 표본에서는 깊이 시험이 이미 파티클을 지운다. 가까운 깊이까지 페이드에 넣으면 물체 윤곽을 따라 옅은 띠가 생긴다.

드로우별 상수에 남은 자리가 없어서 표본 수를 상수로 넘기지 않고 셰이더를 둘로 나눴다. 공통 코드는 `ParticlePixel.hlsli`다.

## 백엔드

- 깊이를 `resolve`하지 않고 셰이더가 표본을 직접 읽는다. 깊이 형식의 resolve 지원은 공식 문서끼리 어긋난다.
- Vulkan에서 `sample` 입력과 `EvaluateAttributeCentroid`는 디바이스 기능 `sampleRateShading`이 필요하다.
