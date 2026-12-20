# 아트 문서

게임 리소스를 만드는 사람을 위한 문서다. 3D 모델, 텍스처, 스켈레탈 애니메이션, 스프라이트, 파티클 그림, UI 그림, 글꼴, 소리, 환경 HDRI가 대상이다. 빌드·코드는 [dev/README.md](../dev/README.md), 게임 데이터(Level·프리팹·행동 트리·컨트롤러·효과 값)는 [design/production-master.md](../design/production-master.md)에 있다.

| 문서 | 내용 |
|---|---|
| [resources.md](resources.md) | 리소스 종류마다 원본 형식, vcxproj 항목, 빌드 결과, 형식의 정본, PNG 규칙, 출처와 라이선스, 넣는 순서 |
| [blender-assets.md](blender-assets.md) | Blender로 정적·스켈레탈 모델을 만들고 glTF로 내보내 엔진에 넣는 절차 |

## 작업 흐름

1. **만든다.** 아래 표의 원본 형식으로 만든다. 외부에서 받은 리소스는 라이선스가 배포 조건에 맞는지 먼저 본다.
2. **넣는다.** 게임의 `Assets\<종류>\`에 둔다(데모 게임은 `CustomEngine\TechDemo\Assets\`). 외부 리소스는 같은 폴더의 `README.md`에 출처·작가·라이선스를 적는다.
3. **등록한다.** 게임 vcxproj에 파일마다 항목을 하나씩 더한다. 와일드카드는 쓰지 않는다. 항목 종류는 [resources.md](resources.md)의 "종류" 표다.
4. **빌드한다.** 빌드가 원본을 엔진 형식(`.mesh`·`.texture`·`.clip`·`.environment`·`.font`)으로 바꾼다. 변환 오류는 빌드 출력에 나온다.
5. **확인한다.** 데모를 띄워 화면과 소리로 본다. 읽기 오류는 콘솔 로그와 오류 메시지 박스에 나온다.

코드나 JSON은 리소스를 에셋 경로로 가리킨다. 에셋 루트 기준 상대 경로이고, 폴더 구분은 `/`다(예: `Meshes/Fox/Fox.mesh`). 변환하는 리소스는 결과의 확장자로 가리킨다. 자세한 순서는 [resources.md](resources.md)의 "새 리소스를 넣는 순서"다.

## 만드는 것마다 볼 곳

표의 "지킬 것"은 요점이다. 한도 값과 전체 규칙은 "자세히"의 문서와 그 문서가 가리키는 소스 주석이 정본이다.

| 만드는 것 | 원본 | 지킬 것 | 자세히 |
|---|---|---|---|
| 정적 3D 모델 | glTF 2.0(`.gltf` + `.bin` + PNG). GLB는 받지 않는다 | 오른손 좌표, +y 위, 미터. 재질은 metallic-roughness·노멀·오클루전·방출만 쓰고, 알파 모드와 양면은 무시해 불투명·뒷면 컬링으로 그린다. UV는 첫 번째 하나만 쓴다. 게임이 실행 중에 방출 색을 더할 수 있으므로, 켜고 끄는 모델은 방출 계수를 0으로 두고 일부만 빛나면 빛날 곳만 밝은 방출 텍스처를 넣는다 | [blender-assets.md](blender-assets.md), [dev/usage/meshes.md](../dev/usage/meshes.md)의 "정적 메시", "glTF가 받는 것" |
| 스켈레탈 모델과 애니메이션 | glTF 2.0(스킨 + 애니메이션) | 스킨 메시 노드는 하나. 관절 이름은 있어야 하고 서로 달라야 한다. 정점마다 관절 4개. 애니메이션은 관절의 이동·회전·크기 채널만 받고, 애니메이션 이름이 클립 파일 이름이 된다 | [blender-assets.md](blender-assets.md)의 "스키닝 메시와 애니메이션", [dev/usage/meshes.md](../dev/usage/meshes.md) |
| 모델 텍스처 | PNG | 한 변의 상한이 있다. 가로·세로를 4의 배수로 만들어야 압축된다. 빌드가 밉맵을 만든다 | [resources.md](resources.md)의 "이미지(PNG)", [dev/usage/textures.md](../dev/usage/textures.md) |
| 스프라이트 | PNG + 시트 JSON(`CustomEngine.SpriteSheet`) | 시트에 프레임마다 이름, 픽셀 사각형, 기준점(pivot)을 적는다. 도트 그림은 `point` 필터와 PNG로 그린다. PNG를 `linear`로 그리면 맞닿은 프레임 사이에 1픽셀 간격을 둔다 | [dev/usage/sprites.md](../dev/usage/sprites.md)의 "시트 파일", [dev/usage/textures.md](../dev/usage/textures.md) |
| 파티클 그림 | PNG | 알파를 미리 곱하지 않은 이미지다. 칸이 여럿인 시트는 왼쪽에서 오른쪽, 위에서 아래 순서다 | [dev/usage/particles.md](../dev/usage/particles.md)의 "효과 파일" |
| UI 그림 | PNG + 시트 JSON | 버튼은 시트의 프레임을 사각형에 늘려 그리고 상태 색을 곱한다. 9-slice는 없다 | [dev/usage/ui.md](../dev/usage/ui.md)의 "Button과 ButtonListener" |
| 글꼴 | TrueType·OpenType(`.ttf`·`.otf`) | ASCII와 KS X 1001 한글 2,350자가 모두 있어야 변환된다. 신뢰하는 출처의 파일만 쓴다 | [dev/usage/ui.md](../dev/usage/ui.md)의 "빌드 변환", [resources.md](resources.md) |
| 소리 | WAV, Ogg Vorbis. FLAC·MP3는 받지 않는다 | 배경음처럼 긴 소리는 컴포넌트의 `stream`을 켜서 재생하며 디코드한다 | [dev/usage/audio.md](../dev/usage/audio.md) |
| 환경(하늘·주변광) | Radiance HDR(`.hdr`) | 등장방형이라 너비가 높이의 정확히 두 배다. HDRI에 해가 있으면 변환이 해를 빼고 방향광 값을 빌드 출력에 알려 준다 | [dev/usage/environment.md](../dev/usage/environment.md)의 "받는 HDRI" |

키프레임 애니메이션(위치·속성·스프라이트 프레임을 움직이는 JSON 클립)과 파티클 효과 값은 [design/production-master.md](../design/production-master.md)의 데이터 파일 절에 있다.

## 데모에서 확인하기

데모 게임(`TechDemo.exe`)에서 리소스가 쓰이는 곳이다. 장면 배치와 키는 [design/production-master.md](../design/production-master.md)의 "테크데모"에 있다.

| 리소스 | 데모 | 장면을 만드는 소스 |
|---|---|---|
| 스켈레탈 모델(여우), PBR 재질 구, 램프, 노멀 맵 타일, 환경 | 메시 데모 | `TechDemo\MeshDemo.cpp` |
| 지형 메시(언덕, 고리, 바위, 공) | 언덕 | `TechDemo\HillDemo.cpp` |
| 풀·자갈·바위 대량 배치 | 풀밭(`I` 키) | `TechDemo\MeadowDemo.cpp`, `Assets\Levels\Meadow.json` |
| 스프라이트(월드·화면) | 스프라이트 데모 | `TechDemo\SpriteDemo.cpp` |
| 파티클 그림 | 모닥불 | `Assets\Levels\Campfire.json`, `Assets\Prefabs\Campfire.json` |
| 글꼴, UI 그림 | 화면의 글자와 버튼 | `TechDemo\UIDemo.cpp` |
| 소리 | 배경음, 부딪히는 소리, 발소리, 지나가는 소리 | `TechDemo\AudioDemo.cpp` |

## 출처와 라이선스

외부 리소스의 README 항목과 라이선스 파일 규칙은 [resources.md](resources.md)의 "출처와 라이선스"가 정본이다. 데모 게임의 외부 리소스는 그 절의 표에 있는 폴더별 README에 적혀 있다.
