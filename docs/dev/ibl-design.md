# IBL(이미지 기반 조명) 설계

조명 중 주변광을 맡는 IBL의 개념, 엔진에서의 처리 흐름, 정한 것과 정하지 않은 것을 적는다. 직접광(방향·점·스포트 조명 컴포넌트)과 glTF PBR 재질은 같은 조명 기능의 다른 부분이다. 구현은 이 설계를 따르고, 구현된 동작의 정본은 코드와 기능 문서([usage/environment.md](usage/environment.md), [internals/environment.md](internals/environment.md), [internals/lighting.md](internals/lighting.md))다.

## 1. 개념

**왜 필요한가.** 표면에 닿는 빛은 조명에서 바로 오는 직접광과 주위 환경에서 오는 간접광이다. 간접광이 없으면 조명을 등진 면은 완전히 검다. 그리고 메탈릭 재질은 확산색이 없어서, 반사할 환경이 없으면 하이라이트 말고는 검게 보인다. IBL은 주위 환경 전체를 HDR 이미지 한 장(환경 맵)으로 보고, 그 이미지를 간접광의 광원으로 쓴다.

**두 부분으로 나눈다.** 반사 방정식에서 환경 맵 부분을 확산과 정반사로 나눈다. 둘 다 그릴 때마다 적분하면 너무 느리므로, 환경 맵에서 미리 계산해 둔 결과를 셰이더가 읽는다.

**확산(irradiance).**
- 법선 방향 반구에서 들어오는 빛을 코사인(n·ω)으로 가중해 모은 값이다. 램버트 확산의 상수(색/π)는 적분 밖으로 빠지므로, 결과는 법선 방향에만 의존한다(LearnOpenGL "Diffuse irradiance").
- 고주파 성분이 거의 없어서 작게 저장해도 된다. 두 방법이 있다.
  - 작은 큐브맵: LearnOpenGL 예는 면당 32×32다.
  - 구면 조화 계수 9개: Ramamoorthi·Hanrahan 2001에 따르면 9계수로 평균 오차 1%다.

**정반사(split-sum, Karis 2013).** 정반사 적분을 두 합의 곱으로 근사하고, 각각 미리 계산한다.
1. **거칠기별로 미리 필터링한 환경 맵.** 큐브맵의 밉 수준마다 거칠기를 하나씩 정해, 그 거칠기의 GGX 분포로 환경 맵을 흐린 결과를 담는다.
   - 필터링할 때 법선 = 시선 = 반사 방향(n = v = r)으로 가정한다.
   - 그래서 비스듬히 볼 때 반사가 길게 늘어나는 모습은 잃는다(Karis: "Loses stretched highlights").
   - 샘플은 GGX 중요도 샘플링으로 고르고, 저불일치 수열(Hammersley)을 쓴다(LearnOpenGL "Specular IBL").
2. **환경 BRDF.** 환경과 무관한 BRDF 적분이다. (n·v, 거칠기)로 찾는 2D 표(LUT)에, F0에 곱할 scale과 더할 bias 두 값으로 저장한다. 환경 맵이 바뀌어도 다시 계산하지 않는다.

**셰이더에서 합치기.**
- 정반사 간접광 = 미리 필터링한 색(반사 방향, 거칠기) × (F0 × scale + bias)
- 확산 간접광 = irradiance(법선) × 확산색
- 여기에 직접광을 더하고 노출을 곱해 장면 텍스처에 쓴다. 톤 매핑은 마지막 패스가 한다(§3).

## 2. 엔진에서의 흐름

원본 HDR 이미지는 빌드 때 엔진 파일로 바뀌고, 엔진은 원본을 읽지 않는다. 메시(glTF → `.mesh`)와 같은 구조다.

### 2.1 원본

- Poly Haven의 CC0 HDRI를 Radiance `.hdr` 1k(약 1.5MB)로 받아 손대지 않고 `Assets\` 아래에 커밋한다. 받은 곳과 라이선스를 적은 README를 옆에 둔다.
- Radiance `.hdr` 형식(Ward의 원문과 Radiance 소스 `color.c`):
  - 헤더는 `#?RADIANCE`로 시작하고 `FORMAT=32-bit_rle_rgbe` 같은 명령 줄이 이어진 뒤 빈 줄로 끝난다. 그다음 줄이 해상도 `-Y <높이> +X <너비>`다.
  - 픽셀은 4바이트(R·G·B 가수 + 공유 지수 E)다. 값은 (가수 + 0.5) / 256 × 2^(E − 128)이다.
  - 줄마다 보통 런 길이 인코딩을 쓴다. 새 방식은 바이트 2, 2와 줄 길이로 시작하고, 네 성분을 따로 인코딩한다.
- `.hdr` 파일은 신뢰하지 않는 입력으로 읽는다. 헤더·해상도 상한·런 길이가 줄 끝을 넘지 않는지 검사한다.

### 2.2 빌드 변환

변환 도구가 하는 일:
1. `.hdr`를 읽어 등장방형(위도·경도) 이미지로 둔다.
2. 해를 뺀다: 휘도가 파노라마 평균의 정한 배수를 넘는 픽셀을 해로 보고 둘레 하늘 색으로 채운다. 뺀 빛은 방향광 값(해 쪽 방향, 색, 세기)으로 출력한다. 판정·채움·실패 조건의 정본은 `Environments\EnvironmentFilter.h`의 `RemoveSun` 주석이다.
3. 큐브맵 6면으로 다시 샘플링한다. mip 0(배경)만 해를 빼지 않은 원본에서 만든다.
4. 정반사 밉: 밉 수준마다 거칠기를 정해 GGX 중요도 샘플링으로 필터링한다(§1).
5. 확산: irradiance를 계산한다(표현 방식은 §3).
6. 결과를 엔진 자체 이진 파일로 쓴다. 엔진은 메시·클립 파일과 같은 규칙으로 검사하며 읽는다(신뢰하지 않는 입력, 상한 상수, 오류 출처 이름).

- 빌드 통합은 메시 변환(`Meshes\MeshConversion.props`)과 같은 방식이다. 원본 항목마다 변환을 실행하고, 증분 입력·출력과 Visual Studio 최신 여부 검사용 tlog를 남긴다. 변환이 실패하면 원본 파일을 가리키는 오류로 빌드가 실패한다.
- 환경 BRDF LUT는 환경과 무관하므로 한 번만 만든다. 렌더러를 만들 때 CPU로 계산한다(§3).
- Khronos glTF-IBL-Sampler(Apache-2.0)가 같은 일을 오프라인으로 한다. HDR 파노라마를 받아 확산(Lambertian)·정반사(GGX, 밉마다 거칠기) 큐브맵과 BRDF LUT를 만들고, 기본 샘플 수는 1024다. 엔진은 변환을 직접 구현하고, 이 도구는 결과를 비교하는 참고 구현으로만 쓴다.

### 2.3 RHI 확장

인터페이스에 넣기 전에 [rhi-mapping.md](rhi-mapping.md)에 양쪽 대응과 근거를 먼저 적는다([rhi-design.md](rhi-design.md) §4 범위 규칙). 필요한 것:
- 큐브 텍스처(6면)와 밉 수준.
- 부동소수 형식: 환경 맵용 16비트 float RGBA, LUT용 2채널 형식.
- 밉 사이도 선형으로 섞는 샘플러. 기존 `c_linearClampSampler`가 이미 그렇게 섞는다.

### 2.4 장면과 그리기

- 장면이 쓸 환경은 컴포넌트로 가리킨다(엔진 파일 경로·세기). 렌더러는 활성인 첫 환경을 쓴다.
- 불투명 메시 픽셀 셰이더에서 다음 순서로 처리한다:
  1. 직접광(조명 컴포넌트)과 IBL(§1)을 더한다.
  2. 노출을 곱한다.
  3. 16비트 부동소수 장면 텍스처에 쓴다. 반투명 스프라이트와 파티클도 이 선형 빛 위에서 섞인다.
- 장면을 다 그린 뒤 마지막 패스가 Khronos PBR Neutral로 톤 매핑하고 sRGB 렌더 타깃에 쓴다([internals/post-processing.md](internals/post-processing.md)).
- 스카이박스(배경):
  - 화면 전체를 덮는 삼각형 하나를 가장 먼 깊이에 그린다.
  - 픽셀마다 카메라에서 나가는 방향으로 환경 큐브맵의 가장 선명한 밉(mip 0, 해가 남은 원본)을 읽는다.
  - 메시와 같은 노출을 곱하고 같은 톤 매핑을 거친다.
  - 깊이를 끄고 불투명 패스보다 먼저 그린다(§3).

## 3. 정한 것

| 정한 것 | 근거 |
|---|---|
| 주변광은 IBL(환경 맵)이다 | 사용자 결정 |
| 환경 맵 원본은 Poly Haven HDRI(CC0)이고, 빌드 때 변환한다. Radiance `.hdr` 읽기를 직접 만든다 | 사용자 결정. Poly Haven 라이선스 페이지: "all licensed as CC0" |
| 환경 맵을 배경(스카이박스)으로도 그린다 | 사용자 결정. 반사에 비치는 환경이 배경에도 보여야 어색하지 않다 |
| 그림자 맵은 그림자를 드리우는 조명의 직접광만 가리고 IBL은 가리지 않는다. 그림자 설계는 [internals/lighting.md](internals/lighting.md) | 사용자 결정(그림자 추가). 환경광 가림은 그림자 맵으로 표현하지 못한다 |
| 정반사는 split-sum(미리 필터링한 큐브맵 밉 + 환경 BRDF LUT), 필터링은 GGX 중요도 샘플링 | Karis 2013 |
| 조명 세기는 단위 없는 배율이다. 노출과 Khronos PBR Neutral(Apache-2.0) 톤 매핑으로 0~1에 넣는다. 장면은 16비트 부동소수 텍스처에 그리고 톤 매핑은 마지막에 한다 | 블룸과 자동 노출은 톤 매핑 전의 빛이 필요하다. 물리 단위(lux·candela)는 노출 보정이 있어야 의미가 있다 |
| 색 공간은 sRGB다(텍스처는 sRGB 뷰, 출력은 UNORM 스왑체인 위의 sRGB 렌더 타깃 뷰) | 사용자 결정. Microsoft "Converting data for the color space" |
| 오클루전 텍스처는 간접광(IBL)에만 곱하고 직접광에는 쓰지 않는다 | glTF 2.0 §3.9.3: "Direct lighting is not affected." |
| α = 거칠기², 정반사 분포는 Trowbridge-Reitz/GGX다. 구현은 α 하한을 둔다(`Renderer\Lighting.hlsli`의 `c_minAlpha`, 사양에 없는 선택) | glTF 2.0 부록 B.2.1·B.2.2 식, B.2.3, B.3.2 |
| 큐브 면 256, 정반사 밉 6(256→8), 밉 m의 거칠기 = m/(밉 수 − 1), 밉 0은 원본 | 텍셀 수가 1k 원본과 비슷하다(6×256² ≈ 39만, 1024×512 ≈ 52만). 마지막 밉 8×8은 LearnOpenGL 예(128→8)와 같다 |
| 필터링 샘플 1024, filtered importance sampling(n = v, pdf = D/4) | glTF-IBL-Sampler 기본값. LearnOpenGL "Bright dots in the pre-filter convolution" 절 |
| 확산은 32×32 irradiance 큐브, 직접 적분 | 셰이더가 정반사와 같은 큐브 샘플로 읽고, 근사가 없어 시험으로 값을 확인할 수 있다 |
| BRDF LUT 64×64 `R16G16Float`, 샘플 512, 렌더러를 만들 때 CPU로 계산 | 환경과 무관하고 파일 형식이 하나 줄어든다. 64와 512의 화질 비교는 하지 않았다 |
| HDRI `aarfontein_dirt_road` | 지면·하늘이 반반이고, 낮은 해 때문에 방향별 차이가 크다 |
| 환경 컴포넌트 속성은 경로·세기 | 회전은 쓰는 곳이 없다 |
| 스카이박스는 깊이를 끄고 불투명 패스 전에 그린다 | 새 깊이 모드도 z 조작도 필요 없다 |
| 노출 기본값은 데모의 위를 향한 흰 확산면이 받는 빛(환경 + 태양)을 1 근처로 맞춘다. 값과 계산은 `Scene\PostProcessComponent.h`의 `exposure` | PBR Neutral README "unitary-white lighting"(빛 1에서 기본색 그대로) |
| 변환 도구가 환경광(irradiance)과 정반사 mip 1 이상에서 HDRI의 해를 빼고, 데모 태양은 뺀 해의 방향·색·세기를 쓴다. 값은 `TechDemo\MeshDemo.cpp`의 상수이고, 변환 도구가 같은 값을 출력한다 | 사용자 결정. 데모 HDRI에서는 해가 위를 향한 면이 받는 환경광의 대부분이라, 환경에 두면 방향광 그림자가 그 빛을 가리지 못한다. 해는 한 번만 센다 |
| 배경의 해는 정반사 mip 0에 남긴다(mip 0만 원본 파노라마로 만든다) | 사용자 결정(배경의 해는 남긴다). 파일 형식과 셰이더를 바꾸지 않는 가장 작은 변경이다. 대가는 §5 |
| 변환은 직접 구현하고, glTF-IBL-Sampler는 결과 비교용 참고 구현으로만 쓴다 | 사용자 결정(변환 도구가 직접 바꾼다). 외부 도구를 빌드에 넣으면 의존성이 늘고, 출력도 KTX 형식이다 |

## 4. 정하지 않은 것

- 없음. 위 결정을 바꿀 때는 §3의 근거를 함께 고친다.

## 5. 한계

- n = v 가정 때문에, 비스듬히 볼 때 반사가 길게 늘어나는 모습이 없다.
- 환경은 무한히 먼 것으로 본다. 위치에 따른 시차와 가까운 물체의 반사(지역 반사)는 없다.
- 그림자 맵은 방향광의 직접광만 가린다. 그림자 속이나 가려진 곳에도 환경광(하늘빛)이 들어오고, 오클루전 텍스처가 있는 재질만 일부 줄어든다.
- 거칠기가 1/(정반사 밉 수 − 1)보다 작은 반사는 mip 0을 읽어, 해를 환경과 방향광에서 두 번 센다.
- 해는 휘도 비율 하나로 판정한다. 해로 볼 만큼 밝은 빛이 여러 곳에 있으면(높은 해와 물에 비친 해 등) 변환이 실패한다.
- 장면마다 환경은 하나다.

## 6. 참고 자료

- Brian Karis, "Real Shading in Unreal Engine 4", SIGGRAPH 2013 Physically Based Shading course: https://cdn2.unrealengine.com/Resources/files/2013SiggraphPresentationsNotes-26915738.pdf (강좌 페이지 https://blog.selfshadow.com/publications/s2013-shading-course/)
- LearnOpenGL, "Diffuse irradiance": https://learnopengl.com/PBR/IBL/Diffuse-irradiance
- LearnOpenGL, "Specular IBL": https://learnopengl.com/PBR/IBL/Specular-IBL
- Ravi Ramamoorthi, Pat Hanrahan, "An Efficient Representation for Irradiance Environment Maps", SIGGRAPH 2001: https://graphics.stanford.edu/papers/envmap/
- Khronos glTF-IBL-Sampler: https://github.com/KhronosGroup/glTF-IBL-Sampler
- Khronos PBR Neutral 톤 매퍼: https://github.com/KhronosGroup/ToneMapping/tree/main/PBR_Neutral
- glTF 2.0 명세: https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html
- Greg Ward, Radiance 그림 파일 형식: http://radsite.lbl.gov/radiance/refer/Notes/picture_format.html , Paul Bourke 정리: https://paulbourke.net/dataformats/pic/
- Poly Haven 라이선스: https://polyhaven.com/license , 파일 목록 API: https://api.polyhaven.com/files/<자산 이름>
